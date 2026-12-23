#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct AVFrame;

namespace ps2x
{
    struct MpegPerfSample
    {
        uint64_t framesPushed = 0;
        uint64_t framesPopped = 0;
        uint64_t framesReleasedOnReset = 0;
        uint64_t poolMissFull = 0;
        uint64_t poolMissAlloc = 0;
        uint64_t framesDirectRaw8 = 0;
        uint64_t framesConvertedRgba = 0;
        uint64_t swsRebuilds = 0;
        uint64_t fallbackCount = 0;
        uint64_t totalConvertUs = 0;
    };

    // 离线测试故障注入（生产默认全 false）
    struct MpegZeroCopyFaultInjection
    {
        bool failPushAlloc = false;
        bool failSwsContext = false;
        bool failSwsScale = false;
    };

    // 有界预分配 AVFrame 环形池 + SwsContext 缓存。
    // 受环境变量 PS2X_MPEG_ZERO_COPY（默认 0）与 PS2X_MPEG_POOL_CAPACITY（默认 4，[2,8]）控制；
    // 任何分配/格式/sws 异常均返回 false，由 MPEG.cpp 精确回退旧路径。
    class MpegZeroCopyPipeline
    {
    public:
        static constexpr size_t kMinRingCapacity = 2;
        static constexpr size_t kDefaultRingCapacity = 4;
        static constexpr size_t kMaxRingCapacity = 8;
        static constexpr size_t kRingCapacity = kDefaultRingCapacity;

        // capacity == 0 时读取 getFfmpegRuntimeConfig().mpegPoolCapacity
        explicit MpegZeroCopyPipeline(size_t capacity = 0);
        ~MpegZeroCopyPipeline();

        MpegZeroCopyPipeline(const MpegZeroCopyPipeline &) = delete;
        MpegZeroCopyPipeline &operator=(const MpegZeroCopyPipeline &) = delete;

        // 是否启用零拷贝路径（编译期含 FFmpeg、运行期 DLL 完备且 PS2X_MPEG_ZERO_COPY=1）
        bool enabled() const noexcept;

        // 清空队列中尚未消费的帧（对应 sceMpegReset / sceMpegClearRefBuff / 序列切换），保留预分配壳体
        void resetQueue();

        size_t capacity() const noexcept { return m_ring.size(); }
        size_t queuedCount() const noexcept { return m_count; }
        bool isEmpty() const noexcept { return m_count == 0; }
        bool isFull() const noexcept { return m_count >= m_ring.size(); }

        // 零分配接管刚解码出的 AVFrame（内部用 av_frame_move_ref 移入环形槽位，保留 PTS/DTS）。
        // 返回 false 时不修改 decodedFrame，调用方可安全走旧路径转换。
        bool pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts);

        // 查看队首帧（不弹出），用于查询宽高/PTS 或失败兜底/AB 校验
        const AVFrame *peekFront(int64_t *outPts = nullptr, int64_t *outDts = nullptr) const;

        // 仅当调用 sceMpegGetPicture 需要 RGBA32 时，复用缓存 SwsContext（SWS_BILINEAR，与旧路径等价）写入目标缓冲
        bool convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                  int dstWidth, int dstHeight, uint8_t fixedAlpha = 0x80u);

        // 弹出并 av_frame_unref 队首槽位
        void popFront();

        MpegPerfSample perfSample() const noexcept { return m_perf; }
        void setFaultInjectionForTesting(const MpegZeroCopyFaultInjection &fault) noexcept { m_fault = fault; }

    private:
        struct Slot
        {
            AVFrame *frame = nullptr;
            int64_t pts = 0;
            int64_t dts = 0;
            bool occupied = false;
        };

        struct SwsCache;
        std::unique_ptr<SwsCache> m_swsCache;
        std::vector<Slot> m_ring;
        size_t m_head = 0;
        size_t m_tail = 0;
        size_t m_count = 0;
        MpegPerfSample m_perf{};
        MpegZeroCopyFaultInjection m_fault{};
    };
}