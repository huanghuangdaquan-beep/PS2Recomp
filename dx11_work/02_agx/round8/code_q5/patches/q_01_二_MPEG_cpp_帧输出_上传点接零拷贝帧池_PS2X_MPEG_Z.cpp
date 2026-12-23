// === 补丁落点：ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp ===
// [落点 1：文件顶部 include 区追加]
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"
#include "runtime/ps2_mpeg_frame_pool.h"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

// [落点 2：MPEG 解码会话结构体（如 MpegInstance / MpegDecoderState）成员声明末尾追加]
struct MpegZeroCopyHostExt
{
    // 4 槽预分配 AVFrame 环形池 + SwsContext 缓存（受 PS2X_MPEG_ZERO_COPY 控制，默认关闭）
    ps2x::MpegZeroCopyPipeline pool;
    // 复用 scratch 缓冲区，避免热路径反复 heap 分配（仅在容量不足时扩容）
    std::vector<uint8_t> scratch;
    // 本会话是否允许尝试零拷贝（在 sceMpegCreate 时根据配置与 DLL 探针快照）
    bool enabledForSession = false;
    // 运行期是否打印 MpegPerfSample（PS2X_MPEG_PERF_LOG=1，默认 0）
    bool perfLogEnabled = false;
    // 回退到旧路径的本地统计（与 pool.perfSample().fallbackCount 互补）
    uint64_t hostFallbackCount = 0;

    void initForSession()
    {
        const auto &cfg = ps2x::getFfmpegRuntimeConfig();
        enabledForSession = cfg.mpegZeroCopy && ps2x::isFfmpegRuntimeAvailable() && pool.enabled();
        const char *logEnv = std::getenv("PS2X_MPEG_PERF_LOG");
        perfLogEnabled = (logEnv != nullptr && std::strcmp(logEnv, "1") == 0);
        pool.resetQueue();
        hostFallbackCount = 0;
    }

    void logPerfSummary(const char *tag) const
    {
        if (!perfLogEnabled)
            return;
        const ps2x::MpegPerfSample s = pool.perfSample();
        std::cerr << "[MPEG-ZeroCopy][" << (tag ? tag : "summary") << "] "
                  << "pushed=" << s.framesPushed
                  << " popped=" << s.framesPopped
                  << " directRaw8=" << s.framesDirectRaw8
                  << " convRgba=" << s.framesConvertedRgba
                  << " swsRebuilds=" << s.swsRebuilds
                  << " poolFallback=" << s.fallbackCount
                  << " hostFallback=" << hostFallbackCount
                  << " totalConvUs=" << s.totalConvertUs
                  << std::endl;
    }
};
// 在既有 MpegInstance 结构体中增加成员：
//     MpegZeroCopyHostExt zeroCopyExt;
// 并在 sceMpegCreate 成功初始化后调用：
//     inst->zeroCopyExt.initForSession();
// 在 sceMpegDelete 销毁前调用：
//     inst->zeroCopyExt.logPerfSummary("delete");
//     inst->zeroCopyExt.pool.resetQueue();

// [落点 3：解码后 AVFrame 入队辅助函数（插入在 avcodec_receive_frame 成功拿到 decodedFrame 之后）]
// 返回值语义：
//   1  = 已成功零拷贝入池，调用方不得再走旧 RGBA 分配路径
//   0  = 零拷贝队列满（触发背压），调用方应保留未消费帧语义，停止本次继续拉帧
//  -1  = 零拷贝未启用或当前帧格式不支持，调用方无缝回退旧分配路径
enum class MpegZeroCopyEnqueueStatus : int
{
    FallbackLegacy = -1,
    BackpressureFull = 0,
    Enqueued = 1,
};

static MpegZeroCopyEnqueueStatus tryEnqueueDecodedFrameZeroCopy(
    MpegZeroCopyHostExt &ext,
    AVFrame *decodedFrame,
    int64_t pts,
    int64_t dts,
    bool legacyQueueHasPendingFrames)
{
    if (!ext.enabledForSession || decodedFrame == nullptr)
        return MpegZeroCopyEnqueueStatus::FallbackLegacy;

    // 若旧队列里仍有未消费帧，先不混入零拷贝池，确保 PTS 严格递增不乱序
    if (legacyQueueHasPendingFrames)
        return MpegZeroCopyEnqueueStatus::FallbackLegacy;

    // 环形池满时必须维持 PS2 ref buffer 背压语义，不得覆盖未消费帧或旁路写旧队列
    if (ext.pool.isFull())
        return MpegZeroCopyEnqueueStatus::BackpressureFull;

    // 内部通过 av_frame_move_ref 零拷贝接管 decodedFrame，并保留原始 PTS/DTS
    if (ext.pool.pushDecodedFrame(decodedFrame, pts, dts))
        return MpegZeroCopyEnqueueStatus::Enqueued;

    // 像素格式不支持或内部异常：若池为空可安全回退旧分配路径
    ++ext.hostFallbackCount;
    return MpegZeroCopyEnqueueStatus::FallbackLegacy;
}

// [落点 4：RAW8 / RAW8xy 出队直通辅助函数（在 sceMpegGetPictureRAW8 / sceMpegGetPictureRAW8xy 入口处优先调用）]
// 返回 true 表示已直接从 YUV420P 打包写入 EE RAM 并弹帧；返回 false 时由原函数无缝走旧路径。
static bool tryConsumePictureRaw8ZeroCopy(
    MpegZeroCopyHostExt &ext,
    uint8_t *eeRam,
    uint32_t eeRamSize,
    uint32_t dstGuestAddr,
    uint32_t startMbX,
    uint32_t startMbY,
    uint32_t mbWidth,
    uint32_t mbHeight,
    int64_t *outPts,
    int64_t *outDts)
{
    if (!ext.enabledForSession || ext.pool.isEmpty())
        return false;

    if (eeRam == nullptr || mbWidth == 0 || mbHeight == 0)
        return false;

    // PS2 RAW8 每个宏块固定 384 字节（16x16 Y = 256B + 8x8 Cb = 64B + 8x8 Cr = 64B）
    const uint64_t requiredBytes64 =
        static_cast<uint64_t>(mbWidth) * static_cast<uint64_t>(mbHeight) * 384ull;
    if (requiredBytes64 == 0 || requiredBytes64 > eeRamSize)
    {
        ++ext.hostFallbackCount;
        return false;
    }

    const uint32_t maskedAddr = dstGuestAddr & 0x01FFFFFFu;
    if (maskedAddr > eeRamSize || requiredBytes64 > static_cast<uint64_t>(eeRamSize - maskedAddr))
    {
        ++ext.hostFallbackCount;
        return false;
    }

    int64_t pts = 0;
    int64_t dts = 0;
    if (ext.pool.peekFront(&pts, &dts) == nullptr)
        return false;

    // 直接打包到目标 EE RAM，完全跳过 swscale 与 RGBA32 整帧转换
    uint8_t *dstPtr = eeRam + maskedAddr;
    if (!ext.pool.extractFrontRaw8(dstPtr, static_cast<size_t>(requiredBytes64),
                                   startMbX, startMbY, mbWidth, mbHeight))
    {
        // 格式非 YUV420P 或宏块区域越界，回退旧路径（不提前 popFront）
        ++ext.hostFallbackCount;
        return false;
    }

    if (outPts != nullptr)
        *outPts = pts;
    if (outDts != nullptr)
        *outDts = dts;

    ext.pool.popFront();
    return true;
}

// [落点 5：RGBA32 出队转换辅助函数（在 sceMpegGetPicture 需要 RGB32 输出处优先调用）]
// 支持直写连续 EE RAM；若调用方需要二次重排/瓦片上传，可传入 dstGuestAddr=0 改为写入 ext.scratch 复用缓冲。
static bool tryConsumePictureRgba32ZeroCopy(
    MpegZeroCopyHostExt &ext,
    uint8_t *eeRam,
    uint32_t eeRamSize,
    uint32_t dstGuestAddr,
    int dstWidth,
    int dstHeight,
    uint8_t fixedAlpha,
    bool writeIntoScratchOnly,
    int64_t *outPts,
    int64_t *outDts)
{
    if (!ext.enabledForSession || ext.pool.isEmpty())
        return false;

    if (dstWidth <= 0 || dstHeight <= 0)
        return false;

    const uint64_t strideBytes64 = static_cast<uint64_t>(dstWidth) * 4ull;
    const uint64_t requiredBytes64 = strideBytes64 * static_cast<uint64_t>(dstHeight);
    if (requiredBytes64 == 0 || strideBytes64 > static_cast<uint64_t>(INT32_MAX))
        return false;

    int64_t pts = 0;
    int64_t dts = 0;
    if (ext.pool.peekFront(&pts, &dts) == nullptr)
        return false;

    uint8_t *dstPtr = nullptr;
    if (writeIntoScratchOnly)
    {
        // 复用会话级 scratch，避免每帧堆分配
        if (ext.scratch.size() < static_cast<size_t>(requiredBytes64))
            ext.scratch.resize(static_cast<size_t>(requiredBytes64));
        dstPtr = ext.scratch.data();
    }
    else
    {
        if (eeRam == nullptr)
            return false;
        const uint32_t maskedAddr = dstGuestAddr & 0x01FFFFFFu;
        if (maskedAddr > eeRamSize || requiredBytes64 > static_cast<uint64_t>(eeRamSize - maskedAddr))
        {
            ++ext.hostFallbackCount;
            return false;
        }
        dstPtr = eeRam + maskedAddr;
    }

    // 复用内部缓存的 SwsContext 一次性完成 YUV -> RGBA32 转换
    if (!ext.pool.convertFrontToRgba32(dstPtr,
                                       static_cast<int>(strideBytes64),
                                       dstWidth,
                                       dstHeight,
                                       fixedAlpha))
    {
        ++ext.hostFallbackCount;
        return false;
    }

    if (outPts != nullptr)
        *outPts = pts;
    if (outDts != nullptr)
        *outDts = dts;

    ext.pool.popFront();
    return true;
}

// [落点 6：sceMpegFlush / sceMpegClearRefBuff / sceMpegReset 清空钩子]
// 在对应函数清空旧队列与 avcodec_flush_buffers 之前调用：
static void flushZeroCopyQueueOnReset(MpegZeroCopyHostExt &ext, const char *reasonTag)
{
    ext.logPerfSummary(reasonTag);
    // 仅 unref 并清空环形槽位，保留预分配 AVFrame 与 SwsContext 缓存，不产生额外分配
    ext.pool.resetQueue();
}