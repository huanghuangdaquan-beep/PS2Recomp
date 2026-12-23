生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 部署MPEG零拷贝池、音频重采样及降级验证方案
[Agent 状态] 实现MPEG零拷贝帧池回退逻辑
[Agent 状态] 挂接音频Swresample混音与重采样补丁
[Agent 状态] 配置FFmpeg库实机降级自动隔离方案
[Agent 状态] 复核Capture与Recorder帧序列时序参数
[思考] 编写软件补丁方案
模型输出:
# 结论与裁决总览

1. **① MPEG 零拷贝帧池（`MPEG.cpp`）**：
   - **精确定位**：HEAD `MPEG.cpp` 的解码写回点在 `MpegFfmpegDecoder::receiveFrames`（L296–324）调用的 `MpegFfmpegDecoder::convertFrame`（L326–384，每帧 `decoded.rgba.resize(...)` + `sws_scale`）；取画与写回 Guest RDRAM 点在 `sceMpegGetPicture`（L1667–1789）与 `writeDecodedFrameToGuest`（L1091–1139）。
   - **核对发现的 3 处阻塞缺陷（已在下方补丁修正）**：
     1. `MpegZeroCopyPipeline` 禁用了拷贝与移动构造/赋值，若按 round9 参考直接作为值成员放入 `MpegPlaybackState`，会导致 `playback = makeFreshPlaybackState()` / `playback = std::move(resetState)` **编译失败**；改为 `std::unique_ptr<ps2x::MpegZeroCopyPipeline>` 惰性创建，同时保证默认 `PS2X_MPEG_ZERO_COPY=0` 时零 `AVFrame` 预分配。
     2. HEAD 的 `sceMpegAddBs`、`sceMpegDemuxPss`、`sceMpegDemuxPssRing` 用 `playback.decodedFrames.size()` 判定是否唤醒 `waitExternal`，若帧进入零拷贝池会导致 `decodedFrames` 恒为 0 而**死等不唤醒**；统一改为 `playback.queuedPictureCount()`（即 `frameOrder.size()`）。
     3. round9 参考在 `sceMpegGetPicture` 中将 `rgbaScratch` 整帧拷贝到 `poolRgbaOut`（多一次 memcpy）且 `convertFrontToRgba32` 失败时直接 `popFront()` **丢帧**；改为 `std::swap` 复用容量零拷贝，并在失败时从 `peekFront()` 走旧 `sws_getContext` 兜底转换后再弹槽，确保不丢帧不越界。
2. **② 音频 swresample 混音/输出点（`ps2_audio_stream.{h,cpp}` + `ps2_audio_resampler.{h,cpp}`）**：
   - **裁决**：严格执行**先 SPU2 手写混音、后宿主输出重采样**。重采样落点在 `Spu2AudioOutput::submit`（EE 线程）：`onAudioPcmS16` 吃原始 48 kHz 立体声 S16（与录像器 AAC 采样率对齐），宿主输出按 `hostSampleRate`（新增可选 env `PS2X_AUDIO_HOST_RATE`，默认 0 = 48000 Hz 直通）走流式持久化 `SwrContext`（消除块边界爆音），`Spu2FrameRing::pop` 音频回调线程维持无锁零分配线性漂移微调。开启 `PS2X_AUDIO_SWR_AB_VERIFY=1` 时逐块与手写线性参考做 RMS/峰值/帧数/能量比对照，超阈值自动熔断回退手写路径。
3. **③ 缺 DLL 实机降级验证（`ps2_ffmpeg_config.{h,cpp}` + `CopyFfmpegDlls.cmake`）**：
   - **裁决**：现网 `ps2_ffmpeg_config.cpp` 缺少 `PS2X_FFMPEG_DISABLE`、`PS2X_FFMPEG_DIR` 严格目录隔离、`SetThreadErrorMode` 禁弹窗与缺失库名诊断日志。补齐后可在**不删改磁盘真实 DLL** 的前提下，通过 `PS2X_FFMPEG_DIR=<空目录>` 或 `PS2X_FFMPEG_DISABLE=1` 100% 复现缺库自动关开关、打缺失库名日志、回退 CPU 路径。同时给出 `CopyFfmpegDlls.cmake` 双向变量名兼容桥接，不破坏 HEAD `POST_BUILD` 拷贝。
4. **④ capture/recorder 现状复核（`ps2_recorder.cpp`）**：
   - **裁决：需要最小补丁**。三后端（CPU/DX11/GLHW）`GsCaptureHookScope` 外层作用域与 `submit` 调用点已足够，无需改动；但 `Ps2Recorder` 内部存在 4 处实机缺陷必须修复：
     1. `saveScreenshotRgba` 未检 `dllProbe.hasCoreIpu()`，在编译含 FFmpeg 但运行期缺库/探针注入缺库时仍调用 PNG 编码器，导致 `test_ffmpeg_degrade_offline.cpp` 的 BMP 头 `'B','M'` 断言失败。
     2. `submitVideoFrameRgba` 满队丢帧时未递增 `m_nextVideoPts`，导致 2C4T 编码丢帧后视频时间戳停滞、音画漂移。
     3. `stop()` 退出前未冲刷 `audioCodecCtx` 且未在 `muxMutex` 屏障下等待在途 `submitAudioPcmS16`，存在尾帧丢失与退出竞态。
     4. `start()` 未校验 `dllProbe.hasCoreRecord()`，且 `submitVideoFrameRgba` / `saveScreenshotRgba` / `writeBmp24` 缺少 `strideBytes < width * 4` 下界保护。

---

# ① MPEG.cpp 取画/写回点零拷贝帧池最小可编译/可回退子集

### 落点与配置口径
- **HEAD `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` 精确落点**：
  - 头文件区：L1–L21（追加 `ps2_ffmpeg_config.h`、`ps2_mpeg_frame_pool.h`、`<chrono>`）。
  - 解码写回点：`MpegFfmpegDecoder::feed`（L68）、`flush`（L147）、`sendPacket`（L252）、`receiveFrames`（L296）、`convertFrame`（L326–384）。
  - 播放状态与时序/背压：`MpegPlaybackState`（L421–447）、`decodedFrameIntervalQ32`（L571）、`presentationTickForFrame`（L610）、`flushDecoderIfEnded`（L683）、`feedElementaryStream`（L691）、`mpegDemuxBackpressured`（L902）。
  - 取画与写回 Guest RDRAM 点：`writeDecodedFrameToGuest`（L1091–1139）、`sceMpegGetPicture`（L1667–1789）、`sceMpegGetPictureRAW8`（L1791）、`sceMpegGetPictureRAW8xy`（L1796）。
  - 队列状态联动点：`enqueueMpegDecodedFrameForTesting`（L1219）、`sceMpegFlush`（L1296）、`sceMpegAddBs`（L1320）、`sceMpegClearRefBuff`（L1365）、`sceMpegDelete`（L1465）、`sceMpegDemuxPss`（L1479）、`sceMpegDemuxPssRing`（L1546）、`sceMpegIsEnd`（L1820）、`sceMpegIsRefBuffEmpty`（L1859）、`sceMpegReset`（L1869）。
- **开关与配置项**：
  - Env 名：`PS2X_MPEG_ZERO_COPY`（默认 `0`）、`PS2X_MPEG_PERF_LOG`（默认 `0`）。
  - 配置字段：`ps2x::FfmpegRuntimeConfig::mpegZeroCopy`（默认 `false`，且必须满足 `dllProbe.hasCoreVideo()`）、`mpegPerfLog`（默认 `false`）。
  - 读取落点：`MpegZeroCopyPipeline::enabled()` 与 `MpegPlaybackState::ensureZeroCopyPool()`。
- **帧池容量、帧序与 12GB UMA 内存上限**：
  - **容量与复用**：固定 4 槽预分配 `AVFrame` 环形池（`MpegZeroCopyPipeline::kRingCapacity = 4`），解码出帧时以 `av_frame_move_ref` 零拷贝接管 `AVBufferRef`，消费后 `av_frame_unref` 回收槽位；`rgbaScratch` 跨帧 `std::swap` 复用容量，消除每帧 `std::vector` 分配与 UMA 缺页开销。
  - **解码顺序 vs 显示顺序**：`avcodec_receive_frame` 内部已完成 MPEG-2 I/P/B 帧从解码序（DTS）到显示序（PTS）的重排。`playback.frameOrder` 按 `avcodec_receive_frame` 输出顺序严格 FIFO 记录每帧来源（`fromZeroCopyPool = true/false`）；单次 `feed()` 突发超 4 槽或遇到非 YUV420P 格式时，溢出帧无缝落入旧 `decodedFrames` 队列并记 `fromZeroCopyPool = false`，取画端严格按 `frameOrder` 队首弹出，零乱序、零丢帧。
  - **12GB UMA 内存上限**：PS2 FMV 典型 640×448 YUV420P 下 4 槽 ≈ 1.72 MiB + `rgbaScratch` 1 帧 ≈ 1.15 MiB，合计 < 3 MiB；即便 1080p 极限也 < 21 MiB，配合 `mpegDemuxBackpressured` 在池满（4 槽）或队列达 `kMaxDecodedPicturesAhead`（8 帧）时返回 0 字节背压，绝对不会耗尽 DDR3-1333 UMA 带宽与内存。

### 补丁代码（函数级完整替换片段）

**落点 1：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` L1–L21（头文件区追加）**
```cpp
#include "Common.h"
#include "MPEG.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"

#if !defined(PS2X_HAS_FFMPEG)
#define PS2X_HAS_FFMPEG 1
#endif

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libswscale/swscale.h>
}
#endif

#include <chrono>
#include <deque>
#include <memory>

#include "Syscalls/Helpers/State.h"
```

**落点 2：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` L24–L407（替换 `MpegDecodedFrame` 至 `MpegFfmpegDecoder` 完整定义）**
```cpp
        struct MpegDecodedFrame
        {
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
            std::vector<uint8_t> rgba;
        };

        // 统一帧序元数据：avcodec_receive_frame 已按显示序（PTS）输出，
        // 通过 fromZeroCopyPool 标识该帧在环形池还是旧 RGBA 回退队列，保证混合突发下严格 FIFO。
        struct MpegFrameOrderEntry
        {
            bool fromZeroCopyPool = false;
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
        };

        struct MpegPerfCounters
        {
            uint64_t queuedZeroCopy = 0u;
            uint64_t queuedLegacyFallback = 0u;
            uint64_t backpressureHits = 0u;
            uint64_t convertFallbackFrames = 0u;
            uint64_t guestUploadFrames = 0u;
            uint64_t guestUploadRaw8Frames = 0u;
            uint64_t guestUploadTotalUs = 0u;
        };

        struct MpegDecodeSink
        {
            std::deque<MpegDecodedFrame> *legacyFrames = nullptr;
            std::deque<MpegFrameOrderEntry> *frameOrder = nullptr;
            ps2x::MpegZeroCopyPipeline *zeroCopyPool = nullptr;
            MpegPerfCounters *perf = nullptr;
        };

        void maybeEmitMpegPerfLog(uint32_t mpegAddr,
                                  const ps2x::MpegZeroCopyPipeline *pool,
                                  const MpegPerfCounters &perf,
                                  bool forceFlush)
        {
            if (!ps2x::getFfmpegRuntimeConfig().mpegPerfLog)
            {
                return;
            }
            const uint64_t totalServed = perf.guestUploadFrames + perf.guestUploadRaw8Frames;
            if (!forceFlush && (totalServed == 0u || (totalServed % 120u) != 0u))
            {
                return;
            }
            const ps2x::MpegPerfSample ps = pool ? pool->perfSample() : ps2x::MpegPerfSample{};
            std::cerr << "[MPEG:PERF] mpeg=0x" << std::hex << mpegAddr << std::dec
                      << " zcQueued=" << perf.queuedZeroCopy
                      << " legacyFallback=" << perf.queuedLegacyFallback
                      << " convFallback=" << perf.convertFallbackFrames
                      << " backpressure=" << perf.backpressureHits
                      << " rgbaServed=" << perf.guestUploadFrames
                      << " raw8Served=" << perf.guestUploadRaw8Frames
                      << " poolPush=" << ps.framesPushed
                      << " poolPop=" << ps.framesPopped
                      << " swsRebuilds=" << ps.swsRebuilds
                      << " convUs=" << ps.totalConvertUs
                      << " uploadUs=" << perf.guestUploadTotalUs
                      << std::endl;
        }

#if PS2X_HAS_FFMPEG
        std::string ffmpegErrorString(int err)
        {
            std::array<char, AV_ERROR_MAX_STRING_SIZE> buffer{};
            if (av_strerror(err, buffer.data(), buffer.size()) < 0)
            {
                return "unknown FFmpeg error";
            }
            return std::string(buffer.data());
        }

        void configureFfmpegLogLevel()
        {
            static std::once_flag s_once;
            std::call_once(s_once, []
                           {
#if AGRESSIVE_LOGS
                               av_log_set_level(AV_LOG_WARNING);
#else
                               av_log_set_level(AV_LOG_ERROR);
#endif
                           });
        }

        // 零拷贝池 convertFrontToRgba32 异常时的不丢帧兜底：直接从队首 AVFrame 走旧 sws_getContext 转 RGBA
        bool fallbackConvertAvFrameToRgba(const AVFrame *srcFrame, std::vector<uint8_t> &outRgba)
        {
            if (!srcFrame || srcFrame->width <= 0 || srcFrame->height <= 0 || srcFrame->format == AV_PIX_FMT_NONE)
            {
                return false;
            }
            SwsContext *sws = sws_getContext(
                srcFrame->width, srcFrame->height, static_cast<AVPixelFormat>(srcFrame->format),
                srcFrame->width, srcFrame->height, AV_PIX_FMT_RGBA,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws)
            {
                return false;
            }
            outRgba.resize(static_cast<size_t>(srcFrame->width) * static_cast<size_t>(srcFrame->height) * 4u);
            uint8_t *dstData[4] = {outRgba.data(), nullptr, nullptr, nullptr};
            int dstLinesize[4] = {srcFrame->width * 4, 0, 0, 0};
            const int rows = sws_scale(sws, srcFrame->data, srcFrame->linesize, 0, srcFrame->height, dstData, dstLinesize);
            sws_freeContext(sws);
            return rows > 0;
        }

        class MpegFfmpegDecoder
        {
        public:
            MpegFfmpegDecoder() = default;

            ~MpegFfmpegDecoder()
            {
                reset();
            }

            MpegFfmpegDecoder(const MpegFfmpegDecoder &) = delete;
            MpegFfmpegDecoder &operator=(const MpegFfmpegDecoder &) = delete;

            bool feed(const uint8_t *data, size_t size, MpegDecodeSink &sink, int64_t pts90k = -1, int64_t dts90k = -1)
            {
                if (!data || size == 0)
                {
                    return true;
                }

                // 运行期 DLL 探针防线：核心视频库缺失时不触发 FFmpeg 调用
                if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
                {
                    return false;
                }

                if (!ensureInitialized())
                {
                    return false;
                }

                static uint32_t s_feedLogCount = 0u;
                const bool shouldLog = (s_feedLogCount < 32u);
                if (shouldLog)
                    ++s_feedLogCount;

                size_t totalParsed = 0u;
                size_t totalPacketsSent = 0u;
                const size_t framesBefore = sink.frameOrder ? sink.frameOrder->size() : 0u;

                const uint8_t *cursor = data;
                size_t remaining = size;
                int64_t parserPts = pts90k >= 0 ? pts90k : AV_NOPTS_VALUE;
                int64_t parserDts = dts90k >= 0 ? dts90k : AV_NOPTS_VALUE;
                while (remaining > 0)
                {
                    uint8_t *packetData = nullptr;
                    int packetSize = 0;
                    const int chunk = static_cast<int>(std::min<size_t>(
                        remaining, static_cast<size_t>(std::numeric_limits<int>::max())));
                    const int used = av_parser_parse2(
                        m_parser,
                        m_codecCtx,
                        &packetData,
                        &packetSize,
                        cursor,
                        chunk,
                        parserPts,
                        parserDts,
                        0);
                    if (used < 0)
                    {
                        std::cerr << "[MPEG] parser failed: " << ffmpegErrorString(used) << std::endl;
                        return false;
                    }
                    if (used == 0 && packetSize == 0)
                    {
                        break;
                    }

                    totalParsed += static_cast<size_t>(used);
                    cursor += used;
                    remaining -= static_cast<size_t>(used);

                    if (used > 0)
                    {
                        parserPts = AV_NOPTS_VALUE;
                        parserDts = AV_NOPTS_VALUE;
                    }

                    if (packetSize > 0)
                    {
                        ++totalPacketsSent;
                        if (!sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                        {
                            return false;
                        }
                    }
                }

                if (shouldLog && sink.frameOrder)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:feed] inSize=" << size
                                  << " parsed=" << totalParsed
                                  << "
WebChannel 会话已建立并关闭 (SID=DnqTmy...hESw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_455b700f751f26f0 requestId=r_0125d682e438513c responseId=rc_53ae5a61a91e0b81
生成遥测: 出 3.8K tok · 解码 27.6 t/s (峰值 90) · 端到端 15.4 t/s · 首字 84.9s · 总 247.5s
