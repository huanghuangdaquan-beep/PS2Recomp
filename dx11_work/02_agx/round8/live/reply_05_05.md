生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Connecting FFmpeg hardware acceleration and recorder into project backends
[Agent 状态] Integrating MPEG zero-copy frame pool pipeline
[思考] 编写适用于C++与CMake架构的补丁方案
模型输出:
### 结论与失败点定位

1. **MPEG.cpp 零拷贝接点（`PS2X_MPEG_ZERO_COPY`，默认 0）**：旧路径在 `avcodec_receive_frame` 产出 `AVFrame` 后立刻分配整帧缓冲区并执行 `sws_scale` 转 RGBA32，导致 `RAW8`/`RAW8xy` 请求白做一次色彩转换并在 12GB DDR3-1333 UMA 上放大内存带宽占用。补丁在解码上下文挂接 `MpegZeroCopyPipeline` 与复用 `zeroCopyScratch`，按「入池背压优先、RAW8 直通、RGBA32 按需转、异常/格式不支持回退旧路径、Flush/ClearRefBuff 调 `resetQueue()`」接线，并接入 `MpegPerfSample` 诊断计数。
2. **Audio.cpp / SPU2 重采样接点（`PS2X_AUDIO_SWR_RESAMPLE`，默认 0）**：PS-ADPCM/VAG 解码、循环采样点、ADSR 包络、4 点高斯变调插值、48 声道混音与硬件混响必须 100% 保留手写；`Ps2AudioResampler` 仅挂接在「已混音 S16 PCM 送往宿主音频流前的采样率/声道重映射」单一汇合点。开关关闭、缺 DLL 或 `resampleS16` 失败立即回退 `resampleS16LinearReference`；开启 `PS2X_AUDIO_SWR_AB_VERIFY=1` 时调用 `verifyAb` 对照，超差直接采用手写结果。
3. **三后端 Present 录像与截图接点（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR`，默认 0）**：抽出共享组件 `GsCaptureHook` 封装 `Ps2Recorder` 生命周期与截图触发，直接复用 DX11/GLHW/CPU `Present` 已经组装好的 `PresentationFrame` RGBA 缓冲，不增加整帧预拷贝；`submitVideoFrameRgba` 在锁外调用，满 3 槽队列丢帧绝不阻塞 Present；`OnDeviceLostLocked` 中严禁持锁 `join()` 录像线程，改为置位后在解锁路径或析构安全冲刷 `moov` 落盘。
4. **DLL 缺失降级与 LGPL 核对**：Windows MSVC 常规导入库链接在缺 DLL 时会于 `main()` 前触发 `0xc0000135` 直接崩溃，无法进入 C++ 回退逻辑。补丁引入 `/DELAYLOAD` + `delayimp.lib` 与 `ps2_ffmpeg_runtime_probe.{h,cpp}` 运行期 `LoadLibraryExW` 探针，缺任一核心 DLL 即清晰报错并将全部 FFmpeg 开关强制降级为 `false`；同时在 `CopyFfmpegDlls.cmake` 增加 GPL 组件黑名单拦截（`x264/x265/fdk-aac/postproc`）与 `ffmpeg_dll_manifest.txt` 清单校验。

---

### 一、运行期 DLL 探针与配置降级（解决 `0xc0000135` 与缺失降级）

=== FILE: include/runtime/ps2_ffmpeg_runtime_probe.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_ffmpeg_runtime_probe.cpp ===
```cpp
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
```
=== END FILE ===

=== FILE: src/lib/ps2_ffmpeg_config.cpp ===
```cpp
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
```
=== END FILE ===

---

### 二、① `MPEG.cpp` 帧输出/上传点接零拷贝帧池（`PS2X_MPEG_ZERO_COPY` 默认 0）

- **落点文件**：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`
- **插入位置与成员声明**：
  1. 文件顶部 `#include` 区增加 `#include "runtime/ps2_mpeg_frame_pool.h"`、`#include "runtime/ps2_ffmpeg_config.h"`、`#include "runtime/ps2_ffmpeg_runtime_probe.h"`。
  2. 在 MPEG 解码会话结构体（`MpegDecoderState` / `MpegInstance`）末尾新增 3 个成员（零拷贝池 + 复用 scratch + 诊断日志开关）。
  3. 替换/插入 4 处核心函数：解码入队点 `enqueueDecodedAvFrame`、`sceMpegGetPictureRAW8` / `sceMpegGetPictureRAW8xy`、`sceMpegGetPicture`、`sceMpegFlush` / `sceMpegClearRefBuff`。
- **帧序与背压保证**：
  - 队列满时（`zeroCopyPool.isFull()`）直接返回背压信号让调用方等待消费，**不旁路落入旧 RGBA 队列**，防止两套队列交错导致 PTS 乱序。
  - 仅在零拷贝未启用、或零拷贝队列为空且当前帧像素格式不受支持时，才平滑回退旧分配路径。

```cpp
// === 补丁落点：ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp ===
// [落点 1：文件顶部 include 区追加]
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"
#include "runtime/ps2_mpeg_frame_pool.h"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

// [落点 2：MPEG 解码会话结构体（如 MpegInstance / MpegDecoderState）成员声明末尾追加]
struct MpegZeroCopyHostExt
{
    // 4 槽预分配 AVFrame 环形池 + SwsContext 缓存（受 PS2X_MPEG_ZERO_COPY 控制，默认关闭）
    ps2x::MpegZeroCopyPipeline pool;
    // 复用 scratch 缓冲区，避免热路径反复 heap 分配（仅在容量不足时扩容）
    std::vector<uint8_t> scratch;
    // 本会话是否允许尝试零拷贝（在 sceMpegCreate 时根据配置与 DLL 探针快照）
    bool enabledForSession = false;
    // 运行期是否打印 MpegPerfSample（PS2X_MPEG_PERF_LOG=1，默认 0）
    bool perfLogEnabled = false;
    // 回退到旧路径的本地统计（与 pool.perfSample().fallbackCount 互补）
    uint64_t hostFallbackCount = 0;

    void initForSession()
    {
        const auto &cfg = ps2x::getFfmpegRuntimeConfig();
        enabledForSession = cfg.mpegZeroCopy && ps2x::isFfmpegRuntimeAvailable() && pool.enabled();
        const char *logEnv = std::getenv("PS2X_MPEG_PERF_LOG");
        perfLogEnabled = (logEnv != nullptr && std::strcmp(logEnv, "1") == 0);
        pool.resetQueue();
        hostFallbackCount = 0;
    }

    void logPerfSummary(const char *tag) const
    {
        if (!perfLogEnabled)
            return;
        const ps2x::MpegPerfSample s = pool.perfSample();
        std::cerr << "[MPEG-ZeroCopy][" << (tag ? tag : "summary") << "] "
                  << "pushed=" << s.framesPushed
                  << " popped=" << s.framesPopped
                  << " directRaw8=" << s.framesDirectRaw8
                  << " convRgba=" << s.framesConvertedRgba
                  << " swsRebuilds=" << s.swsRebuilds
                  << " poolFallback=" << s.fallbackCount
                  << " hostFallback=" << hostFallbackCount
                  << " totalConvUs=" << s.totalConvertUs
                  << std::endl;
    }
};
// 在既有 MpegInstance 结构体中增加成员：
//     MpegZeroCopyHostExt zeroCopyExt;
// 并在 sceMpegCreate 成功初始化后调用：
//     inst->zeroCopyExt.initForSession();
// 在 sceMpegDelete 销毁前调用：
//     inst->zeroCopyExt.logPerfSummary("delete");
//     inst->zeroCopyExt.pool.resetQueue();

// [落点 3：解码后 AVFrame 入队辅助函数（插入在 avcodec_receive_frame 成功拿到 decodedFrame 之后）]
// 返回值语义：
//   1  = 已成功零拷贝入池，调用方不得再走旧 RGBA 分配路径
//   0  = 零拷贝队列满（触发背压），调用方应保留未消费帧语义，停止本次继续拉帧
//  -1  = 零拷贝未启用或当前帧格式不支持，调用方无缝回退旧分配路径
enum class MpegZeroCopyEnqueueStatus : int
{
    FallbackLegacy = -1,
    BackpressureFull = 0,
    Enqueued = 1,
};

static MpegZeroCopyEnqueueStatus tryEnqueueDecodedFrameZeroCopy(
    MpegZeroCopyHostExt &ext,
    AVFrame *decodedFrame,
    int64_t pts,
    int64_t dts,
    bool legacyQueueHasPendingFrames)
{
    if (!ext.enabledForSession || decodedFrame == nullptr)
        return MpegZeroCopyEnqueueStatus::FallbackLegacy;

    // 若旧队列里仍有未消费帧，先不混入零拷贝池，确保 PTS 严格递增不乱序
    if (legacyQueueHasPendingFrames)
        return MpegZeroCopyEnqueueStatus::FallbackLegacy;

    // 环形池满时必须维持 PS2 ref buffer 背压语义，不得覆盖未消费帧或旁路写旧队列
    if (ext.pool.isFull())
        return MpegZeroCopyEnqueueStatus::BackpressureFull;

    // 内部通过 av_frame_move_ref 零拷贝接管 decodedFrame，并保留原始 PTS/DTS
    if (ext.pool.pushDecodedFrame(decodedFrame, pts, dts))
        return MpegZeroCopyEnqueueStatus::Enqueued;

    // 像素格式不支持或内部异常：若池为空可安全回退旧分配路径
    ++ext.hostFallbackCount;
    return MpegZeroCopyEnqueueStatus::FallbackLegacy;
}

// [落点 4：RAW8 / RAW8xy 出队直通辅助函数（在 sceMpegGetPictureRAW8 / sceMpegGetPictureRAW8xy 入口处优先调用）]
// 返回 true 表示已直接从 YUV420P 打包写入 EE RAM 并弹帧；返回 false 时由原函数无缝走旧路径。
static bool tryConsumePictureRaw8ZeroCopy(
    MpegZeroCopyHostExt &ext,
    uint8_t *eeRam,
    uint32_t eeRamSize,
    uint32_t dstGuestAddr,
    uint32_t startMbX,
    uint32_t startMbY,
    uint32_t mbWidth,
    uint32_t mbHeight,
    int64_t *outPts,
    int64_t *outDts)
{
    if (!ext.enabledForSession || ext.pool.isEmpty())
        return false;

    if (eeRam == nullptr || mbWidth == 0 || mbHeight == 0)
        return false;

    // PS2 RAW8 每个宏块固定 384 字节（16x16 Y = 256B + 8x8 Cb = 64B + 8x8 Cr = 64B）
    const uint64_t requiredBytes64 =
        static_cast<uint64_t>(mbWidth) * static_cast<uint64_t>(mbHeight) * 384ull;
    if (requiredBytes64 == 0 || requiredBytes64 > eeRamSize)
    {
        ++ext.hostFallbackCount;
        return false;
    }

    const uint32_t maskedAddr = dstGuestAddr & 0x01FFFFFFu;
    if (maskedAddr > eeRamSize || requiredBytes64 > static_cast<uint64_t>(eeRamSize - maskedAddr))
    {
        ++ext.hostFallbackCount;
        return false;
    }

    int64_t pts = 0;
    int64_t dts = 0;
    if (ext.pool.peekFront(&pts, &dts) == nullptr)
        return false;

    // 直接打包到目标 EE RAM，完全跳过 swscale 与 RGBA32 整帧转换
    uint8_t *dstPtr = eeRam + maskedAddr;
    if (!ext.pool.extractFrontRaw8(dstPtr, static_cast<size_t>(requiredBytes64),
                                   startMbX, startMbY, mbWidth, mbHeight))
    {
        // 格式非 YUV420P 或宏块区域越界，回退旧路径（不提前 popFront）
        ++ext.hostFallbackCount;
        return false;
    }

    if (outPts != nullptr)
        *outPts = pts;
    if (outDts != nullptr)
        *outDts = dts;

    ext.pool.popFront();
    return true;
}

// [落点 5：RGBA32 出队转换辅助函数（在 sceMpegGetPicture 需要 RGB32 输出处优先调用）]
// 支持直写连续 EE RAM；若调用方需要二次重排/瓦片上传，可传入 dstGuestAddr=0 改为写入 ext.scratch 复用缓冲。
static bool tryConsumePictureRgba32ZeroCopy(
    MpegZeroCopyHostExt &ext,
    uint8_t *eeRam,
    uint32_t eeRamSize,
    uint32_t dstGuestAddr,
    int dstWidth,
    int dstHeight,
    uint8_t fixedAlpha,
    bool writeIntoScratchOnly,
    int64_t *outPts,
    int64_t *outDts)
{
    if (!ext.enabledForSession || ext.pool.isEmpty())
        return false;

    if (dstWidth <= 0 || dstHeight <= 0)
        return false;

    const uint64_t strideBytes64 = static_cast<uint64_t>(dstWidth) * 4ull;
    const uint64_t requiredBytes64 = strideBytes64 * static_cast<uint64_t>(dstHeight);
    if (requiredBytes64 == 0 || strideBytes64 > static_cast<uint64_t>(INT32_MAX))
        return false;

    int64_t pts = 0;
    int64_t dts = 0;
    if (ext.pool.peekFront(&pts, &dts) == nullptr)
        return false;

    uint8_t *dstPtr = nullptr;
    if (writeIntoScratchOnly)
    {
        // 复用会话级 scratch，避免每帧堆分配
        if (ext.scratch.size() < static_cast<size_t>(requiredBytes64))
            ext.scratch.resize(static_cast<size_t>(requiredBytes64));
        dstPtr = ext.scratch.data();
    }
    else
    {
        if (eeRam == nullptr)
            return false;
        const uint32_t maskedAddr = dstGuestAddr & 0x01FFFFFFu;
        if (maskedAddr > eeRamSize || requiredBytes64 > static_cast<uint64_t>(eeRamSize - maskedAddr))
        {
            ++ext.hostFallbackCount;
            return false;
        }
        dstPtr = eeRam + maskedAddr;
    }

    // 复用内部缓存的 SwsContext 一次性完成 YUV -> RGBA32 转换
    if (!ext.pool.convertFrontToRgba32(dstPtr,
                                       static_cast<int>(strideBytes64),
                                       dstWidth,
                                       dstHeight,
                                       fixedAlpha))
    {
        ++ext.hostFallbackCount;
        return false;
    }

    if (outPts != nullptr)
        *outPts = pts;
    if (outDts != nullptr)
        *outDts = dts;

    ext.pool.popFront();
    return true;
}

// [落点 6：sceMpegFlush / sceMpegClearRefBuff / sceMpegReset 清空钩子]
// 在对应函数清空旧队列与 avcodec_flush_buffers 之前调用：
static void flushZeroCopyQueueOnReset(MpegZeroCopyHostExt &ext, const char *reasonTag)
{
    ext.logPerfSummary(reasonTag);
    // 仅 unref 并清空环形槽位，保留预分配 AVFrame 与 SwsContext 缓存，不产生额外分配
    ext.pool.resetQueue();
}
```

---

### 三、② `Audio.cpp` / SPU2 混音输出点接 `libswresample`（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）

#### 必须严格保留手写的音频环节（严禁交由 FFmpeg）
1. **PS-ADPCM / VAG 块解码**：16 字节块 → 28 样本的 5 组定点预测滤波器系数与 `s_1/s_2` 历史状态。
2. **循环采样点与标志位**：块头 `LOOP_END (0x01)`、`LOOP_REPEAT (0x02)`、`LOOP_START (0x04)` 驱动的硬件地址跳转与 `ENDX` 状态。
3. **声道交织与 48 声道混音（Core0/Core1）**：左右声道独立音量/反相、Dry/Wet 分流与 S16 饱和钳位。
4. **逐样本插值与实时变调（Pitch）**：4 点高斯插值与 12-bit 步进变调（引擎声/多普勒等逐样本频移）。
5. **ADSR 包络与硬件混响（Reverb）**：基于 SPU2 RAM 环形缓冲区的 Comb/Allpass 混响滤波器链。

#### 完整函数级补丁（仅接在已解码/已混音 S16 PCM 输出重映射点）
- **落点文件**：`ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp`（或 SPU2 混音后送入 raylib `UpdateAudioStream` 的汇合函数）
- **插入位置**：在 SPU2/VAG 手写混音完成、拿到交织 `S16 PCM` 缓冲后、提交给宿主音频流之前。

```cpp
// === 补丁落点：ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp ===
// [落点 1：文件顶部 include 区追加]
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"
#include "runtime/gs/gs_capture_hook.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

// [落点 2：Audio 输出重采样复用状态与统计（文件内匿名命名空间）]
namespace
{
    struct AudioSwrBridgeState
    {
        // 复用缓冲区，避免音频回调热路径每块堆分配
        std::vector<int16_t> swrScratch;
        std::vector<int16_t> refScratch;
        std::atomic<uint64_t> swrCalls{0};
        std::atomic<uint64_t> fallbackCalls{0};
        std::atomic<uint64_t> abChecks{0};
        std::atomic<uint64_t> abMismatchFallbacks{0};
    };

    AudioSwrBridgeState &getAudioSwrBridgeState()
    {
        static AudioSwrBridgeState s_state;
        return s_state;
    }

    // 在已解码、已混音的交织 S16 PCM 上执行可选 libswresample 重采样。
    // 严格约束：
    //   1. 绝不触碰 VAG/ADPCM 解码、循环点、ADSR、4 点高斯变调插值、混响；
    //   2. 默认 PS2X_AUDIO_SWR_RESAMPLE=0 时完全走手写线性重采样，行为零变更；
    //   3. 开启 PS2X_AUDIO_SWR_AB_VERIFY=1 时对比手写参考，超差立即回退手写结果；
    //   4. 若全局录像处于激活状态，顺带将最终输出 PCM 喂给录像音频轨（非阻塞）。
    void remapMixedS16PcmForHostOutput(
        const std::vector<int16_t> &mixedSrcPcm,
        uint32_t srcRate,
        uint32_t srcChannels,
        uint32_t dstRate,
        uint32_t dstChannels,
        std::vector<int16_t> &outHostPcm)
    {
        if (mixedSrcPcm.empty() || srcRate == 0 || dstRate == 0 || srcChannels == 0 || dstChannels == 0)
        {
            outHostPcm.clear();
            return;
        }

        // 采样率与声道数完全一致时直接透传，零额外开销
        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            outHostPcm = mixedSrcPcm;
            if (dstChannels > 0)
            {
                ps2x::GsCaptureHook::globalInstance().onAudioMixedS16(
                    outHostPcm.data(), outHostPcm.size() / dstChannels, dstRate, dstChannels);
            }
            return;
        }

        auto &state = getAudioSwrBridgeState();
        const auto &cfg = ps2x::getFfmpegRuntimeConfig();

        bool usedSwr = false;
        if (cfg.audioSwrResample && ps2x::isFfmpegRuntimeAvailable())
        {
            state.swrScratch.clear();
            if (ps2x::Ps2AudioResampler::resampleS16(
                    mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, state.swrScratch) &&
                !state.swrScratch.empty())
            {
                state.swrCalls.fetch_add(1, std::memory_order_relaxed);

                if (cfg.audioSwrAbVerify)
                {
                    // A/B 误差对照：与手写线性参考比对，防止声道交织错误或静音异常
                    state.refScratch.clear();
                    ps2x::Ps2AudioResampler::resampleS16LinearReference(
                        mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, state.refScratch);
                    const ps2x::AudioResampleAbMetrics ab =
                        ps2x::Ps2AudioResampler::verifyAb(state.refScratch, state.swrScratch);
                    state.abChecks.fetch_add(1, std::memory_order_relaxed);

                    if (!ab.passed)
                    {
                        // 超差立即回退手写参考结果，保证听感零爆音
                        const uint64_t mismatches =
                            state.abMismatchFallbacks.fetch_add(1, std::memory_order_relaxed) + 1;
                        if (mismatches <= 8 || (mismatches % 128) == 0)
                        {
                            std::cerr << "[Audio-SWR][A/B] 误差超限回退手写参考: rmsDiff="
                                      << ab.rmsDiff << " maxAbsDiff=" << ab.maxAbsDiff
                                      << " count=" << mismatches << std::endl;
                        }
                        outHostPcm = state.refScratch;
                        usedSwr = false;
                    }
                    else
                    {
                        outHostPcm = state.swrScratch;
                        usedSwr = true;
                    }
                }
                else
                {
                    outHostPcm = state.swrScratch;
                    usedSwr = true;
                }
            }
            else
            {
                // libswresample 失败，记录并回退手写
                state.fallbackCalls.fetch_add(1, std::memory_order_relaxed);
            }
        }

        if (!usedSwr && outHostPcm.empty())
        {
            // 默认路径与失败回退路径：手写线性重采样
            ps2x::Ps2AudioResampler::resampleS16LinearReference(
                mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, outHostPcm);
        }

        // 若录像开启，将最终宿主格式 S16 PCM 送往录像音频轨
        if (!outHostPcm.empty() && dstChannels > 0)
        {
            ps2x::GsCaptureHook::globalInstance().onAudioMixedS16(
                outHostPcm.data(), outHostPcm.size() / dstChannels, dstRate, dstChannels);
        }
    }
}
// [落点 3：在现有 Audio.cpp 送往 raylib UpdateAudioStream 前的混音输出函数内调用]
//   // mixedPcm 为手写 VAG/SPU2 混音产出（保留循环点/ADPCM/插值/变调/混响）
//   remapMixedS16PcmForHostOutput(mixedPcm, srcSampleRate, srcChannels,
//                                 hostSampleRate, hostChannels, hostOutPcm);
//   // 随后按原有逻辑将 hostOutPcm 写入宿主音频流。
```

---

### 四、③ 三后端 `Present` 接录像与截图（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）

先交付共享挂接组件 `GsCaptureHook`（完整文件），再给 DX11 / GLHW / CPU 三后端的函数级补丁。

=== FILE: include/runtime/gs/gs_capture_hook.h ===
```h
#pragma once

#include "runtime/ps2_recorder.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace ps2x
{
    // 统一管理 DX11 / GLHW / CPU 三条 GS 后端 Present 路径的录像提交与单帧截图钩子。
    // 关键约束：
    //   1. 不持有任何 GS 后端互斥锁（如 GSDx11Backend::mtx_）执行编码/磁盘 I/O 或 thread::join；
    //   2. 录像在后台线程运行，满 3 槽队列丢帧，绝不阻塞 Present；
    //   3. 无 FFmpeg 或缺 DLL 时不启动录像、不报错；截图自动回退无依赖 24-bit BMP；
    //   4. 任何设备丢失/Reset 均能安全冲刷容器尾（moov/Cue）落盘。
    class GsCaptureHook
    {
    public:
        GsCaptureHook() = default;
        ~GsCaptureHook();

        GsCaptureHook(const GsCaptureHook &) = delete;
        GsCaptureHook &operator=(const GsCaptureHook &) = delete;

        // 进程级共享实例，便于 Audio.cpp 将已混音 PCM 投递到当前活跃录像轨，
        // 也支持外部前端（如 raylib 热键）调用 requestScreenshot()。
        static GsCaptureHook &globalInstance();

        // 后端 Initialize 时调用：重置失败抑制标志，等待首个有效分辨率的 Present 延迟启动录像。
        void onBackendInitialize();

        // 后端 Reset 时调用：若当前正在录像则安全冲刷停止，下帧按需重新启动。
        void onBackendReset();

        // 后端 Shutdown / 析构时调用：确保后台编码线程 join 且 MP4/MKV 容器尾完整落盘。
        void onBackendShutdown();

        // 设备丢失（OnDeviceLost）解锁后调用：安全停录，绝不在持有后端 mtx_ 时调用！
        void onBackendDeviceLost();

        // 请求在下一帧 Present 时抓拍一张截图到 PS2X_SCREENSHOT_DIR（时间戳命名）。
        void requestScreenshot() noexcept;

        // Present 完成点钩子（建议在释放后端 mtx_ 后，直接传入已有 PresentationFrame 的 RGBA 缓冲，零额外整帧拷贝）：
        //   rgba        - 指向 RGBA8 像素起始地址
        //   width/height- 帧宽高（像素）
        //   strideBytes - 行字节跨度（<=0 时按 width * 4 处理）
        //   fps         - 目标帧率（默认 60）
        void onFramePresented(const uint8_t *rgba, int width, int height, int strideBytes, int fps = 60);

        // 可选音频轨钩子（由 Audio.cpp 混音输出点调用）：仅当录像激活且采样参数匹配时投递。
        void onAudioMixedS16(const int16_t *pcm, size_t frameCount,
                             uint32_t sampleRate, uint32_t channels);

        // 立即使用指定路径保存截图（优先 PNG，无 FFmpeg 自动回退 24-bit BMP）。
        bool saveScreenshotNow(const uint8_t *rgba, int width, int height, int strideBytes,
                               std::string *outSavedPath = nullptr);

        RecorderStats recorderStats() const;

    private:
        void ensureRecorderStartedLocked(int width, int height, int fps);
        void stopRecorderLocked();

        mutable std::mutex m_lifecycleMutex;
        Ps2Recorder m_recorder;
        int m_activeWidth = 0;
        int m_activeHeight = 0;
        int m_activeFps = 60;
        uint32_t m_audioSampleRate = 0;
        uint32_t m_audioChannels = 0;
        bool m_startAttemptFailed = false;
        std::atomic<bool> m_screenshotRequested{false};
    };
}
```
=== END FILE ===

=== FILE: src/lib/gs/gs_capture_hook.cpp ===
```cpp
#include "runtime/gs/gs_capture_hook.h"

#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"

#include <iostream>

namespace ps2x
{
    GsCaptureHook::~GsCaptureHook()
    {
        onBackendShutdown();
    }

    GsCaptureHook &GsCaptureHook::globalInstance()
    {
        static GsCaptureHook s_instance;
        return s_instance;
    }

    void GsCaptureHook::onBackendInitialize()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::onBackendReset()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
        // Reset 后允许下一次有效 Present 按配置重新开启录像
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::onBackendShutdown()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
    }

    void GsCaptureHook::onBackendDeviceLost()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
        // 设备丢失后后续帧可能切回 CPU 后端继续 Present，允许 CPU 后端平滑续录新分段
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::requestScreenshot() noexcept
    {
        m_screenshotRequested.store(true, std::memory_order_release);
    }

    void GsCaptureHook::ensureRecorderStartedLocked(int width, int height, int fps)
    {
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return;

        // 无 FFmpeg 编译或运行期缺 DLL 时静默跳过，不报错、不崩溃
        if (!isFfmpegRuntimeAvailable())
            return;

        if (m_startAttemptFailed)
            return;

        // 若正在录像但呈现分辨率发生变化，安全停录冲刷旧文件并按新分辨率重开，避免编码器尺寸失配
        if (m_recorder.isRecording())
        {
            if (m_activeWidth == width && m_activeHeight == height)
                return;
            stopRecorderLocked();
        }

        const int clampedFps = (fps > 0 && fps <= 120) ? fps : 60;
        const bool ok = m_recorder.startFromEnvIfEnabled(
            width, height, clampedFps, m_audioSampleRate, m_audioChannels);
        if (ok)
        {
            m_activeWidth = width;
            m_activeHeight = height;
            m_activeFps = clampedFps;
        }
        else
        {
            // 避免每帧重复尝试初始化失败的编码器，直到下次 Initialize/Reset
            m_startAttemptFailed = true;
        }
    }

    void GsCaptureHook::stopRecorderLocked()
    {
        if (m_recorder.isRecording())
        {
            m_recorder.stop();
        }
        m_activeWidth = 0;
        m_activeHeight = 0;
    }

    void GsCaptureHook::onFramePresented(const uint8_t *rgba, int width, int height, int strideBytes, int fps)
    {
        if (rgba == nullptr || width <= 0 || height <= 0)
            return;

        const int effectiveStride = (strideBytes > 0) ? strideBytes : (width * 4);

        // 1. 单帧截图钩子：原子消费请求标志（即使无 FFmpeg 也可回退 24-bit BMP）
        if (m_screenshotRequested.exchange(false, std::memory_order_acq_rel))
        {
            std::string savedPath;
            if (saveScreenshotNow(rgba, width, height, effectiveStride, &savedPath))
            {
                std::cerr << "[Capture] 截图已保存: " << savedPath << std::endl;
            }
        }

        // 2. 录像快速路径：未开启配置时零锁直接返回
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return;

        {
            std::lock_guard<std::mutex> lock(m_lifecycleMutex);
            ensureRecorderStartedLocked(width, height, fps);
        }

        // 3. 非阻塞提交：Ps2Recorder 内部使用 3 槽队列，满队列直接丢帧，绝不阻塞 Present
        if (m_recorder.isRecording())
        {
            m_recorder.submitVideoFrameRgba(rgba, width, height, effectiveStride);
        }
    }

    void GsCaptureHook::onAudioMixedS16(const int16_t *pcm, size_t frameCount,
                                        uint32_t sampleRate, uint32_t channels)
    {
        if (pcm == nullptr || frameCount == 0 || sampleRate == 0 || channels == 0)
            return;

        // 记录最新音频格式供录像启动时使用
        if (m_audioSampleRate == 0 || m_audioChannels == 0)
        {
            std::lock_guard<std::mutex> lock(m_lifecycleMutex);
            if (m_audioSampleRate == 0)
                m_audioSampleRate = sampleRate;
            if (m_audioChannels == 0)
                m_audioChannels = channels;
        }

        // 仅在录像激活且音频参数一致时投递
        if (m_recorder.isRecording() &&
            sampleRate == m_audioSampleRate &&
            channels == m_audioChannels)
        {
            m_recorder.submitAudioPcmS16(pcm, frameCount);
        }
    }

    bool GsCaptureHook::saveScreenshotNow(const uint8_t *rgba, int width, int height, int strideBytes,
                                          std::string *outSavedPath)
    {
        if (rgba == nullptr || width <= 0 || height <= 0)
            return false;

        const auto &cfg = getFfmpegRuntimeConfig();
        // 有 FFmpeg 时优先 .png，无 FFmpeg 或缺 DLL 时直接用 .bmp 匹配无依赖回退实现
        const std::string ext = isFfmpegRuntimeAvailable() ? ".png" : ".bmp";
        const std::string path = Ps2Recorder::makeTimestampedPath(cfg.screenshotDir, ext);
        const bool ok = Ps2Recorder::saveScreenshotRgba(
            path, rgba, width, height, (strideBytes > 0) ? strideBytes : (width * 4));
        if (ok && outSavedPath != nullptr)
            *outSavedPath = path;
        return ok;
    }

    RecorderStats GsCaptureHook::recorderStats() const
    {
        return m_recorder.stats();
    }
}
```
=== END FILE ===

#### 三后端函数级挂接补丁（DX11 / GLHW / CPU）

注意锁顺序纪律：`GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend`。所有 `GsCaptureHook` 生命周期/提交调用均放在**释放后端 `mtx_` 之后**，杜绝死锁与编码器 `join()` 卡锁。

```cpp
// ============================================================================
// 补丁 3A：DX11 后端
// 落点文件：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.h & gs_dx11_backend.cpp
// ============================================================================

// [gs_dx11_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_dx11_backend.h GSDx11Backend 类私有成员追加]
// 不单独持有一份 Ps2Recorder，通过指针绑定进程共享 GsCaptureHook（便于与 Audio.cpp 同步音频轨），
// 同时保留单后端覆盖能力（单元测试可注入独立 hook）。
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureStopPendingOnDeviceLost_ = false;

// [gs_dx11_backend.cpp 析构函数]
GSDx11Backend::~GSDx11Backend()
{
    // 先释放/停止录像线程（不持 mtx_），避免与 Present 或后台线程死锁
    if (captureHook_ != nullptr)
    {
        captureHook_->onBackendShutdown();
    }
    Shutdown();
}

// [gs_dx11_backend.cpp Initialize(uint8_t *vram, uint32_t vramSize)]
// 在原 Initialize 持 mtx_ 完成设备与资源初始化、离开锁作用域后追加：
if (captureHook_ != nullptr)
{
    captureHook_->onBackendInitialize();
}

// [gs_dx11_backend.cpp Reset()]
// 在原 Reset 持 mtx_ 完成状态重置、离开锁作用域后追加：
if (captureHook_ != nullptr)
{
    captureHook_->onBackendReset();
}

// [gs_dx11_backend.cpp OnDeviceLostLocked() 末尾]
// 严禁在持有 mtx_ 时调用 stop()/join()！仅置位标记，在解锁边界统一冲刷停录。
captureStopPendingOnDeviceLost_ = true;

// [gs_dx11_backend.cpp Present(const GSPresentationRequest &request) 出口处]
// 说明：在原 Present 逻辑（无论是同步 PullGpu 还是异步 dual-slot harvest）组装完成
// PresentationFrame frame 后，先释放 mtx_，再直接复用 frame.rgba / frame.pixels 缓冲提交：
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame{};
    bool needNotifyDeviceLost = false;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        // ... 执行原有 DX11 Present 逻辑（同步/异步 readback、回退 cpuFallback_.Present）生成 frame ...
        frame = PresentLocked(request);
        if (captureStopPendingOnDeviceLost_)
        {
            needNotifyDeviceLost = true;
            captureStopPendingOnDeviceLost_ = false;
        }
    }

    // 锁外处理设备丢失停录与非阻塞录像/截图提交，不阻塞渲染锁
    if (captureHook_ != nullptr)
    {
        if (needNotifyDeviceLost)
        {
            captureHook_->onBackendDeviceLost();
        }
        if (!frame.pixels.empty() && frame.width > 0 && frame.height > 0)
        {
            const int strideBytes = (frame.strideBytes > 0)
                                        ? static_cast<int>(frame.strideBytes)
                                        : static_cast<int>(frame.width * 4u);
            captureHook_->onFramePresented(
                frame.pixels.data(),
                static_cast<int>(frame.width),
                static_cast<int>(frame.height),
                strideBytes,
                60);
        }
    }
    return frame;
}

// ============================================================================
// 补丁 3B：OpenGL HW 后端
// 落点文件：ps2xRuntime/src/lib/gs/glhw/gs_glhw_backend.h & gs_glhw_backend.cpp
// ============================================================================

// [gs_glhw_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_glhw_backend.h GSGlHwBackend 类私有成员追加]
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureStopPendingOnDeviceLost_ = false;

// [gs_glhw_backend.cpp 析构 / Initialize / Reset / OnDeviceLostLocked / Present]
// 1. 析构函数首行：if (captureHook_ != nullptr) captureHook_->onBackendShutdown();
// 2. Initialize 锁外末尾：if (captureHook_ != nullptr) captureHook_->onBackendInitialize();
// 3. Reset 锁外末尾：if (captureHook_ != nullptr) captureHook_->onBackendReset();
// 4. OnDeviceLostLocked 末尾（含 MakeCurrent 失败路由）：captureStopPendingOnDeviceLost_ = true;
// 5. Present 完整包装（复用 PBO TryHarvestPresentReadback 或 blocking fallback 产出的 frame.pixels）：
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame{};
    bool needNotifyDeviceLost = false;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        frame = PresentLocked(request);
        if (captureStopPendingOnDeviceLost_)
        {
            needNotifyDeviceLost = true;
            captureStopPendingOnDeviceLost_ = false;
        }
    }

    if (captureHook_ != nullptr)
    {
        if (needNotifyDeviceLost)
        {
            captureHook_->onBackendDeviceLost();
        }
        if (!frame.pixels.empty() && frame.width > 0 && frame.height > 0)
        {
            const int strideBytes = (frame.strideBytes > 0)
                                        ? static_cast<int>(frame.strideBytes)
                                        : static_cast<int>(frame.width * 4u);
            captureHook_->onFramePresented(
                frame.pixels.data(),
                static_cast<int>(frame.width),
                static_cast<int>(frame.height),
                strideBytes,
                60);
        }
    }
    return frame;
}

// ============================================================================
// 补丁 3C：CPU 后端（当 PS2X_GS_BACKEND=cpu 作为主后端运行时生效；作为 DX11/GLHW 内部 fallback 时禁用防重复提交）
// 落点文件：ps2xRuntime/src/lib/gs/cpu/gs_cpu_backend.h & gs_cpu_backend.cpp
// ============================================================================

// [gs_cpu_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_cpu_backend.h GSCpuBackend 类公有方法与私有成员追加]
// 当 GSCpuBackend 作为 DX11/GLHW 的内嵌 cpuFallback_ 成员时，由外层后端调用 setCaptureHookEnabled(false)，
// 防止同一帧在 fallback 路径中被重复提交两次。
void SetCaptureHookEnabled(bool enabled) noexcept { captureHookEnabled_ = enabled; }

// 私有成员：
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureHookEnabled_ = true;

// [gs_cpu_backend.cpp 析构 / Initialize / Reset / Present]
// 1. 析构函数：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendShutdown();
// 2. Initialize 锁外末尾：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendInitialize();
// 3. Reset 锁外末尾：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendReset();
// 4. Present 返回前（复用 CPU 后端已组装好的 PresentationFrame 缓冲，零额外整帧拷贝）：
PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame = PresentInternal(request);
    if (captureHookEnabled_ && captureHook_ != nullptr &&
        !frame.pixels.empty() && frame.width > 0 && frame.height > 0)
    {
        const int strideBytes = (frame.strideBytes > 0)
                                    ? static_cast<int>(frame.strideBytes)
                                    : static_cast<int>(frame.width * 4u);
        captureHook_->onFramePresented(
            frame.pixels.data(),
            static_cast<int>(frame.width),
            static_cast<int>(frame.height),
            strideBytes,
            60);
    }
    return frame;
}
// 同时在 GSDx11Backend 构造函数与 GSGlHwBackend 构造函数中加一行：
//     cpuFallback_.SetCaptureHookEnabled(false);
```

---

### 五、④ `CopyFfmpegDlls.cmake`、CMake 延迟加载补丁与 LGPL 清单口径

=== FILE: cmake/CopyFfmpegDlls.cmake ===
```cmake
if(NOT DEFINED source_dir OR source_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Dsource_dir=<ffmpeg bin dir>")
endif()

if(NOT DEFINED dest_dir OR dest_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Ddest_dir=<target output dir>")
endif()

# 默认严格模式（CI/构建强校验）；仅在显式 -Dstrict_mode=OFF 时降级为 WARNING
if(NOT DEFINED strict_mode)
    set(strict_mode ON)
endif()

if(NOT EXISTS "${source_dir}")
    if(strict_mode)
        message(FATAL_ERROR
            "FFmpeg runtime DLL directory does not exist: '${source_dir}'. "
            "Rebuild target 'ffmpeg_external' or configure with -DPS2X_ENABLE_FFMPEG=OFF.")
    else()
        message(WARNING "FFmpeg runtime DLL directory missing: '${source_dir}' (strict_mode=OFF, skipping copy).")
        return()
    endif()
endif()

# 1. LGPL 合规红线：严禁目录中混入 GPL-only / non-free 运行时库
set(forbidden_gpl_patterns
    "*x264*.dll"
    "*x265*.dll"
    "*fdk-aac*.dll"
    "*libfdk*.dll"
    "postproc*.dll"
)
set(found_forbidden "")
foreach(pat IN LISTS forbidden_gpl_patterns)
    file(GLOB matched_forbidden "${source_dir}/${pat}")
    if(matched_forbidden)
        list(APPEND found_forbidden ${matched_forbidden})
    endif()
endforeach()
if(found_forbidden)
    string(JOIN ", " forbidden_str ${found_forbidden})
    message(FATAL_ERROR
        "LGPL compliance violation: detected GPL/non-free DLL(s) in '${source_dir}': ${forbidden_str}. "
        "Use an LGPL-only FFmpeg build (e.g. lgpl-amd64-shared).")
endif()

# 2. 逐一强校验 5 个核心 FFmpeg 运行时 DLL
set(required_dll_prefixes
    "avcodec"
    "avformat"
    "avutil"
    "swresample"
    "swscale"
)

set(missing_components "")
foreach(prefix IN LISTS required_dll_prefixes)
    file(GLOB matched_dlls "${source_dir}/${prefix}*.dll")
    if(NOT matched_dlls)
        list(APPEND missing_components "${prefix}-*.dll")
    endif()
endforeach()

if(missing_components)
    string(JOIN ", " missing_str ${missing_components})
    if(strict_mode)
        message(FATAL_ERROR
            "Missing required FFmpeg runtime DLL(s) in '${source_dir}': ${missing_str}. "
            "Verify the prebuilt archive extracted completely or configure with -DPS2X_ENABLE_FFMPEG=OFF.")
    else()
        message(WARNING "Missing FFmpeg runtime DLL(s): ${missing_str}; runtime probe will safely fall back.")
    endif()
endif()

# 3. 拷贝全部运行时 DLL（含核心 5 库及附属 LGPL/MIT 依赖库如 zlib/openh264 等）并生成清单
file(GLOB ffmpeg_runtime_dlls "${source_dir}/*.dll")
file(MAKE_DIRECTORY "${dest_dir}")

set(manifest_lines "# Auto-generated by CopyFfmpegDlls.cmake\
WebChannel 会话已建立并关闭 (SID=bzBaqB...1DeA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_34f95a23804f3194 requestId=r_43b23e198ba889ab responseId=rc_1beb22305e5125f9
生成遥测: 出 13.2K tok · 解码 70.3 t/s (峰值 603) · 端到端 47.6 t/s · 首字 69.6s · 总 272.3s
