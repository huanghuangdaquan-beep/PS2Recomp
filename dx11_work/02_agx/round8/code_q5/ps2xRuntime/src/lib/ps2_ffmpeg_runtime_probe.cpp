#include "runtime/ps2_ffmpeg_runtime_probe.h"

#include <array>
#include <iostream>
#include <mutex>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// CMake 在配置期扫描预编译包自动注入确切版本化 DLL 名；若未定义则使用 FFmpeg 7.1 默认 SONAME 兜底。
#ifndef PS2X_FFMPEG_DLL_AVCODEC
#define PS2X_FFMPEG_DLL_AVCODEC "avcodec-61.dll"
#endif
#ifndef PS2X_FFMPEG_DLL_AVFORMAT
#define PS2X_FFMPEG_DLL_AVFORMAT "avformat-61.dll"
#endif
#ifndef PS2X_FFMPEG_DLL_AVUTIL
#define PS2X_FFMPEG_DLL_AVUTIL "avutil-59.dll"
#endif
#ifndef PS2X_FFMPEG_DLL_SWRESAMPLE
#define PS2X_FFMPEG_DLL_SWRESAMPLE "swresample-5.dll"
#endif
#ifndef PS2X_FFMPEG_DLL_SWSCALE
#define PS2X_FFMPEG_DLL_SWSCALE "swscale-8.dll"
#endif

namespace ps2x
{
    namespace
    {
        std::mutex g_probeMutex;
        bool g_probeDone = false;
        FfmpegProbeResult g_probeResult;

#if defined(_WIN32) && PS2X_HAS_FFMPEG
        std::wstring utf8ToWide(const std::string &s)
        {
            if (s.empty())
                return {};
            const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
            if (len <= 0)
                return {};
            std::wstring out(static_cast<size_t>(len), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
            return out;
        }
#endif

        FfmpegProbeResult runProbeLocked()
        {
            FfmpegProbeResult res;
            res.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);

#if !PS2X_HAS_FFMPEG
            res.dllsAvailable = false;
            res.diagnosticMessage = "PS2X_HAS_FFMPEG=0（构建未启用 FFmpeg）";
            return res;
#elif defined(_WIN32)
            // 按依赖底层到上层顺序加载：avutil -> swresample/swscale -> avcodec -> avformat，
            // 确保报错能精准定位最底层缺失库而不是被上层牵连掩盖。
            const std::array<const char *, 5> requiredDlls = {
                PS2X_FFMPEG_DLL_AVUTIL,
                PS2X_FFMPEG_DLL_SWRESAMPLE,
                PS2X_FFMPEG_DLL_SWSCALE,
                PS2X_FFMPEG_DLL_AVCODEC,
                PS2X_FFMPEG_DLL_AVFORMAT,
            };

            std::vector<HMODULE> loadedHandles;
            loadedHandles.reserve(requiredDlls.size());

            for (const char *dllName : requiredDlls)
            {
                if (dllName == nullptr || dllName[0] == '\0')
                {
                    res.missingDlls.emplace_back("<empty-dll-name>");
                    continue;
                }

                const std::wstring wName = utf8ToWide(dllName);
                // 优先搜索可执行文件同目录与默认安全搜索路径，防止加载到系统里不兼容的旧版本 DLL。
                HMODULE mod = LoadLibraryExW(
                    wName.c_str(),
                    nullptr,
                    LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (mod == nullptr)
                {
                    // 回退常规搜索路径（兼容用户将 FFmpeg bin 放入 PATH 的场景）
                    mod = LoadLibraryW(wName.c_str());
                }

                if (mod != nullptr)
                {
                    res.loadedDlls.emplace_back(dllName);
                    loadedHandles.push_back(mod);
                }
                else
                {
                    const DWORD err = GetLastError();
                    std::ostringstream oss;
                    oss << dllName << " (Win32 err=" << err << ")";
                    res.missingDlls.push_back(oss.str());
                }
            }

            if (res.missingDlls.empty())
            {
                res.dllsAvailable = true;
                res.diagnosticMessage = "FFmpeg 核心运行时 DLL 校验通过";
                // 保持句柄常驻，确保后续 /DELAYLOAD 符号解析命中已验证的同一份 DLL。
            }
            else
            {
                res.dllsAvailable = false;
                for (HMODULE mod : loadedHandles)
                {
                    FreeLibrary(mod);
                }
                std::ostringstream oss;
                oss << "[FFmpeg] 运行期缺失或无法加载核心 DLL：";
                for (size_t i = 0; i < res.missingDlls.size(); ++i)
                {
                    if (i > 0)
                        oss << ", ";
                    oss << res.missingDlls[i];
                }
                oss << "。已自动降级回退手写/非录像路径（进程不会崩溃）。";
                res.diagnosticMessage = oss.str();
                std::cerr << res.diagnosticMessage << std::endl;
            }
            return res;
#else
            // 非 Windows 平台由动态链接器在加载期校验 .so/.dylib
            res.dllsAvailable = true;
            res.diagnosticMessage = "非 Windows 平台 FFmpeg 动态库就绪";
            return res;
#endif
        }
    }

    const FfmpegProbeResult &probeFfmpegRuntimeDlls()
    {
        std::lock_guard<std::mutex> lock(g_probeMutex);
        if (!g_probeDone)
        {
            g_probeResult = runProbeLocked();
            g_probeDone = true;
        }
        return g_probeResult;
    }

    bool isFfmpegRuntimeAvailable() noexcept
    {
        return probeFfmpegRuntimeDlls().dllsAvailable;
    }

    void resetFfmpegRuntimeProbeForTests()
    {
        std::lock_guard<std::mutex> lock(g_probeMutex);
        g_probeDone = false;
        g_probeResult = FfmpegProbeResult{};
    }
}