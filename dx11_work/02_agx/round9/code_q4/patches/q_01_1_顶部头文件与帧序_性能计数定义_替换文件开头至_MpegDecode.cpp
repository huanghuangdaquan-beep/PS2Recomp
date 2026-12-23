#include "Common.h"
#include "MPEG.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"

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

        // 统一帧序描述符：保证零拷贝池帧与回退旧 RGBA 帧严格按 FIFO 顺序消费
        struct MpegFrameOrderEntry
        {
            bool fromZeroCopyPool = false;
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
        };

        // PS2X_MPEG_PERF_LOG=1 诊断计数：覆盖入队、零拷贝回退、宏块条带上传耗时
        struct MpegPerfCounters
        {
            uint64_t queuedZeroCopy = 0u;
            uint64_t queuedLegacyFallback = 0u;
            uint64_t backpressureHits = 0u;
            uint64_t guestUploadFrames = 0u;
            uint64_t guestUploadRaw8Frames = 0u;
            uint64_t guestUploadTotalUs = 0u;
            uint64_t convertFallbackFrames = 0u;
        };

        void maybeEmitMpegPerfLog(uint32_t mpegAddr,
                                  const ps2x::MpegZeroCopyPipeline &pool,
                                  const MpegPerfCounters &perf,
                                  bool forceFlush)
        {
            const auto &cfg = ps2x::getFfmpegRuntimeConfig();
            if (!cfg.mpegPerfLog)
            {
                return;
            }
            const uint64_t totalServed = perf.guestUploadFrames + perf.guestUploadRaw8Frames;
            if (!forceFlush && (totalServed == 0u || (totalServed % 60u) != 0u))
            {
                return;
            }
            const ps2x::MpegPerfSample ps = pool.perfSample();
            const double avgUploadMs = totalServed > 0u
                                           ? (static_cast<double>(perf.guestUploadTotalUs) * 1e-3) / static_cast<double>(totalServed)
                                           : 0.0;
            std::fprintf(stderr,
                         "[MPEG:PERF] mpeg=0x%08x zc=%d push=%llu pop=%llu raw8=%llu rgba=%llu "
                         "swsRebuild=%llu fallback=%llu(conv=%llu) bp=%llu avgUploadMs=%.3f\n",
                         mpegAddr,
                         pool.enabled() ? 1 : 0,
                         static_cast<unsigned long long>(perf.queuedZeroCopy),
                         static_cast<unsigned long long>(ps.framesPopped),
                         static_cast<unsigned long long>(perf.guestUploadRaw8Frames),
                         static_cast<unsigned long long>(perf.guestUploadFrames),
                         static_cast<unsigned long long>(ps.swsRebuilds),
                         static_cast<unsigned long long>(perf.queuedLegacyFallback + ps.fallbackCount),
                         static_cast<unsigned long long>(perf.convertFallbackFrames),
                         static_cast<unsigned long long>(perf.backpressureHits),
                         avgUploadMs);
        }