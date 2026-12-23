#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>

namespace ps2x
{
    namespace
    {
        std::mutex g_configMutex;
        FfmpegRuntimeConfig g_config;
        bool g_initialized = false;

        bool parseEnvBool(const char *name, bool defaultValue)
        {
            const char *val = std::getenv(name);
            if (val == nullptr || val[0] == '\0')
                return defaultValue;
            if (std::strcmp(val, "1") == 0 || std::strcmp(val, "true") == 0 ||
                std::strcmp(val, "TRUE") == 0 || std::strcmp(val, "on") == 0 ||
                std::strcmp(val, "ON") == 0)
                return true;
            if (std::strcmp(val, "0") == 0 || std::strcmp(val, "false") == 0 ||
                std::strcmp(val, "FALSE") == 0 || std::strcmp(val, "off") == 0 ||
                std::strcmp(val, "OFF") == 0)
                return false;
            return defaultValue;
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultValue, int64_t minVal, int64_t maxVal)
        {
            const char *val = std::getenv(name);
            if (val == nullptr || val[0] == '\0')
                return defaultValue;
            char *endPtr = nullptr;
            const long long parsed = std::strtoll(val, &endPtr, 10);
            if (endPtr == val)
                return defaultValue;
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        FfmpegRuntimeConfig loadFromEnv()
        {
            FfmpegRuntimeConfig cfg;
            cfg.ipuFfmpegDecode = parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            cfg.ipuFfmpegAbVerify = parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);
            cfg.mpegZeroCopy = parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            cfg.audioSwrResample = parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            cfg.audioSwrAbVerify = parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);

            // 截图/自动录像输出目录，无 FFmpeg 时仍可供 24-bit BMP 截图回退路径使用
            if (const char *dir = std::getenv("PS2X_SCREENSHOT_DIR"); dir != nullptr && dir[0] != '\0')
                cfg.screenshotDir = dir;

            // PS2X_RECORD_MP4 支持 "1"（自动命名）或直接传入目标文件路径
            if (const char *rec = std::getenv("PS2X_RECORD_MP4"); rec != nullptr && rec[0] != '\0')
            {
                if (std::strcmp(rec, "0") != 0 && std::strcmp(rec, "false") != 0 && std::strcmp(rec, "FALSE") != 0)
                {
                    cfg.recordEnabled = true;
                    if (std::strcmp(rec, "1") != 0 && std::strcmp(rec, "true") != 0 && std::strcmp(rec, "TRUE") != 0)
                        cfg.recordPath = rec;
                }
            }

            // 码率限制在 250Kbps ~ 50Mbps，避免异常值导致编码器初始化失败
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            // 目标硬件为 2C4T (i3-4170)，默认 1 线程，上限钳制 2 线程以免抢占 EE/GS 主线程
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const bool anyRequested = cfg.ipuFfmpegDecode || cfg.mpegZeroCopy ||
                                      cfg.audioSwrResample || cfg.recordEnabled;

#if !PS2X_HAS_FFMPEG
            // 无 FFmpeg 编译时，安全降级所有依赖 FFmpeg 的快路径开关，绝不崩溃
            if (anyRequested)
            {
                std::cerr << "[FFmpeg] 当前构建未启用 PS2X_ENABLE_FFMPEG，已自动降级回退手写/非录像路径。" << std::endl;
            }
            cfg.ipuFfmpegDecode = false;
            cfg.ipuFfmpegAbVerify = false;
            cfg.mpegZeroCopy = false;
            cfg.audioSwrResample = false;
            cfg.audioSwrAbVerify = false;
            cfg.recordEnabled = false;
            cfg.recordPath.clear();
#else
            // 仅在用户显式请求任一 FFmpeg 快路径时才触发运行期 DLL 探针，保证全默认关闭时零 LoadLibrary 开销
            if (anyRequested && !isFfmpegRuntimeAvailable())
            {
                cfg.ipuFfmpegDecode = false;
                cfg.ipuFfmpegAbVerify = false;
                cfg.mpegZeroCopy = false;
                cfg.audioSwrResample = false;
                cfg.audioSwrAbVerify = false;
                cfg.recordEnabled = false;
                cfg.recordPath.clear();
            }
#endif
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_configMutex);
        if (!g_initialized)
        {
            g_config = loadFromEnv();
            g_initialized = true;
        }
        return g_config;
    }

    void reloadFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_configMutex);
        g_config = loadFromEnv();
        g_initialized = true;
    }
}