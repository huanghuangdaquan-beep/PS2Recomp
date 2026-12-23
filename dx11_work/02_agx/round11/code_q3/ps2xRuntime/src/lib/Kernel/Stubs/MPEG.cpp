// ============================================================================
// [补丁块 1/5] 替换 HEAD L1–L35（头文件引入 + 帧序/统计/Sink/回退与 AB 校验辅助函数）
// ============================================================================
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

namespace ps2_stubs
{
    namespace
    {
        struct MpegDecodedFrame
        {
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
            std::vector<uint8_t> rgba;
        };

        // 统一帧序目录：保证池化帧与旧路径回退帧混排时严格维持显示序 FIFO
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
            uint64_t queuedZeroCopy = 0;
            uint64_t queuedLegacyFallback = 0;
            uint64_t convertFallbackFrames = 0;
            uint64_t backpressureHits = 0;
            uint64_t guestUploadFrames = 0;
            uint64_t guestUploadTotalUs = 0;
            uint64_t abCheckedFrames = 0;
            uint64_t abMismatchFrames = 0;
            uint32_t abWorstChannelDiff = 0;
        };

        struct MpegDecodeSink
        {
            std::deque<MpegDecodedFrame> *legacyFrames = nullptr;
            std::deque<MpegFrameOrderEntry> *frameOrder = nullptr;
            ps2x::MpegZeroCopyPipeline *zeroCopyPool = nullptr;
            MpegPerfCounters *perf = nullptr;
        };

#if PS2X_HAS_FFMPEG
        // 消费点池转换失败或 AB 校验时的精确旧路径参考转换（与 convertFrame 同参数 SWS_BILINEAR）
        bool fallbackConvertAvFrameToRgba(const AVFrame *frame, std::vector<uint8_t> &outRgba, uint8_t fixedAlpha = 0x80u)
        {
            if (!frame || frame->width <= 0 || frame->height <= 0)
            {
                return false;
            }
            const auto srcFmt = static_cast<AVPixelFormat>(frame->format);
            if (srcFmt == AV_PIX_FMT_NONE)
            {
                return false;
            }
            SwsContext *ctx = sws_getContext(
                frame->width, frame->height, srcFmt,
                frame->width, frame->height, AV_PIX_FMT_RGBA,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!ctx)
            {
                return false;
            }

            const size_t needBytes = static_cast<size_t>(frame->width) * static_cast<size_t>(frame->height) * 4u;
            outRgba.resize(needBytes);
            uint8_t *dstData[4] = {outRgba.data(), nullptr, nullptr, nullptr};
            int dstLinesize[4] = {frame->width * 4, 0, 0, 0};
            const int rows = sws_scale(ctx, frame->data, frame->linesize, 0, frame->height, dstData, dstLinesize);
            sws_freeContext(ctx);
            if (rows != frame->height)
            {
                return false;
            }
            if (fixedAlpha != 0xFFu)
            {
                for (size_t i = 3u; i < needBytes; i += 4u)
                {
                    outRgba[i] = fixedAlpha;
                }
            }
            return true;
        }

        // PS2X_MPEG_AB_VERIFY=1 时在消费点逐像素比对池输出与旧路径参考输出
        void verifyMpegRgbaAb(uint32_t mpegAddr,
                              uint32_t frameIdx,
                              const AVFrame *srcFrame,
                              std::vector<uint8_t> &poolRgba,
                              std::vector<uint8_t> &refScratch,
                              MpegPerfCounters &perf)
        {
            if (!srcFrame || !fallbackConvertAvFrameToRgba(srcFrame, refScratch, 0x80u))
            {
                return;
            }
            const size_t totalBytes = std::min(poolRgba.size(), refScratch.size());
            const int width = srcFrame->width;
            uint32_t maxDiff = 0u;
            uint64_t diffPixels = 0u;
            int firstDiffX = -1;
            int firstDiffY = -1;
            int firstDiffCh = -1;

            for (size_t px = 0u; px + 3u < totalBytes; px += 4u)
            {
                bool pixelDiff = false;
                for (int c = 0; c < 4; ++c)
                {
                    const uint32_t a = poolRgba[px + static_cast<size_t>(c)];
                    const uint32_t b = refScratch[px + static_cast<size_t>(c)];
                    const uint32_t d = a > b ? (a - b) : (b - a);
                    if (d > 0u)
                    {
                        pixelDiff = true;
                        if (d > maxDiff)
                        {
                            maxDiff = d;
                        }
                        if (firstDiffX < 0 && width > 0)
                        {
                            const size_t pIdx = px / 4u;
                            firstDiffX = static_cast<int>(pIdx % static_cast<size_t>(width));
                            firstDiffY = static_cast<int>(pIdx / static_cast<size_t>(width));
                            firstDiffCh = c;
                        }
                    }
                }
                if (pixelDiff)
                {
                    ++diffPixels;
                }
            }

            ++perf.abCheckedFrames;
            if (maxDiff > perf.abWorstChannelDiff)
            {
                perf.abWorstChannelDiff = maxDiff;
            }
            // 同用 SWS_BILINEAR 时理论容差为 0；允许跨 SIMD 舍入 <= 1 通道差，超限记 mismatch 并回退参考图
            constexpr uint32_t kMaxAllowedChannelDiff = 1u;
            if (maxDiff > kMaxAllowedChannelDiff)
            {
                ++perf.abMismatchFrames;
                std::cerr << "[MPEG:AB:MISMATCH] mpeg=0x" << std::hex << mpegAddr << std::dec
                          << " frame=" << frameIdx
                          << " maxDiff=" << maxDiff
                          << " diffPixels=" << diffPixels
                          << " first=(" << firstDiffX << "," << firstDiffY << ",ch=" << firstDiffCh << ")"
                          << " fallback=legacyRef" << std::endl;
                poolRgba = refScratch;
            }
            else if (ps2x::getFfmpegRuntimeConfig().mpegPerfLog && (frameIdx == 0u || (frameIdx % 60u) == 0u))
            {
                std::cerr << "[MPEG:AB:OK] mpeg=0x" << std::hex << mpegAddr << std::dec
                          << " frame=" << frameIdx
                          << " maxDiff=" << maxDiff
                          << " diffPixels=" << diffPixels << std::endl;
            }
        }
#endif

        void maybeEmitMpegPerfLog(uint32_t mpegAddr,
                                  const ps2x::MpegZeroCopyPipeline *pool,
                                  const MpegPerfCounters &perf,
                                  bool forceFlush)
        {
            if (!ps2x::getFfmpegRuntimeConfig().mpegPerfLog)
            {
                return;
            }
            if (!forceFlush && (perf.guestUploadFrames == 0u || (perf.guestUploadFrames % 120u) != 0u))
            {
                return;
            }
            const ps2x::MpegPerfSample s = pool ? pool->perfSample() : ps2x::MpegPerfSample{};
            std::cerr << "[MPEG:Perf] mpeg=0x" << std::hex << mpegAddr << std::dec
                      << " zcEnabled=" << (pool && pool->enabled() ? 1 : 0)
                      << " poolCap=" << (pool ? pool->capacity() : 0u)
                      << " poolHit=" << perf.queuedZeroCopy
                      << " poolMissLegacy=" << perf.queuedLegacyFallback
                      << " missFull=" << s.poolMissFull
                      << " missAlloc=" << s.poolMissAlloc
                      << " popped=" << s.framesPopped
                      << " releasedOnReset=" << s.framesReleasedOnReset
                      << " convertFallback=" << perf.convertFallbackFrames
                      << " swsRebuilds=" << s.swsRebuilds
                      << " backpressure=" << perf.backpressureHits
                      << " convertUs=" << s.totalConvertUs
                      << " uploadUs=" << perf.guestUploadTotalUs
                      << " abChecked=" << perf.abCheckedFrames
                      << " abMismatch=" << perf.abMismatchFrames
                      << " abMaxDiff=" << perf.abWorstChannelDiff
                      << std::endl;
        }