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

    MpegZeroCopyPipeline::MpegZeroCopyPipeline()
        : m_swsCache(std::make_unique<SwsCache>())
    {
#if PS2X_HAS_FFMPEG
        // 启动时一次性预分配 4 个 AVFrame 壳体，避免播放期间每帧 av_frame_alloc/free
        for (auto &slot : m_ring)
            slot.frame = av_frame_alloc();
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
        return getFfmpegRuntimeConfig().mpegZeroCopy;
#else
        return false;
#endif
    }

    void MpegZeroCopyPipeline::resetQueue()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.frame != nullptr)
                av_frame_unref(slot.frame);
            slot.pts = 0;
            slot.dts = 0;
            slot.occupied = false;
        }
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
        if (!enabled() || decodedFrame == nullptr || isFull())
            return false;

        Slot &slot = m_ring[m_tail];
        if (slot.frame == nullptr)
        {
            slot.frame = av_frame_alloc();
            if (slot.frame == nullptr)
                return false;
        }

        // 零拷贝引用转移：仅转移 AVBufferRef 引用计数，不复制像素数据
        av_frame_unref(slot.frame);
        av_frame_move_ref(slot.frame, decodedFrame);
        slot.pts = pts;
        slot.dts = dts;
        slot.occupied = true;

        m_tail = (m_tail + 1u) % kRingCapacity;
        ++m_count;
        ++m_perf.framesPushed;
        return true;
#endif
    }

    const AVFrame *MpegZeroCopyPipeline::peekFront(int64_t *outPts, int64_t *outDts) const
    {
        if (m_count == 0)
            return nullptr;
        const Slot &slot = m_ring[m_head];
        if (!slot.occupied || slot.frame == nullptr)
            return nullptr;
        if (outPts != nullptr)
            *outPts = slot.pts;
        if (outDts != nullptr)
            *outDts = slot.dts;
        return slot.frame;
    }

    bool MpegZeroCopyPipeline::extractFrontRaw8(uint8_t *dstBuffer, size_t dstBytes,
                                                uint32_t startMbX, uint32_t startMbY,
                                                uint32_t mbWidth, uint32_t mbHeight)
    {
#if !PS2X_HAS_FFMPEG
        (void)dstBuffer;
        (void)dstBytes;
        (void)startMbX;
        (void)startMbY;
        (void)mbWidth;
        (void)mbHeight;
        return false;
#else
        if (!enabled() || dstBuffer == nullptr || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P))
        {
            // 非 YUV420P 格式安全回退旧路径
            ++m_perf.fallbackCount;
            return false;
        }

        const size_t totalMbs = static_cast<size_t>(mbWidth) * static_cast<size_t>(mbHeight);
        if (dstBytes < totalMbs * 384u)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const int frameW = f->width;
        const int frameH = f->height;
        const int chromaW = (frameW + 1) / 2;
        const int chromaH = (frameH + 1) / 2;

        // 按 PS2 RAW8 宏块顺序（每块 256B Y + 64B Cb + 64B Cr）直接从 YUV 平面切出，零 swscale 开销
        uint8_t *out = dstBuffer;
        for (uint32_t my = 0; my < mbHeight; ++my)
        {
            for (uint32_t mx = 0; mx < mbWidth; ++mx)
            {
                const int px = static_cast<int>((startMbX + mx) * 16u);
                const int py = static_cast<int>((startMbY + my) * 16u);

                // 16x16 Luma
                for (int y = 0; y < 16; ++y)
                {
                    const int sy = std::min(py + y, frameH - 1);
                    const uint8_t *srcRow = f->data[0] + sy * f->linesize[0];
                    if (px + 16 <= frameW)
                    {
                        std::memcpy(out, srcRow + px, 16u);
                    }
                    else
                    {
                        for (int x = 0; x < 16; ++x)
                            out[x] = srcRow[std::min(px + x, frameW - 1)];
                    }
                    out += 16;
                }

                // 8x8 Cb 与 8x8 Cr
                const int cx = px / 2;
                const int cy = py / 2;
                for (int plane = 1; plane <= 2; ++plane)
                {
                    for (int y = 0; y < 8; ++y)
                    {
                        const int sy = std::min(cy + y, chromaH - 1);
                        const uint8_t *srcRow = f->data[plane] + sy * f->linesize[plane];
                        if (cx + 8 <= chromaW)
                        {
                            std::memcpy(out, srcRow + cx, 8u);
                        }
                        else
                        {
                            for (int x = 0; x < 8; ++x)
                                out[x] = srcRow[std::min(cx + x, chromaW - 1)];
                        }
                        out += 8;
                    }
                }
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        m_perf.totalConvertUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        ++m_perf.framesDirectRaw8;
        return true;
#endif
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
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || f->width <= 0 || f->height <= 0)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 同分辨率时用 SWS_POINT 跳过缩放滤波；需要缩放时用 SWS_FAST_BILINEAR 适配 2C4T
        const int swsFlags = (f->width == dstWidth && f->height == dstHeight) ? SWS_POINT : SWS_FAST_BILINEAR;

        if (m_swsCache->ctx == nullptr ||
            m_swsCache->srcW != f->width || m_swsCache->srcH != f->height ||
            m_swsCache->srcFmt != srcFmt ||
            m_swsCache->dstW != dstWidth || m_swsCache->dstH != dstHeight ||
            m_swsCache->dstFmt != AV_PIX_FMT_RGBA || m_swsCache->flags != swsFlags)
        {
            m_swsCache->ctx = sws_getCachedContext(
                m_swsCache->ctx,
                f->width, f->height, srcFmt,
                dstWidth, dstHeight, AV_PIX_FMT_RGBA,
                swsFlags, nullptr, nullptr, nullptr);
            if (m_swsCache->ctx == nullptr)
            {
                ++m_perf.fallbackCount;
                return false;
            }
            m_swsCache->srcW = f->width;
            m_swsCache->srcH = f->height;
            m_swsCache->srcFmt = srcFmt;
            m_swsCache->dstW = dstWidth;
            m_swsCache->dstH = dstHeight;
            m_swsCache->dstFmt = AV_PIX_FMT_RGBA;
            m_swsCache->flags = swsFlags;
            ++m_perf.swsRebuilds;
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

        // 若目标需要 PS2 0x80 Alpha，原地修正 Alpha 通道，避免额外整帧拷贝
        if (fixedAlpha != 0xFFu)
        {
            for (int y = 0; y < dstHeight; ++y)
            {
                uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(dstStrideBytes);
                for (int x = 0; x < dstWidth; ++x)
                    row[x * 4 + 3] = fixedAlpha;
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
        if (m_count == 0)
            return;
#if PS2X_HAS_FFMPEG
        Slot &slot = m_ring[m_head];
        if (slot.frame != nullptr)
            av_frame_unref(slot.frame);
        slot.occupied = false;
#endif
        m_head = (m_head + 1u) % kRingCapacity;
        --m_count;
        ++m_perf.framesPopped;
    }
}