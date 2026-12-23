#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <vector>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/version_major.h>
#include <libavformat/version_major.h>
#include <libavutil/version.h>
#include <libswresample/version_major.h>
#include <libswscale/version_major.h>
}
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ps2x
{
    namespace
    {
        std::mutex g_cfgMutex;
        FfmpegRuntimeConfig g_cfg{};
        bool g_cfgLoaded = false;
        std::optional<FfmpegDllProbeResult> g_probeOverride;

        std::string readEnvString(const char *name)
        {
            std::string out;
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr) { out.assign(buf); std::free(buf); }
#else
            if (const char *v = std::getenv(name); v != nullptr) out.assign(v);
#endif
            return out;
        }

        bool parseEnvBool(const char *name, bool defaultVal = false)
        {
            const std::string v = readEnvString(name);
            if (v.empty()) return defaultVal;
            return v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON";
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultVal, int64_t minVal, int64_t maxVal)
        {
            const std::string v = readEnvString(name);
            if (v.empty()) return defaultVal;
            char *end = nullptr;
            const long long parsed = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str()) return defaultVal;
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        bool isForceMissingDll(const std::string &forceMissingCsv, const char *libName)
        {
            if (forceMissingCsv.empty()) return false;
            if (forceMissingCsv == "all" || forceMissingCsv == "1") return true;
            return forceMissingCsv.find(libName) != std::string::npos;
        }

#ifdef _WIN32
        // 线程级禁弹窗守卫：探测缺库时不弹 Windows 加载失败模态框
        struct ScopedThreadErrorMode
        {
            DWORD prevMode = 0;
            bool active = false;
            ScopedThreadErrorMode() { active = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &prevMode) != 0; }
            ~ScopedThreadErrorMode() { if (active) SetThreadErrorMode(prevMode, nullptr); }
        };
#endif

        bool probeSingleDll(const char *baseName, int majorVersion,
                            const std::string &forceMissingCsv, const std::string &ffmpegDir)
        {
            if (isForceMissingDll(forceMissingCsv, baseName))
                return false;
#if !PS2X_HAS_FFMPEG
            (void)majorVersion; (void)ffmpegDir;
            return false;
#elif defined(_WIN32)
            ScopedThreadErrorMode noDialogGuard;
            const std::string candidates[2] = {
                std::string(baseName) + "-" + std::to_string(majorVersion) + ".dll",
                std::string(baseName) + ".dll"};

            // 指定 PS2X_FFMPEG_DIR 时严格仅在该目录探测，不查 GetModuleHandleA / 系统 PATH
            if (!ffmpegDir.empty())
            {
                std::error_code ec;
                const std::filesystem::path dirPath(ffmpegDir);
                for (const std::string &name : candidates)
                {
                    const std::filesystem::path fullPath = dirPath / name;
                    if (!std::filesystem::exists(fullPath, ec) || ec) continue;
                    HMODULE h = LoadLibraryExA(fullPath.string().c_str(), nullptr,
                                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                    if (h != nullptr) { FreeLibrary(h); return true; }
                }
                return false;
            }

            for (const std::string &name : candidates)
            {
                if (GetModuleHandleA(name.c_str()) != nullptr) return true;
                HMODULE h = LoadLibraryExA(name.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (h != nullptr) { FreeLibrary(h); return true; }
            }
            return false;
#else
            (void)majorVersion;
            if (!ffmpegDir.empty())
            {
                std::error_code ec;
                const std::filesystem::path dirPath(ffmpegDir);
                return std::filesystem::exists(dirPath / (std::string("lib") + baseName + ".so." + std::to_string(majorVersion)), ec) ||
                       std::filesystem::exists(dirPath / (std::string("lib") + baseName + ".so"), ec);
            }
            return true;
#endif
        }

        FfmpegDllProbeResult runDllProbeLocked(bool ffmpegDisabled, const std::string &ffmpegDir)
        {
            if (g_probeOverride.has_value()) return *g_probeOverride;
            FfmpegDllProbeResult r{};
            r.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
            if (!r.compiledWithFfmpeg || ffmpegDisabled) return r;
            const std::string forceMissing = readEnvString("PS2X_FFMPEG_FORCE_MISSING_DLL");
#if PS2X_HAS_FFMPEG
            r.avcodec = probeSingleDll("avcodec", LIBAVCODEC_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.avformat = probeSingleDll("avformat", LIBAVFORMAT_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.avutil = probeSingleDll("avutil", LIBAVUTIL_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.swscale = probeSingleDll("swscale", LIBSWSCALE_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.swresample = probeSingleDll("swresample", LIBSWRESAMPLE_VERSION_MAJOR, forceMissing, ffmpegDir);
#else
            (void)forceMissing; (void)ffmpegDir;
#endif
            return r;
        }

        std::string joinCsv(const std::vector<const char *> &items)
        {
            std::string out;
            for (size_t i = 0; i < items.size(); ++i) { if (i > 0u) out += ","; out += items[i]; }
            return out;
        }

        FfmpegRuntimeConfig buildConfigLocked()
        {
            FfmpegRuntimeConfig cfg{};
            cfg.ffmpegDisabled = parseEnvBool("PS2X_FFMPEG_DISABLE", false);
            cfg.ffmpegDir = readEnvString("PS2X_FFMPEG_DIR");
            cfg.dllProbe = runDllProbeLocked(cfg.ffmpegDisabled, cfg.ffmpegDir);

            const bool reqIpu = parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            const bool reqIpuAb = parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);
            const bool reqMpegZc = parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            const bool reqSwr = parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            const bool reqSwrAb = parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);
            const std::string recEnv = readEnvString("PS2X_RECORD_MP4");
            const bool reqRec = !recEnv.empty() && recEnv != "0" && recEnv != "false";

            cfg.ipuFfmpegDecode = cfg.dllProbe.hasCoreIpu() && reqIpu;
            cfg.ipuFfmpegAbVerify = cfg.ipuFfmpegDecode && reqIpuAb;
            cfg.mpegZeroCopy = cfg.dllProbe.hasCoreVideo() && reqMpegZc;
            cfg.mpegPerfLog = parseEnvBool("PS2X_MPEG_PERF_LOG", false);
            cfg.audioSwrResample = cfg.dllProbe.hasCoreAudio() && reqSwr;
            cfg.audioSwrAbVerify = cfg.audioSwrResample && reqSwrAb;
            cfg.audioHostSampleRate = static_cast<uint32_t>(parseEnvInt64("PS2X_AUDIO_HOST_RATE", 0, 0, 192000));

            if (cfg.dllProbe.hasCoreRecord() && reqRec)
            {
                cfg.recordEnabled = true;
                cfg.recordPath = (recEnv == "1" || recEnv == "true" || recEnv == "on") ? std::string{} : recEnv;
            }
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const std::string shotDir = readEnvString("PS2X_SCREENSHOT_DIR");
            cfg.screenshotDir = (!shotDir.empty() && shotDir != "0") ? shotDir : "captures";

            std::vector<const char *> missingLibs;
            if (!cfg.dllProbe.avcodec) missingLibs.push_back("avcodec");
            if (!cfg.dllProbe.avformat) missingLibs.push_back("avformat");
            if (!cfg.dllProbe.avutil) missingLibs.push_back("avutil");
            if (!cfg.dllProbe.swscale) missingLibs.push_back("swscale");
            if (!cfg.dllProbe.swresample) missingLibs.push_back("swresample");

            std::vector<const char *> downgraded;
            if (reqIpu && !cfg.ipuFfmpegDecode) downgraded.push_back("PS2X_IPU_FFMPEG_DECODE");
            if (reqMpegZc && !cfg.mpegZeroCopy) downgraded.push_back("PS2X_MPEG_ZERO_COPY");
            if (reqSwr && !cfg.audioSwrResample) downgraded.push_back("PS2X_AUDIO_SWR_RESAMPLE");
            if (reqRec && !cfg.recordEnabled) downgraded.push_back("PS2X_RECORD_MP4");

            if (!missingLibs.empty() && (!downgraded.empty() || cfg.ffmpegDisabled || !cfg.ffmpegDir.empty()))
            {
                std::cerr << "[FFmpeg:Degrade] missing=[" << joinCsv(missingLibs) << "]"
                          << " disabled=" << (cfg.ffmpegDisabled ? 1 : 0)
                          << " dir=\"" << cfg.ffmpegDir << "\""
                          << " autoDisabled=[" << joinCsv(downgraded) << "]"
                          << " fallback=CPU/non-FFmpeg" << std::endl;
            }
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfgLoaded) { g_cfg = buildConfigLocked(); g_cfgLoaded = true; }
        return g_cfg;
    }

    void reloadFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }

    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult)
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_probeOverride = overrideResult;
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }
}