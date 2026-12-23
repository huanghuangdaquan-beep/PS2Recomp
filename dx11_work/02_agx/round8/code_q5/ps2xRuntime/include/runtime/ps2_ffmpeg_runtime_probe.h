#pragma once

#include <string>
#include <vector>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    struct FfmpegProbeResult
    {
        bool compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
        bool dllsAvailable = false;
        std::vector<std::string> loadedDlls;
        std::vector<std::string> missingDlls;
        std::string diagnosticMessage;
    };

    // 线程安全单次探测 5 个核心 FFmpeg 运行时 DLL（配合 MSVC /DELAYLOAD 避免进程启动阶段 0xc0000135 崩溃）。
    // 任意核心 DLL 缺失或加载失败时返回 dllsAvailable=false，由配置层将所有 FFmpeg 快路径开关安全降级为 false。
    const FfmpegProbeResult &probeFfmpegRuntimeDlls();

    // 便捷判断：仅当编译期启用 FFmpeg 且运行期全部 5 个核心 DLL 均可加载时返回 true。
    bool isFfmpegRuntimeAvailable() noexcept;

    // 供单元测试或重新加载配置时重置探针缓存。
    void resetFfmpegRuntimeProbeForTests();
}