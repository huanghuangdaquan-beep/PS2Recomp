#pragma once

#include <cstdint>
#include <optional>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    struct FfmpegDllProbeResult
    {
        bool compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
        bool avcodec = false;
        bool avformat = false;
        bool avutil = false;
        bool swscale = false;
        bool swresample = false;

        bool hasCoreIpu() const noexcept { return compiledWithFfmpeg && avcodec && avutil; }
        bool hasCoreVideo() const noexcept { return compiledWithFfmpeg && avcodec && avutil && swscale; }
        bool hasCoreAudio() const noexcept { return compiledWithFfmpeg && avutil && swresample; }
        bool hasCoreRecord() const noexcept { return compiledWithFfmpeg && avcodec && avformat && avutil && swscale; }
        bool allCoreReady() const noexcept { return hasCoreRecord() && swresample; }
    };

    struct FfmpegRuntimeConfig
    {
        FfmpegDllProbeResult dllProbe{};

        bool ffmpegDisabled = false;       // PS2X_FFMPEG_DISABLE，默认 0
        std::string ffmpegDir;             // PS2X_FFMPEG_DIR，默认空；非空时严格仅在该目录探针

        bool ipuFfmpegDecode = false;      // PS2X_IPU_FFMPEG_DECODE，默认 0
        bool ipuFfmpegAbVerify = false;    // PS2X_IPU_FFMPEG_AB_VERIFY，默认 0

        bool mpegZeroCopy = false;         // PS2X_MPEG_ZERO_COPY，默认 0
        bool mpegPerfLog = false;          // PS2X_MPEG_PERF_LOG，默认 0

        bool audioSwrResample = false;     // PS2X_AUDIO_SWR_RESAMPLE，默认 0
        bool audioSwrAbVerify = false;     // PS2X_AUDIO_SWR_AB_VERIFY，默认 0
        uint32_t audioHostSampleRate = 0u; // PS2X_AUDIO_HOST_RATE，默认 0（跟随 48000 Hz）

        bool recordEnabled = false;        // PS2X_RECORD_MP4，默认 0
        std::string recordPath;
        int64_t recordBitrate = 4000000;   // PS2X_RECORD_BITRATE，默认 4 Mbps
        int recordThreads = 1;             // PS2X_RECORD_THREADS，2C4T 默认 1，钳制 [1, 2]
        std::string screenshotDir = "captures"; // PS2X_SCREENSHOT_DIR，默认 "captures"
    };

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();
    void reloadFfmpegRuntimeConfig();
    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult);
}