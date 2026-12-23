#include "runtime/ps2_mpeg_frame_pool.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}
#endif

namespace ps2x
{
    struct MpegZeroCopyPipeline::SwsCache
    {
#if PS2X_HAS_FFMPEG
        SwsContext *ctx = nullptr;
        int srcW = 0;
        int srcH = 0;
        AVPixelFormat srcFmt = AV_PIX_FMT_NONE;
        int dstW = 0;
        int dstH = 0;
        AVPixelFormat dstFmt = AV_PIX_FMT_NONE;
        int flags = 0;

        void resetMeta() noexcept
        {
            srcW = 0;
            srcH = 0;
            srcFmt = AV_PIX_FMT_NONE;
            dstW = 0;
            dstH = 0;
            dstFmt = AV_PIX_FMT_NONE;
            flags = 0;
        }
#endif
        ~SwsCache()
        {
#if PS2X_HAS_FFMPEG
            if (ctx != nullptr)
            {
                sws_freeContext(ctx);
                ctx = nullptr;
            }
#endif
        }
    };

    MpegZeroCopyPipeline::MpegZeroCopyPipeline(size_t capacity)
        : m_swsCache(std::make_unique<SwsCache>())
    {
        const size_t configured = capacity != 0u ? capacity : getFfmpegRuntimeConfig().mpegPoolCapacity;
        const size_t clamped = std::clamp(configured, kMinRingCapacity, kMaxRingCapacity);
        m_ring.resize(clamped);
#if PS2X_HAS_FFMPEG
        // 仅在核心 DLL 就绪时预分配 AVFrame 壳体，避免缺库时误触发 delay-load
        if (getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
        {
            for (auto &slot : m_ring)
                slot.frame = av_frame_alloc();
        }
#endif
    }

    MpegZeroCopyPipeline::~MpegZeroCopyPipeline()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.frame != nullptr)
            {
                av_frame_free(&slot.frame);
                slot.frame = nullptr;
            }
        }
#endif
    }

    bool MpegZeroCopyPipeline::enabled() const noexcept
    {
#if PS2X_HAS_FFMPEG
        const auto &cfg = getFfmpegRuntimeConfig();
        return cfg.mpegZeroCopy && cfg.dllProbe.hasCoreVideo();
#else
        return false;
#endif
    }

    void MpegZeroCopyPipeline::resetQueue()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.occupied)
            {
                ++m_perf.framesReleasedOnReset;
            }
            if (slot.frame != nullptr)
            {
                // 归还 AVBufferRef 引用计数，但不销毁 AVFrame 壳体以便下轮复用
                av_frame_unref(slot.frame);
            }
            slot.pts = 0;
            slot.dts = 0;
            slot.occupied = false;
        }
#else
        m_perf.framesReleasedOnReset += m_count;
#endif
        m_head = 0;
        m_tail = 0;
        m_count = 0;
    }

    bool MpegZeroCopyPipeline::pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts)
    {
#if !PS2X_HAS_FFMPEG
        (void)decodedFrame;
        (void)pts;
        (void)dts;
        return false;
#else
        if (!enabled() || decodedFrame == nullptr)
        {
            return false;
        }
        if (isFull())
        {
            ++m_perf.poolMissFull;
            ++m_perf.fallbackCount;
            return false;
        }
        if (m_fault.failPushAlloc)
        {
            ++m_perf.poolMissAlloc;
            ++m_perf.fallbackCount;
            return false;
        }

        Slot &slot = m_ring[m_tail];
        if (slot.frame == nullptr)
        {
            slot.frame = av_frame_alloc();
            if (slot.frame == nullptr)
            {
                ++m_perf.poolMissAlloc;
                ++m_perf.fallbackCount;
                return false;
            }
        }

        // 零拷贝引用转移：仅转移 AVBufferRef 引用计数，不复制 YUV 像素，失败前不触碰 decodedFrame
        av_frame_unref(slot.frame);
        av_frame_move_ref(slot.frame, decodedFrame);
        slot.pts = pts;
        slot.dts = dts;
        slot.occupied = true;

        m_tail = (m_tail + 1u) % m_ring.size();
        ++m_count;
        ++m_perf.framesPushed;
        return true;
#endif
    }

    const AVFrame *MpegZeroCopyPipeline::peekFront(int64_t *outPts, int64_t *outDts) const
    {
        if (m_count == 0u || m_ring.empty())
        {
            return nullptr;
        }
        const Slot &slot = m_ring[m_head];
        if (!slot.occupied || slot.frame == nullptr)
        {
            return nullptr;
        }
        if (outPts != nullptr)
        {
            *outPts = slot.pts;
        }
        if (outDts != nullptr)
        {
            *outDts = slot.dts;
        }
        return slot.frame;
    }

    bool MpegZeroCopyPipeline::convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                                    int dstWidth, int dstHeight, uint8_t fixedAlpha)
    {
#if !PS2X_HAS_FFMPEG
        (void)dstRgba;
        (void)dstStrideBytes;
        (void)dstWidth;
        (void)dstHeight;
        (void)fixedAlpha;
        return false;
#else
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 ||
            dstStrideBytes < dstWidth * 4 || m_count == 0u)
        {
            return false;
        }

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 与旧路径 convertFrame 保持一致的 SWS_BILINEAR：YUV420P 色度 2x2 上采样逐像素 0 差值
        const int swsFlags = SWS_BILINEAR;

        if (m_fault.failSwsContext)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        if (m_swsCache->ctx == nullptr ||
            m_swsCache->srcW != f->width || m_swsCache->srcH != f->height ||
            m_swsCache->srcFmt != srcFmt ||
            m_swsCache->dstW != dstWidth || m_swsCache->dstH != dstHeight ||
            m_swsCache->dstFmt != AV_PIX_FMT_RGBA || m_swsCache->flags != swsFlags)
        {
            // sws_getCachedContext 在重建时会自动释放旧 ctx；若返回 nullptr，旧 ctx 也已释放，需清元数据
            SwsContext *newCtx = sws_getCachedContext(
                m_swsCache->ctx,
                f->width, f->height, srcFmt,
                dstWidth, dstHeight, AV_PIX_FMT_RGBA,
                swsFlags, nullptr, nullptr, nullptr);
            if (newCtx == nullptr)
            {
                m_swsCache->ctx = nullptr;
                m_swsCache->resetMeta();
                ++m_perf.fallbackCount;
                return false;
            }
            m_swsCache->ctx = newCtx;
            m_swsCache->srcW = f->width;
            m_swsCache->srcH = f->height;
            m_swsCache->srcFmt = srcFmt;
            m_swsCache->dstW = dstWidth;
            m_swsCache->dstH = dstHeight;
            m_swsCache->dstFmt = AV_PIX_FMT_RGBA;
            m_swsCache->flags = swsFlags;
            ++m_perf.swsRebuilds;
        }

        if (m_fault.failSwsScale)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto t0 = std::chrono::steady_clock::now();
        uint8_t *dstData[4] = {dstRgba, nullptr, nullptr, nullptr};
        int dstLinesize[4] = {dstStrideBytes, 0, 0, 0};

        const int outH = sws_scale(m_swsCache->ctx, f->data, f->linesize, 0, f->height, dstData, dstLinesize);
        if (outH != dstHeight)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        // 原地写入 PS2 固定 Alpha（0x80），与 writeDecodedFrameToGuest 语义一致
        if (fixedAlpha != 0xFFu)
        {
            for (int y = 0; y < dstHeight; ++y)
            {
                uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(dstStrideBytes);
                for (int x = 0; x < dstWidth; ++x)
                {
                    row[x * 4 + 3] = fixedAlpha;
                }
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        m_perf.totalConvertUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        ++m_perf.framesConvertedRgba;
        return true;
#endif
    }

    void MpegZeroCopyPipeline::popFront()
    {
        if (m_count == 0u || m_ring.empty())
        {
            return;
        }
#if PS2X_HAS_FFMPEG
        Slot &slot = m_ring[m_head];
        if (slot.frame != nullptr)
        {
            av_frame_unref(slot.frame);
        }
        slot.pts = 0;
        slot.dts = 0;
        slot.occupied = false;
#endif
        m_head = (m_head + 1u) % m_ring.size();
        --m_count;
        ++m_perf.framesPopped;
    }
}