#pragma once

#include <cstdint>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    struct FfmpegRuntimeConfig
    {
        // ① IPU FFmpeg 快路径开关（PS2X_IPU_FFMPEG_DECODE，默认 0）
        bool ipuFfmpegDecode = false;
        // ① IPU 手写 vs FFmpeg 逐像素 A/B 对照开关（PS2X_IPU_FFMPEG_AB_VERIFY，默认 0）
        bool ipuFfmpegAbVerify = false;

        // ② MPEG.cpp 帧池与 SwsContext 缓存零拷贝路径开关（PS2X_MPEG_ZERO_COPY，默认 0）
        bool mpegZeroCopy = false;

        // ③ 音频 libswresample 重采样开关（PS2X_AUDIO_SWR_RESAMPLE，默认 0）
        bool audioSwrResample = false;
        // ③ 音频重采样 A/B 误差对照开关（PS2X_AUDIO_SWR_AB_VERIFY，默认 0）
        bool audioSwrAbVerify = false;

        // ④ 录像导出开关与路径（PS2X_RECORD_MP4，默认关闭；为 "1" 时自动生成文件名，否则作为目标路径）
        bool recordEnabled = false;
        std::string recordPath;
        // ④ 录像码率（PS2X_RECORD_BITRATE，单位 bps，默认 4 Mbps）
        int64_t recordBitrate = 4000000;
        // ④ 录像编码线程数（PS2X_RECORD_THREADS，2C4T 默认 1，上限钳制 2）
        int recordThreads = 1;
        // ④ 截图与自动录像落盘目录（PS2X_SCREENSHOT_DIR，默认 "captures"）
        std::string screenshotDir = "captures";
    };

    // 线程安全单次解析环境变量；无 FFmpeg 编译时自动将依赖 FFmpeg 的开关安全降级为 false。
    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();

    // 供单元测试或运行期重新读取环境变量使用。
    void reloadFfmpegRuntimeConfig();
}