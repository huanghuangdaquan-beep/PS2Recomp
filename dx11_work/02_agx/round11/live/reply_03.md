生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 接入 MPEG 零拷贝帧池实现与逐像素自检
[Agent 状态] 实现 MPEG.cpp 零拷贝解码回退路径
[思考] 分析本地代码库文件以制定C++20补丁方案
模型输出:
### 结论与审计裁决

1. **HEAD 现状与核心热点定位**：当前 HEAD 的 `MpegFfmpegDecoder::convertFrame` 已缓存复用 `m_swsCtx`（按 `width/height/srcFormat`），剩余主热点在两处：① `receiveFrames` 阶段无论帧是否最终被消费，每帧均立即 `sws_scale` 并堆分配 `std::vector<uint8_t>`（每帧 640×448 约 1.15 MB，UMA 带宽双倍写入）；② 缺乏运行期 DLL 探针守卫（缺 `swscale`/`avcodec` 时直接调用 FFmpeg 符号）。
2. **Round 10 补丁（`q_01..q_05`）不可直接套用的 5 处缺陷**：
   - **像素不等价**：`ps2_mpeg_frame_pool.cpp` 同分辨率强用 `SWS_POINT`，而 HEAD 旧路径用 `SWS_BILINEAR`；YUV420P 即使 1:1 分辨率也存在 2×2 色度上采样，`SWS_POINT` 与 `SWS_BILINEAR` 在色度边缘会产生最高 ±15~30 通道差。本轮统一为 `SWS_BILINEAR`，保证 `PS2X_MPEG_ZERO_COPY=0/1` 逐像素 **0 差值**。
   - **越界实现 RAW8**：`q_05` 接管了 `sceMpegGetPictureRAW8/xy`；按审计约束本轮保留 HEAD 的 `TODO_NAMED`，不编造 RAW8 成功路径。
   - **缺少可调池容量与 A/B 开关**：`ps2_mpeg_frame_pool.h` 硬编码 `kRingCapacity = 4`，`ps2_ffmpeg_config` 缺少 `PS2X_MPEG_AB_VERIFY` 与 `PS2X_MPEG_POOL_CAPACITY`；且 `MpegZeroCopyPipeline` 缺少故障注入钩子，无法离线自检分配/sws 失败回退。
   - **缺口与日志丢失**：`q_02` 为截断续写，缺少 `MpegDecodeSink`、`MpegFrameOrderEntry`、`MpegPerfCounters`、`fallbackConvertAvFrameToRgba` 与 `maybeEmitMpegPerfLog` 定义；`q_05` 删掉了 `sceMpegDemuxPss`/`Ring` 的原有 trace 日志，且 `sceMpegGetPicture` 锁外写完 RDRAM 后用 `getPlaybackState(mpegAddr)` 重新插表（若并发 `sceMpegDelete` 会复活僵尸项）。
   - **HEAD `sceMpegGetPicture` 潜在解锁穿透**：`waitExternal` / `waitVSync` 后无 `return;`（依赖调度器抛异常），补上 `return;` 防止无锁访问 `playback`。

---

## 1. 函数级落点清单（对照当前 HEAD `MPEG.cpp`）

| 模块 / 函数 | HEAD 落点（行号） | 旧逻辑摘要 | 新逻辑摘要 | 精确回退条件 |
| :--- | :--- | :--- | :--- | :--- |
| 顶部 `#include` | L1–L21 | 仅含 FFmpeg 头与 `<deque>/<memory>` | 新增 `ps2_ffmpeg_config.h`、`ps2_mpeg_frame_pool.h`、`<chrono>` | 无（纯头文件引入） |
| 内部辅助结构体 | L24–L35 之后 | 仅 `MpegDecodedFrame` | 新增 `MpegFrameOrderEntry`、`MpegPerfCounters`、`MpegDecodeSink`、`fallbackConvertAvFrameToRgba`、`verifyMpegRgbaAb`、`maybeEmitMpegPerfLog` | 默认 `PS2X_MPEG_ZERO_COPY=0` 时不创建池，零额外开销 |
| `MpegFfmpegDecoder::ensureInitialized` | L214–L260 | 直接调用 `avcodec_find_decoder` | 入口先查 `getFfmpegRuntimeConfig().dllProbe.hasCoreVideo()` | 缺任意核心 DLL 时直接返回 `false` 降级 |
| `MpegFfmpegDecoder::feed` / `flush` / `sendPacket` | L68–L182、L262–L304 | 参数为 `std::deque<MpegDecodedFrame>&` | 参数改为 `MpegDecodeSink &sink`；`flush` 增加 `dllProbe.hasCoreVideo()` 检查 | `PS2X_MPEG_ZERO_COPY=0` 时 `sink.zeroCopyPool==nullptr`，完全走旧队列 |
| `MpegFfmpegDecoder::receiveFrames` | L306–L333 | 每帧直接调 `convertFrame` 写 `rgba` vector | 若 `zeroCopyPool` 可用且像素格式为 `YUV420P`/`YUVJ420P`，先 `pushDecodedFrame`（`av_frame_move_ref`）；同时往 `frameOrder` 压入元数据 | 池关闭/满/非 YUV420P/`av_frame_alloc` 失败/故障注入 -> `m_frame` 完好未移走，直接回退 `convertFrame(*sink.legacyFrames)`，严格保持 FIFO 帧序 |
| `MpegFfmpegDecoder::convertFrame` | L335–L390 | 复用 `m_swsCtx`（`SWS_BILINEAR`）转 RGBA 入 `deque` | 保持原实现不变，仅作为默认路径与池满/异常时的回退路径 | `sws_getContext`/`sws_scale` 失败返回 `false` 并 `av_frame_unref` |
| `MpegPlaybackState` | L436–L463 | 仅持 `decodedFrames` | 新增 `frameOrder`、`unique_ptr<MpegZeroCopyPipeline> zeroCopyPool`、`rgbaScratch`、`abRefScratch`、`perf` 及 `ensureZeroCopyPool`/`makeSink`/`clearDecodedQueues` | 默认 `0` 时 `zeroCopyPool` 保持 `nullptr`，不预分配任何 `AVFrame` |
| `decodedFrameIntervalQ32` / `presentationTickForFrame` | L604–L670 | 接收 `const MpegDecodedFrame&` | 改为接收 `const MpegFrameOrderEntry&`（字段完全一致） | 行为 100% 等价 |
| `flushDecoderIfEnded` / `feedElementaryStream` | L854–L946 | 传 `playback.decodedFrames`，序列头同步时仅 `decodedFrames.clear()` | 传 `playback.makeSink()`；序列头同步/重置时调 `playback.clearDecodedQueues()` 清池 | `feed` 失败时重建同步状态，不泄漏池槽 |
| `mpegDemuxBackpressured` | L1134–L1150 | 仅检查 `decodedFrames.size() >= kMaxDecodedPicturesAhead` | 额外检查 `zeroCopyPool->isFull()`，命中记 `backpressureHits` | EOF 时放行；默认 `0` 仅看 `frameOrder.size()` |
| `writeDecodedFrameToGuest` | L1353–L1403 | 读 `frame.rgba` 写 16px 宏块条带 | 抽出 `writeRgbaBufferToGuest(rdram, destAddr, rgba, w, h)`，旧函数直接转发 | 字节布局 100% 一致 |
| `sceMpegGetPicture` | L1919–L2049 | 弹出 `decodedFrames.front()` 写 RDRAM | 按 `frameOrder.front()` 分流：若 `fromZeroCopyPool`，在消费点调用 `convertFrontToRgba32` 写入复用 `rgbaScratch`（`AB_VERIFY=1` 时做逐像素比对），`popFront()` 释放槽并 `swap` 出锁外写 RDRAM，写完按 `find()` 归还缓冲容量 | `convertFrontToRgba32` 失败 -> 立即用 `peekFront()` 走 `fallbackConvertAvFrameToRgba` 兜底后再 `popFront()`，不丢帧、不泄漏槽 |
| `sceMpegFlush` / `sceMpegAddBs` / `sceMpegDemuxPss` / `sceMpegDemuxPssRing` / `sceMpegIsEnd` / `sceMpegIsRefBuffEmpty` | L1502–L1868、L2081–L2130 | 查 `decodedFrames.size()/empty()` | 统一改查 `queuedPictureCount()` / `hasQueuedPictures()`；保留全部 trace 日志与音频回调分发 | 与旧行为逐字等价 |
| `sceMpegClearRefBuff` / `sceMpegDelete` / `sceMpegReset` / `notifyMpegCdStreamStart` | L1597–L1616、L1712–L1724、L2131–L2168、L1440–L1464 | 清空 `playback` | 显式调用 `clearDecodedQueues()` 归还所有 `AVFrame` 槽并在 `Delete`/`Reset` 时刷出 perf 统计 | 任何 seek/reset/delete 后池槽全部 `av_frame_unref` 归零 |
| `sceMpegGetPictureRAW8` / `RAW8xy` | L2051–L2060 | `TODO_NAMED(...)` | **保持原样不修改**（审计裁决：RAW8 暂不算通） | 显式未实现 |

---

## 2. 最小可编译 / 可落子集补丁

### 配置项扩展（新增 `PS2X_MPEG_AB_VERIFY` 与 `PS2X_MPEG_POOL_CAPACITY`）
- `PS2X_MPEG_ZERO_COPY`：默认 `0`（缺 `avcodec`/`avutil`/`swscale` 时强制 `0`）。
- `PS2X_MPEG_AB_VERIFY`：默认 `0`（仅在 `mpegZeroCopy == true` 时允许开启）。
- `PS2X_MPEG_POOL_CAPACITY`：默认 `4`，钳制 `[2, 8]`（适配 i3-4170 / HD4400 / 12GB DDR3-1333 UMA：4 槽 720×480 YUV420P 约 2.1 MB，8 槽上限约 4.2 MB + 1 个复用 RGBA scratch 约 1.4 MB）。

=== FILE: ps2xRuntime/include/runtime/ps2_ffmpeg_config.h ===
```h
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    // 分库运行期 DLL 探针结果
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

        // ① IPU FFmpeg 快路径开关（PS2X_IPU_FFMPEG_DECODE，默认 0）
        bool ipuFfmpegDecode = false;
        // ① IPU 手写 vs FFmpeg 逐像素 A/B 对照开关（PS2X_IPU_FFMPEG_AB_VERIFY，默认 0）
        bool ipuFfmpegAbVerify = false;

        // ② MPEG 零拷贝帧池开关（PS2X_MPEG_ZERO_COPY，默认 0）
        bool mpegZeroCopy = false;
        // ② MPEG 零拷贝 vs 旧路径逐像素 A/B 校验开关（PS2X_MPEG_AB_VERIFY，默认 0）
        bool mpegAbVerify = false;
        // ② MPEG 帧池容量（PS2X_MPEG_POOL_CAPACITY，默认 4，钳制 [2, 8]，按 12GB UMA 保守给定）
        size_t mpegPoolCapacity = 4u;
        // ② MPEG 性能诊断计数日志开关（PS2X_MPEG_PERF_LOG，默认 0）
        bool mpegPerfLog = false;

        // ③ 音频 libswresample 重采样开关（PS2X_AUDIO_SWR_RESAMPLE，默认 0）
        bool audioSwrResample = false;
        // ③ 音频重采样 A/B 校验开关（PS2X_AUDIO_SWR_AB_VERIFY，默认 0；无 FFmpeg 强制 false）
        bool audioSwrAbVerify = false;
        // ③ 宿主采样率（PS2X_AUDIO_HOST_RATE，默认 0 = 跟随 48000 Hz）
        uint32_t audioHostSampleRate = 0u;

        // ④ 录像开关与目标路径（PS2X_RECORD_MP4，默认 0）
        bool recordEnabled = false;
        std::string recordPath;
        // ④ 录像码率（PS2X_RECORD_BITRATE，默认 4 Mbps）
        int64_t recordBitrate = 4000000;
        // ④ 录像编码线程数（PS2X_RECORD_THREADS，2C4T 默认 1，钳制 [1, 2]）
        int recordThreads = 1;
        // ④ 截图落盘目录（PS2X_SCREENSHOT_DIR，默认 "captures"；无 FFmpeg 仍走 24-bit BMP）
        std::string screenshotDir = "captures";
    };

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();
    void reloadFfmpegRuntimeConfig();
    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult);
}
```

=== FILE: ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp ===
```cpp
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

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
            if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
            {
                out.assign(buf);
                std::free(buf);
            }
#else
            if (const char *v = std::getenv(name); v != nullptr)
            {
                out.assign(v);
            }
#endif
            return out;
        }

        bool parseEnvBool(const char *name, bool defaultVal = false)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            return v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON";
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultVal, int64_t minVal, int64_t maxVal)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            char *end = nullptr;
            const long long parsed = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str())
            {
                return defaultVal;
            }
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        bool isForceMissingDll(const std::string &forceMissingCsv, const char *libName)
        {
            if (forceMissingCsv.empty())
            {
                return false;
            }
            if (forceMissingCsv == "all" || forceMissingCsv == "1")
            {
                return true;
            }
            return forceMissingCsv.find(libName) != std::string::npos;
        }

        bool probeSingleDll(const char *baseName, int majorVersion, const std::string &forceMissingCsv)
        {
            if (isForceMissingDll(forceMissingCsv, baseName))
            {
                return false;
            }
#if !PS2X_HAS_FFMPEG
            (void)majorVersion;
            return false;
#elif defined(_WIN32)
            std::string versioned = std::string(baseName) + "-" + std::to_string(majorVersion) + ".dll";
            std::string plain = std::string(baseName) + ".dll";
            const char *candidates[2] = {versioned.c_str(), plain.c_str()};
            for (const char *name : candidates)
            {
                if (GetModuleHandleA(name) != nullptr)
                {
                    return true;
                }
                HMODULE h = LoadLibraryExA(name, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (h != nullptr)
                {
                    FreeLibrary(h);
                    return true;
                }
            }
            return false;
#else
            (void)majorVersion;
            return true;
#endif
        }

        FfmpegDllProbeResult runDllProbeLocked()
        {
            if (g_probeOverride.has_value())
            {
                return *g_probeOverride;
            }
            FfmpegDllProbeResult r{};
            r.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
            if (!r.compiledWithFfmpeg)
            {
                return r;
            }
            const std::string forceMissing = readEnvString("PS2X_FFMPEG_FORCE_MISSING_DLL");
#if PS2X_HAS_FFMPEG
            r.avcodec = probeSingleDll("avcodec", LIBAVCODEC_VERSION_MAJOR, forceMissing);
            r.avformat = probeSingleDll("avformat", LIBAVFORMAT_VERSION_MAJOR, forceMissing);
            r.avutil = probeSingleDll("avutil", LIBAVUTIL_VERSION_MAJOR, forceMissing);
            r.swscale = probeSingleDll("swscale", LIBSWSCALE_VERSION_MAJOR, forceMissing);
            r.swresample = probeSingleDll("swresample", LIBSWRESAMPLE_VERSION_MAJOR, forceMissing);
#else
            (void)forceMissing;
#endif
            return r;
        }

        FfmpegRuntimeConfig buildConfigLocked()
        {
            FfmpegRuntimeConfig cfg{};
            cfg.dllProbe = runDllProbeLocked();

            cfg.ipuFfmpegDecode = cfg.dllProbe.hasCoreIpu() && parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            cfg.ipuFfmpegAbVerify = cfg.ipuFfmpegDecode && parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);

            // 缺 avcodec/avutil/swscale 时强制关闭零拷贝与 A/B 校验
            cfg.mpegZeroCopy = cfg.dllProbe.hasCoreVideo() && parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            cfg.mpegAbVerify = cfg.mpegZeroCopy && parseEnvBool("PS2X_MPEG_AB_VERIFY", false);
            cfg.mpegPoolCapacity = static_cast<size_t>(parseEnvInt64("PS2X_MPEG_POOL_CAPACITY", 4, 2, 8));
            cfg.mpegPerfLog = parseEnvBool("PS2X_MPEG_PERF_LOG", false);

            cfg.audioSwrResample = cfg.dllProbe.hasCoreAudio() && parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            cfg.audioSwrAbVerify = cfg.audioSwrResample && parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);
            cfg.audioHostSampleRate = static_cast<uint32_t>(parseEnvInt64("PS2X_AUDIO_HOST_RATE", 0, 0, 192000));

            const std::string recEnv = readEnvString("PS2X_RECORD_MP4");
            if (cfg.dllProbe.hasCoreRecord() && !recEnv.empty() && recEnv != "0" && recEnv != "false")
            {
                cfg.recordEnabled = true;
                cfg.recordPath = (recEnv == "1" || recEnv == "true" || recEnv == "on") ? std::string{} : recEnv;
            }
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const std::string shotDir = readEnvString("PS2X_SCREENSHOT_DIR");
            cfg.screenshotDir = (!shotDir.empty() && shotDir != "0") ? shotDir : "captures";
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfgLoaded)
        {
            g_cfg = buildConfigLocked();
            g_cfgLoaded = true;
        }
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
```

=== FILE: ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h ===
```h
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct AVFrame;

namespace ps2x
{
    struct MpegPerfSample
    {
        uint64_t framesPushed = 0;
        uint64_t framesPopped = 0;
        uint64_t framesReleasedOnReset = 0;
        uint64_t poolMissFull = 0;
        uint64_t poolMissAlloc = 0;
        uint64_t framesDirectRaw8 = 0;
        uint64_t framesConvertedRgba = 0;
        uint64_t swsRebuilds = 0;
        uint64_t fallbackCount = 0;
        uint64_t totalConvertUs = 0;
    };

    // 离线测试故障注入（生产默认全 false）
    struct MpegZeroCopyFaultInjection
    {
        bool failPushAlloc = false;
        bool failSwsContext = false;
        bool failSwsScale = false;
    };

    // 有界预分配 AVFrame 环形池 + SwsContext 缓存。
    // 受环境变量 PS2X_MPEG_ZERO_COPY（默认 0）与 PS2X_MPEG_POOL_CAPACITY（默认 4，[2,8]）控制；
    // 任何分配/格式/sws 异常均返回 false，由 MPEG.cpp 精确回退旧路径。
    class MpegZeroCopyPipeline
    {
    public:
        static constexpr size_t kMinRingCapacity = 2;
        static constexpr size_t kDefaultRingCapacity = 4;
        static constexpr size_t kMaxRingCapacity = 8;
        static constexpr size_t kRingCapacity = kDefaultRingCapacity;

        // capacity == 0 时读取 getFfmpegRuntimeConfig().mpegPoolCapacity
        explicit MpegZeroCopyPipeline(size_t capacity = 0);
        ~MpegZeroCopyPipeline();

        MpegZeroCopyPipeline(const MpegZeroCopyPipeline &) = delete;
        MpegZeroCopyPipeline &operator=(const MpegZeroCopyPipeline &) = delete;

        // 是否启用零拷贝路径（编译期含 FFmpeg、运行期 DLL 完备且 PS2X_MPEG_ZERO_COPY=1）
        bool enabled() const noexcept;

        // 清空队列中尚未消费的帧（对应 sceMpegReset / sceMpegClearRefBuff / 序列切换），保留预分配壳体
        void resetQueue();

        size_t capacity() const noexcept { return m_ring.size(); }
        size_t queuedCount() const noexcept { return m_count; }
        bool isEmpty() const noexcept { return m_count == 0; }
        bool isFull() const noexcept { return m_count >= m_ring.size(); }

        // 零分配接管刚解码出的 AVFrame（内部用 av_frame_move_ref 移入环形槽位，保留 PTS/DTS）。
        // 返回 false 时不修改 decodedFrame，调用方可安全走旧路径转换。
        bool pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts);

        // 查看队首帧（不弹出），用于查询宽高/PTS 或失败兜底/AB 校验
        const AVFrame *peekFront(int64_t *outPts = nullptr, int64_t *outDts = nullptr) const;

        // 仅当调用 sceMpegGetPicture 需要 RGBA32 时，复用缓存 SwsContext（SWS_BILINEAR，与旧路径等价）写入目标缓冲
        bool convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                  int dstWidth, int dstHeight, uint8_t fixedAlpha = 0x80u);

        // 弹出并 av_frame_unref 队首槽位
        void popFront();

        MpegPerfSample perfSample() const noexcept { return m_perf; }
        void setFaultInjectionForTesting(const MpegZeroCopyFaultInjection &fault) noexcept { m_fault = fault; }

    private:
        struct Slot
        {
            AVFrame *frame = nullptr;
            int64_t pts = 0;
            int64_t dts = 0;
            bool occupied = false;
        };

        struct SwsCache;
        std::unique_ptr<SwsCache> m_swsCache;
        std::vector<Slot> m_ring;
        size_t m_head = 0;
        size_t m_tail = 0;
        size_t m_count = 0;
        MpegPerfSample m_perf{};
        MpegZeroCopyFaultInjection m_fault{};
    };
}
```

=== FILE: ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp ===
```cpp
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

        void resetMeta() noexcept
        {
            srcW = 0;
            srcH = 0;
            srcFmt = AV_PIX_FMT_NONE;
            dstW = 0;
            dstH = 0;
            dstFmt = AV_PIX_FMT_NONE;
            flags = 0;
        }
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

    MpegZeroCopyPipeline::MpegZeroCopyPipeline(size_t capacity)
        : m_swsCache(std::make_unique<SwsCache>())
    {
        const size_t configured = capacity != 0u ? capacity : getFfmpegRuntimeConfig().mpegPoolCapacity;
        const size_t clamped = std::clamp(configured, kMinRingCapacity, kMaxRingCapacity);
        m_ring.resize(clamped);
#if PS2X_HAS_FFMPEG
        // 仅在核心 DLL 就绪时预分配 AVFrame 壳体，避免缺库时误触发 delay-load
        if (getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
        {
            for (auto &slot : m_ring)
                slot.frame = av_frame_alloc();
        }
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
        const auto &cfg = getFfmpegRuntimeConfig();
        return cfg.mpegZeroCopy && cfg.dllProbe.hasCoreVideo();
#else
        return false;
#endif
    }

    void MpegZeroCopyPipeline::resetQueue()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.occupied)
            {
                ++m_perf.framesReleasedOnReset;
            }
            if (slot.frame != nullptr)
            {
                // 归还 AVBufferRef 引用计数，但不销毁 AVFrame 壳体以便下轮复用
                av_frame_unref(slot.frame);
            }
            slot.pts = 0;
            slot.dts = 0;
            slot.occupied = false;
        }
#else
        m_perf.framesReleasedOnReset += m_count;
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
        if (!enabled() || decodedFrame == nullptr)
        {
            return false;
        }
        if (isFull())
        {
            ++m_perf.poolMissFull;
            ++m_perf.fallbackCount;
            return false;
        }
        if (m_fault.failPushAlloc)
        {
            ++m_perf.poolMissAlloc;
            ++m_perf.fallbackCount;
            return false;
        }

        Slot &slot = m_ring[m_tail];
        if (slot.frame == nullptr)
        {
            slot.frame = av_frame_alloc();
            if (slot.frame == nullptr)
            {
                ++m_perf.poolMissAlloc;
                ++m_perf.fallbackCount;
                return false;
            }
        }

        // 零拷贝引用转移：仅转移 AVBufferRef 引用计数，不复制 YUV 像素，失败前不触碰 decodedFrame
        av_frame_unref(slot.frame);
        av_frame_move_ref(slot.frame, decodedFrame);
        slot.pts = pts;
        slot.dts = dts;
        slot.occupied = true;

        m_tail = (m_tail + 1u) % m_ring.size();
        ++m_count;
        ++m_perf.framesPushed;
        return true;
#endif
    }

    const AVFrame *MpegZeroCopyPipeline::peekFront(int64_t *outPts, int64_t *outDts) const
    {
        if (m_count == 0u || m_ring.empty())
        {
            return nullptr;
        }
        const Slot &slot = m_ring[m_head];
        if (!slot.occupied || slot.frame == nullptr)
        {
            return nullptr;
        }
        if (outPts != nullptr)
        {
            *outPts = slot.pts;
        }
        if (outDts != nullptr)
        {
            *outDts = slot.dts;
        }
        return slot.frame;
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
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 ||
            dstStrideBytes < dstWidth * 4 || m_count == 0u)
        {
            return false;
        }

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 与旧路径 convertFrame 保持一致的 SWS_BILINEAR：YUV420P 色度 2x2 上采样逐像素 0 差值
        const int swsFlags = SWS_BILINEAR;

        if (m_fault.failSwsContext)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        if (m_swsCache->ctx == nullptr ||
            m_swsCache->srcW != f->width || m_swsCache->srcH != f->height ||
            m_swsCache->srcFmt != srcFmt ||
            m_swsCache->dstW != dstWidth || m_swsCache->dstH != dstHeight ||
            m_swsCache->dstFmt != AV_PIX_FMT_RGBA || m_swsCache->flags != swsFlags)
        {
            // sws_getCachedContext 在重建时会自动释放旧 ctx；若返回 nullptr，旧 ctx 也已释放，需清元数据
            SwsContext *newCtx = sws_getCachedContext(
                m_swsCache->ctx,
                f->width, f->height, srcFmt,
                dstWidth, dstHeight, AV_PIX_FMT_RGBA,
                swsFlags, nullptr, nullptr, nullptr);
            if (newCtx == nullptr)
            {
                m_swsCache->ctx = nullptr;
                m_swsCache->resetMeta();
                ++m_perf.fallbackCount;
                return false;
            }
            m_swsCache->ctx = newCtx;
            m_swsCache->srcW = f->width;
            m_swsCache->srcH = f->height;
            m_swsCache->srcFmt = srcFmt;
            m_swsCache->dstW = dstWidth;
            m_swsCache->dstH = dstHeight;
            m_swsCache->dstFmt = AV_PIX_FMT_RGBA;
            m_swsCache->flags = swsFlags;
            ++m_perf.swsRebuilds;
        }

        if (m_fault.failSwsScale)
        {
            ++m_perf.fallbackCount;
            return false;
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

        // 原地写入 PS2 固定 Alpha（0x80），与 writeDecodedFrameToGuest 语义一致
        if (fixedAlpha != 0xFFu)
        {
            for (int y = 0; y < dstHeight; ++y)
            {
                uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(dstStrideBytes);
                for (int x = 0; x < dstWidth; ++x)
                {
                    row[x * 4 + 3] = fixedAlpha;
                }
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
        if (m_count == 0u || m_ring.empty())
        {
            return;
        }
#if PS2X_HAS_FFMPEG
        Slot &slot = m_ring[m_head];
        if (slot.frame != nullptr)
        {
            av_frame_unref(slot.frame);
        }
        slot.pts = 0;
        slot.dts = 0;
        slot.occupied = false;
#endif
        m_head = (m_head + 1u) % m_ring.size();
        --m_count;
        ++m_perf.framesPopped;
    }
}
```

### `MPEG.cpp` 函数级完整替换片段（对照 HEAD 精准落点）

=== FILE: ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp ===
```cpp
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
```

```cpp
// ============================================================================
// [补丁块 2/5] 替换 HEAD L57–L424（整个 MpegFfmpegDecoder 类，含 #if/#else 分支）
// ============================================================================
        class MpegFfmpegDecoder
        {
        public:
            MpegFfmpegDecoder() = default;

            ~MpegFfmpegDecoder()
            {
                reset();
            }

            MpegFfmpegDecoder(const MpegFfmpegDecoder &) = delete;
            MpegFfmpegDecoder &operator=(const MpegFfmpegDecoder &) = delete;

            bool feed(const uint8_t *data, size_t size, MpegDecodeSink &sink, int64_t pts90k = -1, int64_t dts90k = -1)
            {
                if (!data || size == 0)
                {
                    return true;
                }

                if (!ensureInitialized())
                {
                    return false;
                }

                static uint32_t s_feedLogCount = 0u;
                const bool shouldLog = (s_feedLogCount < 32u);
                if (shouldLog)
                    ++s_feedLogCount;

                size_t totalParsed = 0u;
                size_t totalPacketsSent = 0u;
                const size_t framesBefore = sink.frameOrder ? sink.frameOrder->size() : 0u;

                const uint8_t *cursor = data;
                size_t remaining = size;
                int64_t parserPts = pts90k >= 0 ? pts90k : AV_NOPTS_VALUE;
                int64_t parserDts = dts90k >= 0 ? dts90k : AV_NOPTS_VALUE;
                while (remaining > 0)
                {
                    uint8_t *packetData = nullptr;
                    int packetSize = 0;
                    const int chunk = static_cast<int>(std::min<size_t>(
                        remaining, static_cast<size_t>(std::numeric_limits<int>::max())));
                    const int used = av_parser_parse2(
                        m_parser,
                        m_codecCtx,
                        &packetData,
                        &packetSize,
                        cursor,
                        chunk,
                        parserPts,
                        parserDts,
                        0);
                    if (used < 0)
                    {
                        std::cerr << "[MPEG] parser failed: " << ffmpegErrorString(used) << std::endl;
                        return false;
                    }
                    if (used == 0 && packetSize == 0)
                    {
                        break;
                    }

                    totalParsed += static_cast<size_t>(used);
                    cursor += used;
                    remaining -= static_cast<size_t>(used);

                    if (used > 0)
                    {
                        parserPts = AV_NOPTS_VALUE;
                        parserDts = AV_NOPTS_VALUE;
                    }

                    if (packetSize > 0)
                    {
                        ++totalPacketsSent;
                        if (!sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                        {
                            return false;
                        }
                    }
                }

                if (shouldLog && sink.frameOrder)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:feed] inSize=" << size
                                  << " parsed=" << totalParsed
                                  << " packets=" << totalPacketsSent
                                  << " newFrames=" << (sink.frameOrder->size() - framesBefore)
                                  << " totalFrames=" << sink.frameOrder->size()
                                  << std::endl;
                    });
                }

                return true;
            }

            bool flush(MpegDecodeSink &sink)
            {
                if (!m_initialized || m_drained)
                {
                    return true;
                }
                // 运行期缺库守卫：防止外部热拔或测试注入缺库后误触 FFmpeg 符号
                if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
                {
                    m_drained = true;
                    return false;
                }

                if (m_parser)
                {
                    uint8_t *packetData = nullptr;
                    int packetSize = 0;
                    const int used = av_parser_parse2(
                        m_parser,
                        m_codecCtx,
                        &packetData,
                        &packetSize,
                        nullptr,
                        0,
                        AV_NOPTS_VALUE,
                        AV_NOPTS_VALUE,
                        0);
                    (void)used;
                    if (packetSize > 0 && !sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                    {
                        return false;
                    }
                }

                const int sendRet = avcodec_send_packet(m_codecCtx, nullptr);
                if (sendRet < 0 && sendRet != AVERROR_EOF)
                {
                    std::cerr << "[MPEG] decoder flush failed: " << ffmpegErrorString(sendRet) << std::endl;
                    return false;
                }

                const bool ok = receiveFrames(sink);
                m_drained = true;
                return ok;
            }

            void reset()
            {
                if (m_swsCtx)
                {
                    sws_freeContext(m_swsCtx);
                    m_swsCtx = nullptr;
                }
                if (m_frame)
                {
                    av_frame_free(&m_frame);
                }
                if (m_packet)
                {
                    av_packet_free(&m_packet);
                }
                if (m_codecCtx)
                {
                    avcodec_free_context(&m_codecCtx);
                }
                if (m_parser)
                {
                    av_parser_close(m_parser);
                    m_parser = nullptr;
                }

                m_swsWidth = 0;
                m_swsHeight = 0;
                m_swsFormat = AV_PIX_FMT_NONE;
                m_initialized = false;
                m_drained = false;
            }

        private:
            bool ensureInitialized()
            {
                if (m_initialized)
                {
                    return true;
                }
                // 运行期 DLL 探针守卫：缺 avcodec/avutil/swscale 时安全降级，不触发崩溃
                if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
                {
                    static bool s_warnedMissingDll = false;
                    if (!s_warnedMissingDll)
                    {
                        std::cerr << "[MPEG] FFmpeg core video DLLs unavailable; MPEG decode degraded." << std::endl;
                        s_warnedMissingDll = true;
                    }
                    return false;
                }

                configureFfmpegLogLevel();

                const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
                if (!codec)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-2 decoder not found." << std::endl;
                    return false;
                }

                m_parser = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
                if (!m_parser)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-video parser not found." << std::endl;
                    return false;
                }

                m_codecCtx = avcodec_alloc_context3(codec);
                m_frame = av_frame_alloc();
                m_packet = av_packet_alloc();
                if (!m_codecCtx || !m_frame || !m_packet)
                {
                    std::cerr << "[MPEG] failed to allocate FFmpeg decoder state." << std::endl;
                    reset();
                    return false;
                }

                m_codecCtx->thread_count = 1;
                m_codecCtx->pkt_timebase = AVRational{1, 90000};
                m_codecCtx->skip_frame = AVDISCARD_DEFAULT;
                m_codecCtx->err_recognition = 0;
                const int ret = avcodec_open2(m_codecCtx, codec, nullptr);
                if (ret < 0)
                {
                    std::cerr << "[MPEG] failed to open MPEG decoder: " << ffmpegErrorString(ret) << std::endl;
                    reset();
                    return false;
                }

                m_initialized = true;
                m_drained = false;
                return true;
            }

            bool sendPacket(const uint8_t *data,
                            size_t size,
                            MpegDecodeSink &sink,
                            int64_t pts = AV_NOPTS_VALUE,
                            int64_t dts = AV_NOPTS_VALUE)
            {
                if (!data || size == 0)
                {
                    return true;
                }

                av_packet_unref(m_packet);
                const int allocRet = av_new_packet(m_packet, static_cast<int>(size));
                if (allocRet < 0)
                {
                    std::cerr << "[MPEG] failed to allocate packet: " << ffmpegErrorString(allocRet) << std::endl;
                    return false;
                }
                std::memcpy(m_packet->data, data, size);
                m_packet->pts = pts;
                m_packet->dts = dts;

                int ret = avcodec_send_packet(m_codecCtx, m_packet);
                if (ret == AVERROR(EAGAIN))
                {
                    if (!receiveFrames(sink))
                    {
                        av_packet_unref(m_packet);
                        return false;
                    }
                    ret = avcodec_send_packet(m_codecCtx, m_packet);
                }
                av_packet_unref(m_packet);
                if (ret < 0 && ret != AVERROR(EAGAIN))
                {
                    static uint32_t s_rejectedPacketLogCount = 0u;
                    if (s_rejectedPacketLogCount < 32u)
                    {
                        std::cerr << "[MPEG] decoder rejected packet, dropping: "
                                  << ffmpegErrorString(ret) << std::endl;
                        ++s_rejectedPacketLogCount;
                    }
                    return true;
                }

                return receiveFrames(sink);
            }

            bool receiveFrames(MpegDecodeSink &sink)
            {
                while (true)
                {
                    const int ret = avcodec_receive_frame(m_codecCtx, m_frame);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    {
                        return true;
                    }
                    if (ret < 0)
                    {
                        static uint32_t s_receiveErrorLogCount = 0u;
                        if (s_receiveErrorLogCount < 32u)
                        {
                            std::cerr << "[MPEG] decoder receive failed, dropping: "
                                      << ffmpegErrorString(ret) << std::endl;
                            ++s_receiveErrorLogCount;
                        }
                        return true;
                    }

                    const int width = m_frame->width;
                    const int height = m_frame->height;
                    const int repeatPict = std::max(0, m_frame->repeat_pict);
                    const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                               ? m_frame->best_effort_timestamp
                                               : -1;
                    const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE
                                               ? m_frame->pkt_dts
                                               : -1;
                    const auto srcFmt = static_cast<AVPixelFormat>(m_frame->format);

                    // avcodec_receive_frame 已按显示序输出；优先零拷贝移入帧池，
                    // 池关闭/满/分配失败/非 YUV420P 时 m_frame 未被移走，立即精确回退旧路径。
                    const bool zeroCopyEligible =
                        sink.zeroCopyPool != nullptr &&
                        sink.zeroCopyPool->enabled() &&
                        width > 0 && height > 0 &&
                        (srcFmt == AV_PIX_FMT_YUV420P || srcFmt == AV_PIX_FMT_YUVJ420P);

                    if (zeroCopyEligible && sink.zeroCopyPool->pushDecodedFrame(m_frame, pts90k, dts90k))
                    {
                        sink.frameOrder->push_back(MpegFrameOrderEntry{true, width, height, repeatPict, pts90k});
                        if (sink.perf)
                        {
                            ++sink.perf->queuedZeroCopy;
                        }
                        av_frame_unref(m_frame);
                        continue;
                    }

                    if (!convertFrame(*sink.legacyFrames))
                    {
                        av_frame_unref(m_frame);
                        return false;
                    }
                    sink.frameOrder->push_back(MpegFrameOrderEntry{false, width, height, repeatPict, pts90k});
                    if (sink.perf)
                    {
                        ++sink.perf->queuedLegacyFallback;
                    }
                    av_frame_unref(m_frame);
                }
            }

            bool convertFrame(std::deque<MpegDecodedFrame> &frames)
            {
                const int width = m_frame->width;
                const int height = m_frame->height;
                const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
                if (width <= 0 || height <= 0 || srcFormat == AV_PIX_FMT_NONE)
                {
                    return false;
                }

                if (!m_swsCtx ||
                    m_swsWidth != width ||
                    m_swsHeight != height ||
                    m_swsFormat != srcFormat)
                {
                    if (m_swsCtx)
                    {
                        sws_freeContext(m_swsCtx);
                        m_swsCtx = nullptr;
                    }
                    m_swsCtx = sws_getContext(
                        width,
                        height,
                        srcFormat,
                        width,
                        height,
                        AV_PIX_FMT_RGBA,
                        SWS_BILINEAR,
                        nullptr,
                        nullptr,
                        nullptr);
                    if (!m_swsCtx)
                    {
                        std::cerr << "[MPEG] failed to create FFmpeg scaler." << std::endl;
                        return false;
                    }
                    m_swsWidth = width;
                    m_swsHeight = height;
                    m_swsFormat = srcFormat;
                }

                MpegDecodedFrame decoded;
                decoded.width = width;
                decoded.height = height;
                decoded.repeatPict = std::max(0, m_frame->repeat_pict);
                decoded.pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                     ? m_frame->best_effort_timestamp
                                     : -1;
                decoded.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

                uint8_t *dstData[4] = {decoded.rgba.data(), nullptr, nullptr, nullptr};
                int dstLinesize[4] = {width * 4, 0, 0, 0};
                const int scaledRows = sws_scale(
                    m_swsCtx,
                    m_frame->data,
                    m_frame->linesize,
                    0,
                    height,
                    dstData,
                    dstLinesize);
                if (scaledRows <= 0)
                {
                    std::cerr << "[MPEG] FFmpeg scaler produced no rows." << std::endl;
                    return false;
                }

                frames.push_back(std::move(decoded));
                return true;
            }

            AVCodecParserContext *m_parser = nullptr;
            AVCodecContext *m_codecCtx = nullptr;
            AVFrame *m_frame = nullptr;
            AVPacket *m_packet = nullptr;
            SwsContext *m_swsCtx = nullptr;
            int m_swsWidth = 0;
            int m_swsHeight = 0;
            AVPixelFormat m_swsFormat = AV_PIX_FMT_NONE;
            bool m_initialized = false;
            bool m_drained = false;
        };
#else
        class MpegFfmpegDecoder
        {
        public:
            bool feed(const uint8_t *, size_t, MpegDecodeSink &, int64_t = -1, int64_t = -1)
            {
                static bool s_warnedNoFfmpeg = false;
                if (!s_warnedNoFfmpeg)
                {
                    std::cerr << "[MPEG] runtime built without FFmpeg; MPEG video decode is disabled." << std::endl;
                    s_warnedNoFfmpeg = true;
                }
                return false;
            }

            bool flush(MpegDecodeSink &)
            {
                return true;
            }

            void reset() {}
        };
#endif
```

```cpp
// ============================================================================
// [补丁块 3/5] 替换 HEAD L436–L463（MpegPlaybackState）
// ============================================================================
        struct MpegPlaybackState
        {
            uint32_t picturesServed = 0u;
            uint32_t width = 320u;
            uint32_t height = 240u;
            uint32_t decodeMode = 0u;
            uint32_t imageBufferAddr = 0u;
            bool sawInput = false;
            bool sawSequenceEnd = false;
            bool streamEnded = false;
            bool decoderFailed = false;
            uint64_t cdStreamGeneration = 0u;
            bool waitingForVideoSequenceHeader = true;
            std::vector<uint8_t> videoSequenceSyncBuffer;
            std::vector<uint8_t> pssBuffer;
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::deque<MpegFrameOrderEntry> frameOrder;
            // unique_ptr 包装不可移动的帧池：保持 MpegPlaybackState 可移动，且默认关闭时零预分配
            std::unique_ptr<ps2x::MpegZeroCopyPipeline> zeroCopyPool;
            std::vector<uint8_t> rgbaScratch;
            std::vector<uint8_t> abRefScratch;
            MpegPerfCounters perf;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
            bool hasFrameRateExtension = false;
            std::vector<uint8_t> videoTimingScanBuffer;
            uint64_t pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            uint64_t nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
            uint64_t presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
            int64_t firstPresentedPts90k = -1;
            uint64_t ptsPresentationBaseTickQ32 = 0u;

            ps2x::MpegZeroCopyPipeline *ensureZeroCopyPool()
            {
                if (!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy)
                {
                    return nullptr;
                }
                if (!zeroCopyPool)
                {
                    zeroCopyPool = std::make_unique<ps2x::MpegZeroCopyPipeline>();
                }
                return zeroCopyPool.get();
            }

            MpegDecodeSink makeSink()
            {
                return MpegDecodeSink{&decodedFrames, &frameOrder, ensureZeroCopyPool(), &perf};
            }

            size_t queuedPictureCount() const noexcept
            {
                return frameOrder.size();
            }

            bool hasQueuedPictures() const noexcept
            {
                return !frameOrder.empty();
            }

            void clearDecodedQueues()
            {
                if (zeroCopyPool)
                {
                    zeroCopyPool->resetQueue();
                }
                decodedFrames.clear();
                frameOrder.clear();
            }
        };
```

```cpp
// ============================================================================
// [补丁块 4/5] 替换 HEAD L604–L670（时钟计算）、L854–L946（flush/feedES）、
//              L1134–L1150（背压）、L1353–L1403（写回 RDRAM）
// ============================================================================
        uint64_t decodedFrameIntervalQ32(const MpegPlaybackState &playback,
                                         const MpegFrameOrderEntry &frame)
        {
            const uint64_t base = playback.pictureIntervalQ32 != 0u
                                      ? playback.pictureIntervalQ32
                                      : kDefaultPictureIntervalQ32;
            const uint64_t fields = static_cast<uint64_t>(2 + std::max(0, frame.repeatPict));
            return std::max(kPictureClockOne, (base * fields + 1u) / 2u);
        }

        // （mpegPtsDelta90k、mpegPtsDeltaToVSyncQ32 保持 HEAD 原样不动）

        uint64_t presentationTickForFrame(MpegPlaybackState &playback, const MpegFrameOrderEntry &frame, uint64_t currentTickQ32)
        {
            if (frame.pts90k < 0)
            {
                if (playback.nextPictureTickQ32 == std::numeric_limits<uint64_t>::max())
                {
                    playback.nextPictureTickQ32 = currentTickQ32;
                }
                return playback.nextPictureTickQ32;
            }

            if (playback.firstPresentedPts90k < 0)
            {
                playback.firstPresentedPts90k = frame.pts90k;
                playback.ptsPresentationBaseTickQ32 = currentTickQ32;
                return currentTickQ32;
            }

            const int64_t delta = mpegPtsDelta90k(playback.firstPresentedPts90k, frame.pts90k);
            if (delta >= 0)
            {
                return playback.ptsPresentationBaseTickQ32 + mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(delta));
            }

            const uint64_t backwards = mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(-delta));
            return playback.ptsPresentationBaseTickQ32 > backwards
                       ? playback.ptsPresentationBaseTickQ32 - backwards
                       : 0u;
        }

        void flushDecoderIfEnded(MpegPlaybackState &playback)
        {
            if (playback.streamEnded && playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
        }

        void feedElementaryStream(MpegPlaybackState &playback, const uint8_t *data, size_t size, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return;
            }

            const uint32_t feedEsIdx = g_mpeg_stub_state.feedEsTraceCount++;
            if (feedEsIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    char hexBuf[16] = {};
                    for (size_t i = 0; i < std::min<size_t>(4u, size); ++i)
                    {
                        ::snprintf(hexBuf + i * 2, 3, "%02x", data[i]);
                    }
                    std::cerr << "[MPEG:feedES] #" << feedEsIdx
                              << " size=" << size
                              << " first4=" << hexBuf
                              << " decoderFailed=" << playback.decoderFailed
                              << " waitSeq=" << playback.waitingForVideoSequenceHeader
                              << std::endl;
                });
            }

            playback.sawInput = true;
            updateMpegPictureTiming(playback, data, size);
            if (playback.waitingForVideoSequenceHeader)
            {
                playback.videoSequenceSyncBuffer.insert(
                    playback.videoSequenceSyncBuffer.end(),
                    data,
                    data + size);

                constexpr size_t kMaxVideoSequenceSyncBytes = 2u * 1024u * 1024u;
                if (playback.videoSequenceSyncBuffer.size() > kMaxVideoSequenceSyncBytes)
                {
                    const size_t keepFrom = playback.videoSequenceSyncBuffer.size() - 3u;
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(keepFrom));
                }

                const size_t sequenceHeader = findMpegSequenceHeader(
                    playback.videoSequenceSyncBuffer.data(),
                    playback.videoSequenceSyncBuffer.size());
                if (sequenceHeader == kStartCodeNotFound)
                {
                    return;
                }

                if (sequenceHeader != 0u)
                {
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(sequenceHeader));
                }

                data = playback.videoSequenceSyncBuffer.data();
                size = playback.videoSequenceSyncBuffer.size();
                if (playback.pictureIntervalQ32 == 0u)
                {
                    playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
                }
                playback.nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.firstPresentedPts90k = -1;
                playback.ptsPresentationBaseTickQ32 = 0u;
                playback.waitingForVideoSequenceHeader = false;
                playback.decoderFailed = false;
                playback.decoder.reset();
                playback.clearDecodedQueues();
            }

            if (containsMpegSequenceEnd(data, size))
            {
                playback.sawSequenceEnd = true;
                playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            }

            if (!playback.decoder)
            {
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();
            }

            MpegDecodeSink sink = playback.makeSink();
            if (!playback.decoder->feed(data, size, sink, pts90k, dts90k))
            {
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }

            playback.videoSequenceSyncBuffer.clear();
            flushDecoderIfEnded(playback);
        }

        bool mpegDemuxBackpressured(MpegPlaybackState &playback)
        {
            if (g_mpeg_stub_state.currentCdStreamEofSeen)
            {
                return false;
            }
            // 帧池满即返回 0 字节背压，将 UMA 内存峰值锁在 poolCap 个 YUV 槽 + 1 个复用 RGBA 缓冲内
            const bool poolFull = playback.zeroCopyPool &&
                                  playback.zeroCopyPool->enabled() &&
                                  playback.zeroCopyPool->isFull();
            const bool hit = poolFull || playback.queuedPictureCount() >= kMaxDecodedPicturesAhead;
            if (hit)
            {
                ++playback.perf.backpressureHits;
            }
            return hit;
        }

        void writeRgbaBufferToGuest(uint8_t *rdram, uint32_t destAddr, const uint8_t *rgba, uint32_t width, uint32_t height)
        {
            if (!rdram || destAddr == 0u || !rgba || width == 0u || height == 0u)
            {
                return;
            }

            const uint32_t outWidth = align16(width);
            const uint32_t outHeight = align16(height);
            const uint32_t macroblockColumns = outWidth / 16u;

            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset =
                    static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }

                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        const uint32_t srcX = mbx * 16u + x;
                        if (srcX < width && y < height)
                        {
                            const uint8_t *src = rgba +
                                                 (static_cast<size_t>(y) * static_cast<size_t>(width) + srcX) * 4u;
                            dst[x * 4u + 0u] = src[0u];
                            dst[x * 4u + 1u] = src[1u];
                            dst[x * 4u + 2u] = src[2u];
                            dst[x * 4u + 3u] = 0x80u;
                        }
                        else
                        {
                            dst[x * 4u + 0u] = 0u;
                            dst[x * 4u + 1u] = 0u;
                            dst[x * 4u + 2u] = 0u;
                            dst[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
            }
        }

        void writeDecodedFrameToGuest(uint8_t *rdram, uint32_t destAddr, const MpegDecodedFrame &frame)
        {
            if (frame.rgba.empty() || frame.width <= 0 || frame.height <= 0)
            {
                return;
            }
            writeRgbaBufferToGuest(
                rdram,
                destAddr,
                frame.rgba.data(),
                static_cast<uint32_t>(frame.width),
                static_cast<uint32_t>(frame.height));
        }
```

```cpp
// ============================================================================
// [补丁块 5/5] 替换 HEAD 对应公开 stub 函数（保留 sceMpegGetPictureRAW8/xy 原样 TODO_NAMED）
// ============================================================================
    void enqueueMpegDecodedFrameForTesting(uint32_t mpegAddr)
    {
        constexpr int kTestFrameWidth = 16;
        constexpr int kTestFrameHeight = 16;

        MpegDecodedFrame frame;
        frame.width = kTestFrameWidth;
        frame.height = kTestFrameHeight;
        frame.rgba.resize(static_cast<size_t>(kTestFrameWidth * kTestFrameHeight * 4), 0x80u);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        playback.sawInput = true;
        playback.decodedFrames.push_back(std::move(frame));
        playback.frameOrder.push_back(MpegFrameOrderEntry{false, kTestFrameWidth, kTestFrameHeight, 0, -1});
    }

    void sceMpegFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.queuedPictureCount();
            if (playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
            wakePictureWaiter = playback.queuedPictureCount() != framesBefore ||
                                playback.streamEnded ||
                                playback.decoderFailed;
        }
        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegAddBs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);

        size_t copied = 0u;
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.queuedPictureCount();
            while (copied < byteCount)
            {
                const uint32_t curAddr = dataAddr + static_cast<uint32_t>(copied);
                const uint32_t offset = curAddr & PS2_RAM_MASK;
                const size_t chunk = std::min<size_t>(static_cast<size_t>(byteCount) - copied, PS2_RAM_SIZE - offset);
                const uint8_t *src = getConstMemPtr(rdram, curAddr);
                if (!src || chunk == 0u)
                {
                    break;
                }
                feedElementaryStream(playback, src, chunk);
                copied += chunk;
            }
            wakePictureWaiter = playback.queuedPictureCount() != framesBefore || playback.streamEnded || playback.decoderFailed;
        }

        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, static_cast<int32_t>(copied));
    }

    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr); it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                it->second.clearDecodedQueues();
            }
        }
        static const uint32_t kRefGlobalAddrs[] = {
            0x171800u, 0x17180Cu, 0x171818u, 0x171804u, 0x171810u, 0x17181Cu};
        for (uint32_t addr : kRefGlobalAddrs)
        {
            uint8_t *p = getMemPtr(rdram, addr);
            if (!p)
                continue;
            uint32_t ptr = *reinterpret_cast<uint32_t *>(p);
            if (ptr != 0u)
            {
                uint8_t *q = getMemPtr(rdram, ptr + 0x28u);
                if (q)
                    *reinterpret_cast<uint32_t *>(q) = 0u;
            }
        }
        setReturnU32(ctx, 1u);
    }

    void sceMpegDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;

        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr); it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                it->second.clearDecodedQueues();
                maybeEmitMpegPerfLog(mpegAddr, it->second.zeroCopyPool.get(), it->second.perf, true);
            }
            g_mpeg_stub_state.callbacksByMpeg.erase(mpegAddr);
            g_mpeg_stub_state.playbackByMpeg.erase(mpegAddr);
        }
        runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_WAIT_DELETE);
        setReturnU32(ctx, 0u);
    }

    void sceMpegDemuxPss(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);

        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u;
        size_t decodedBefore = 0u;
        size_t decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false;
        bool backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.queuedPictureCount();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestBytes(mpegAddr, playback, rdram, dataAddr, byteCount, callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.queuedPictureCount();
            traceIdx = g_mpeg_stub_state.demuxPssTraceCount++;
        }

        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPss:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr << std::dec << " decoded=" << decodedCount << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
            {
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
            }
        }

        if (traceIdx < 32u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPss] mpeg=0x" << std::hex << mpegAddr
                          << " data=0x" << dataAddr << std::dec
                          << " bytes=" << byteCount
                          << " consumed=" << consumed
                          << " decoded=" << decodedCount
                          << " callbacks=" << callbackEvents.size()
                          << std::endl;
            });
        }

        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegDemuxPssRing(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static std::atomic<uint32_t> s_demuxRingEntryCount{0u};
        const uint32_t entryIdx = s_demuxRingEntryCount.fetch_add(1u, std::memory_order_relaxed);
        if (entryIdx < 4u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPssRing:ENTER] call #" << entryIdx
                          << " pc=0x" << std::hex << ctx->pc
                          << " ra=0x" << getRegU32(ctx, 31)
                          << std::dec << std::endl;
            });
        }

        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t availableBytes = getRegU32(ctx, 6);
        const uint32_t ringBaseAddr = getRegU32(ctx, 7);
        const uint32_t ringSize = readAbiArg4(rdram, ctx);

        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u;
        size_t decodedBefore = 0u;
        size_t decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false;
        bool backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.queuedPictureCount();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestRingBytes(
                    mpegAddr,
                    playback,
                    rdram,
                    dataAddr,
                    availableBytes,
                    ringBaseAddr,
                    ringSize,
                    callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.queuedPictureCount();
            traceIdx = g_mpeg_stub_state.demuxRingTraceCount++;
        }

        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPssRing:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr
                              << std::dec << " decoded=" << decodedCount
                              << " avail=" << availableBytes << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
            {
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
            }
        }

        if (traceIdx < 32u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPssRing] mpeg=0x" << std::hex << mpegAddr
                          << " data=0x" << dataAddr
                          << " ring=0x" << ringBaseAddr << std::dec
                          << " avail=" << availableBytes
                          << " consumed=" << consumed
                          << " decoded=" << decodedCount
                          << " callbacks=" << callbackEvents.size()
                          << std::endl;
            });
        }

        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        uint32_t width = kStubMovieWidth;
        uint32_t height = kStubMovieHeight;
        uint32_t frameCount = 0u;
        bool haveFrame = false;
        bool convertedFromPool = false;
        MpegDecodedFrame legacyFrame;
        std::vector<uint8_t> poolRgbaOut;
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (!playback.hasQueuedPictures() &&
                !g_mpeg_stub_state.currentCdStreamEofSeen &&
                !playback.streamEnded &&
                !playback.decoderFailed)
            {
                if (g_mpeg_stub_state.getPictureWaitTraceCount < 32u)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:GetPicture] waiting for frames, mpeg=0x" << std::hex << mpegAddr
                                  << std::dec << " ended=" << playback.streamEnded
                                  << " failed=" << playback.decoderFailed
                                  << " sawInput=" << playback.sawInput << std::endl;
                    });
                    ++g_mpeg_stub_state.getPictureWaitTraceCount;
                }
                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,
                    [rdram, runtime](R5900Context &resumeContext)
                    {
                        if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                        {
                            return;
                        }
                        sceMpegGetPicture(rdram, &resumeContext, runtime);
                    });
                return;
            }

            if (playback.hasQueuedPictures())
            {
                const uint64_t currentTick = runtime->eeScheduler().currentVSyncTick();
                const uint64_t currentTickQ32 = currentTick << 32u;
                const MpegFrameOrderEntry &nextFrame = playback.frameOrder.front();
                const uint64_t frameIntervalQ32 = decodedFrameIntervalQ32(playback, nextFrame);
                uint64_t presentationTargetQ32 = presentationTickForFrame(playback, nextFrame, currentTickQ32);

                if (currentTickQ32 > presentationTargetQ32 && currentTickQ32 - presentationTargetQ32 >= frameIntervalQ32)
                {
                    const uint64_t correction = currentTickQ32 - presentationTargetQ32;
                    presentationTargetQ32 = currentTickQ32;
                    if (nextFrame.pts90k >= 0 && playback.firstPresentedPts90k >= 0)
                    {
                        playback.ptsPresentationBaseTickQ32 += correction;
                    }
                    playback.nextPictureTickQ32 = currentTickQ32;
                }

                if (currentTickQ32 < presentationTargetQ32)
                {
                    const uint64_t eligibleTick = (presentationTargetQ32 + kPictureClockOne - 1u) >> 32u;
                    lock.unlock();
                    runtime->eeScheduler().waitVSync(
                        eligibleTick - 1u,
                        -1,
                        [rdram, runtime](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                            {
                                return;
                            }
                            sceMpegGetPicture(rdram, &resumeContext, runtime);
                        });
                    return;
                }

                const MpegFrameOrderEntry meta = playback.frameOrder.front();
                playback.frameOrder.pop_front();

                if (meta.fromZeroCopyPool && playback.zeroCopyPool)
                {
                    const size_t needBytes = static_cast<size_t>(meta.width) * static_cast<size_t>(meta.height) * 4u;
                    playback.rgbaScratch.resize(needBytes);
                    bool ok = playback.zeroCopyPool->convertFrontToRgba32(
                        playback.rgbaScratch.data(),
                        meta.width * 4,
                        meta.width,
                        meta.height,
                        0x80u);
#if PS2X_HAS_FFMPEG
                    const AVFrame *frontAv = playback.zeroCopyPool->peekFront();
                    if (!ok)
                    {
                        // 池 sws 失败时直接拿队首 AVFrame 走旧路径兜底，绝不丢帧
                        ++playback.perf.convertFallbackFrames;
                        ok = fallbackConvertAvFrameToRgba(frontAv, playback.rgbaScratch, 0x80u);
                    }
                    else if (ps2x::getFfmpegRuntimeConfig().mpegAbVerify)
                    {
                        verifyMpegRgbaAb(mpegAddr, playback.picturesServed, frontAv,
                                         playback.rgbaScratch, playback.abRefScratch, playback.perf);
                    }
#endif
                    // 无论成功或失败均立刻 popFront 释放 AVBufferRef，防止槽位泄漏与 frameOrder 错位
                    playback.zeroCopyPool->popFront();
                    if (ok)
                    {
                        std::swap(poolRgbaOut, playback.rgbaScratch);
                        convertedFromPool = true;
                        haveFrame = true;
                    }
                }
                else if (!playback.decodedFrames.empty())
                {
                    legacyFrame = std::move(playback.decodedFrames.front());
                    playback.decodedFrames.pop_front();
                    haveFrame = true;
                }

                playback.width = static_cast<uint32_t>(meta.width);
                playback.height = static_cast<uint32_t>(meta.height);
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
                playback.picturesServed += 1u;
                playback.nextPictureTickQ32 = presentationTargetQ32 + frameIntervalQ32;
                playback.presentationEndTickQ32 = playback.nextPictureTickQ32;
                if (g_mpeg_stub_state.pictureTraceCount < 32u)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:GetPicture:FRAME] mpeg=0x" << std::hex << mpegAddr
                                  << std::dec << " generation=" << g_mpeg_stub_state.cdStreamGeneration
                                  << " frame=" << frameCount
                                  << " queued=" << playback.queuedPictureCount()
                                  << " size=" << width << "x" << height
                                  << " fromPool=" << (convertedFromPool ? 1 : 0) << std::endl;
                    });
                    ++g_mpeg_stub_state.pictureTraceCount;
                }
            }
            else
            {
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
            }
        }

        mpegGuestWrite32(rdram, mpegAddr + 0x00u, width);
        mpegGuestWrite32(rdram, mpegAddr + 0x04u, height);
        mpegGuestWrite32(rdram, mpegAddr + 0x08u, frameCount);

        if (uint8_t *base = getMemPtr(rdram, mpegAddr))
        {
            const uint32_t iVar1 = *reinterpret_cast<uint32_t *>(base + 0x40);
            if (uint8_t *inner = getMemPtr(rdram, iVar1))
            {
                *reinterpret_cast<uint32_t *>(inner + 0xb0) = 1;
                *reinterpret_cast<uint32_t *>(inner + 0xd8) = (getRegU32(ctx, 5) & 0x0FFFFFFFu) | 0x20000000u;
                *reinterpret_cast<uint32_t *>(inner + 0xe4) = getRegU32(ctx, 6);
                *reinterpret_cast<uint32_t *>(inner + 0xdc) = 0;
                *reinterpret_cast<uint32_t *>(inner + 0xe0) = 0;
            }
        }

        const auto t0 = std::chrono::steady_clock::now();
        if (haveFrame)
        {
            if (convertedFromPool)
            {
                writeRgbaBufferToGuest(rdram, imageAddr, poolRgbaOut.data(), width, height);
            }
            else
            {
                writeDecodedFrameToGuest(rdram, imageAddr, legacyFrame);
            }
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }
        const uint64_t uploadUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());

        if (haveFrame)
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            // 使用 find 避免并发 sceMpegDelete 后重新插入僵尸 playback 项
            if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr); it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                MpegPlaybackState &playback = it->second;
                if (convertedFromPool && playback.rgbaScratch.capacity() < poolRgbaOut.capacity())
                {
                    std::swap(playback.rgbaScratch, poolRgbaOut);
                }
                ++playback.perf.guestUploadFrames;
                playback.perf.guestUploadTotalUs += uploadUs;
                maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool.get(), playback.perf, false);
            }
        }

        setReturnS32(ctx, 0);
    }

    // sceMpegGetPictureRAW8 与 sceMpegGetPictureRAW8xy 保持 HEAD 原样 TODO_NAMED，不作改动

    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        const bool producerEnded =
            g_mpeg_stub_state.currentCdStreamEofSeen &&
            playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration;
        const bool ended = producerEnded &&
                           (playback.streamEnded || (playback.decoderFailed && playback.sawInput));
        const uint64_t presentationEnd = playback.presentationEndTickQ32;
        const uint64_t currentTickQ32 = runtime != nullptr
                                            ? (runtime->eeScheduler().currentVSyncTick() << 32u)
                                            : std::numeric_limits<uint64_t>::max();
        const bool presentationComplete =
            presentationEnd == std::numeric_limits<uint64_t>::max() ||
            currentTickQ32 >= presentationEnd;

        if (g_mpeg_stub_state.isEndTraceCount < 16u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:IsEnd] mpeg=0x" << std::hex << mpegAddr << std::dec
                          << " ended=" << ended
                          << " producerEof=" << producerEnded
                          << " seqEnd=" << playback.sawSequenceEnd
                          << " streamEnded=" << playback.streamEnded
                          << " presentationComplete=" << presentationComplete
                          << " frames=" << playback.queuedPictureCount()
                          << " sawInput=" << playback.sawInput << std::endl;
            });
            ++g_mpeg_stub_state.isEndTraceCount;
        }

        setReturnS32(ctx, (ended && !playback.hasQueuedPictures() && presentationComplete) ? 1 : 0);
    }

    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        const MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        setReturnS32(ctx, playback.hasQueuedPictures() ? 0 : 1);
    }

    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t param_1 = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(param_1);
            playback.clearDecodedQueues();
            maybeEmitMpegPerfLog(param_1, playback.zeroCopyPool.get(), playback.perf, true);
            MpegPlaybackState resetState = makeFreshPlaybackStatePreservingConfig(playback);
            if (playback.streamEnded || playback.decoderFailed)
            {
                resetState.sawInput = true;
                resetState.streamEnded = true;
                resetState.cdStreamGeneration = playback.cdStreamGeneration;
            }
            playback = std::move(resetState);
        }
        uint8_t *base = getMemPtr(rdram, param_1);
        if (!base)
        {
            return;
        }
        uint32_t inner = *reinterpret_cast<uint32_t *>(base + 0x40);
        if (inner == 0u)
            return;
        mpegGuestWrite32(rdram, param_1 + 0x00u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x04u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08u, 0u);
        mpegGuestWrite32(rdram, inner + 0x00, 0u);
        mpegGuestWrite32(rdram, inner + 0x04, 0u);
        mpegGuestWrite32(rdram, inner + 0x08, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08, 0u);
        mpegGuestWrite32(rdram, inner + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, inner + 0xAC, 0u);
        mpegGuestWrite32(rdram, 0x171904u, 0u);
    }
```

---

## 3. 帧生命周期与引用配对

- **`AVPacket` 配对**：`sendPacket` 每次调用先 `av_packet_unref(m_packet)` -> `av_new_packet` -> `avcodec_send_packet`，无论 `EAGAIN` 重试成功与否，函数退出前必调 `av_packet_unref(m_packet)`；析构/`reset()` 调 `av_packet_free(&m_packet)`。
- **`AVFrame` 零拷贝接管与自定义 free 回调配对**：
  1. `avcodec_receive_frame(m_codecCtx, m_frame)` 从解码器内部缓冲池拿到带 `AVBufferRef` 的 YUV 帧（其内部 free 回调由 FFmpeg `avcodec_default_get_buffer2` 绑定，用于在引用计数归零时归还至解码器帧池）。
  2. `pushDecodedFrame` 先对目标槽位执行 `av_frame_unref(slot.frame)`，再执行 `av_frame_move_ref(slot.frame, m_frame)`，将 `AVBufferRef` 所有权 O(1) 转移至槽位，不拷贝 YUV 平面；随后 `receiveFrames` 调用 `av_frame_unref(m_frame)`（对已移空的 `m_frame` 为安全空操作）。
  3. 若 `pushDecodedFrame` 返回 `false`（关闭/满/分配失败/故障注入），`m_frame` 未被移动，直接进入 `convertFrame(*sink.legacyFrames)`，转换完后 `av_frame_unref(m_frame)` 归还引用。
  4. 消费点 `sceMpegGetPicture` 完成 `convertFrontToRgba32`（及可选兜底/AB 校验）后无条件调用 `popFront()` -> `av_frame_unref(slot.frame)`，触发 `AVBufferRef` 引用计数减 1 并在归零时回调 FFmpeg 内部释放函数。
  5. `sceMpegReset` / `sceMpegClearRefBuff` / `sceMpegDelete` / 序列头重同步均调用 `clearDecodedQueues()` -> `resetQueue()`，遍历所有槽位执行 `av_frame_unref` 并记录 `framesReleasedOnReset`；`~MpegZeroCopyPipeline()` 调用 `av_frame_free(&slot.frame)` 销毁壳体。
- **RGBA 输出缓冲复用**：`MpegPlaybackState::rgbaScratch` 在锁内接收 `convertFrontToRgba32` 输出，随后 `std::swap(poolRgbaOut, playback.rgbaScratch)` 移出锁外写 RDRAM，写完后重新加锁（用 `find` 防止并发 `Delete` 复活条目）将容量 `swap` 归还，稳定态每帧 **0 次** RGBA 堆分配。
- **帧序、CBR/VBR 与跳帧**：MPEG-2 B 帧重排（decode order -> display order）由 `avcodec_receive_frame` 内部完成；`frameOrder` 对“池化帧”和“池满回退的旧路径帧”统一按输出顺序入队，消费端严格按 `frameOrder.front()` 取图，绝不串帧或颠倒。`skip_frame = AVDISCARD_DEFAULT` 与 `pts90k`/`repeatPict` 节拍逻辑完全沿用 HEAD，不改变 CBR/VBR 播放节奏。

---

## 4. `SwsContext` 复用与线程安全

- **缓存键与重建**：`MpegZeroCopyPipeline::SwsCache` 以 `(srcW, srcH, srcFmt, dstW, dstH, dstFmt=RGBA, flags=SWS_BILINEAR)` 为键调用 `sws_getCachedContext`。任意参数变化时自动释放旧上下文并重建，`swsRebuilds++`；若重建返回 `nullptr`，`sws_getCachedContext` 内部已释放旧上下文，代码中同步清零 `ctx` 与缓存元数据，避免悬空指针或误命中。
- **线程安全与有界内存**：`zeroCopyPool`、`decodedFrames`、`frameOrder`、`rgbaScratch`、`decoder` 全部复用现有 `g_mpeg_stub_mutex` 保护，不新增独立后台线程与无界队列；总缓存上界受 `mpegPoolCapacity`（默认 4，最大 8）与 `kMaxDecodedPicturesAhead`（8）双重背压限制。

---

## 5. 逐像素等价自检（独立可编译单元测试）

=== FILE: ps2xRuntime/tests/test_mpeg_zero_copy_ab.cpp ===
```cpp
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <vector>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif

namespace
{
    void setEnvVar(const char *name, const char *value)
    {
#ifdef _WIN32
        _putenv_s(name, value ? value : "");
#else
        if (value && value[0] != '\0')
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

    struct DiffStats
    {
        uint32_t maxChannelDiff = 0;
        uint64_t diffPixels = 0;
        int firstX = -1;
        int firstY = -1;
        int firstCh = -1;
    };

    DiffStats compareRgba(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, int width)
    {
        DiffStats st{};
        assert(a.size() == b.size());
        for (size_t i = 0; i + 3 < a.size(); i += 4)
        {
            bool pxDiff = false;
            for (int c = 0; c < 4; ++c)
            {
                const uint32_t va = a[i + static_cast<size_t>(c)];
                const uint32_t vb = b[i + static_cast<size_t>(c)];
                const uint32_t d = va > vb ? (va - vb) : (vb - va);
                if (d > 0u)
                {
                    pxDiff = true;
                    if (d > st.maxChannelDiff)
                        st.maxChannelDiff = d;
                    if (st.firstX < 0)
                    {
                        const size_t p = i / 4;
                        st.firstX = static_cast<int>(p % static_cast<size_t>(width));
                        st.firstY = static_cast<int>(p / static_cast<size_t>(width));
                        st.firstCh = c;
                    }
                }
            }
            if (pxDiff)
                ++st.diffPixels;
        }
        return st;
    }

#if PS2X_HAS_FFMPEG
    // 构造带非对齐 stride 的确定性 YUV420P 测试帧（不同 frameId 对应唯一图案与 PTS）
    AVFrame *makeSyntheticYuv420Frame(int width, int height, uint32_t frameId, int extraStridePad)
    {
        AVFrame *f = av_frame_alloc();
        assert(f != nullptr);
        f->format = AV_PIX_FMT_YUV420P;
        f->width = width;
        f->height = height;
        // 32 字节对齐确保 linesize[0] > width（配合 extraStridePad 验证非紧凑 stride 处理）
        const int align = std::max(32, extraStridePad);
        const int ret = av_frame_get_buffer(f, align);
        assert(ret == 0);
        assert(av_frame_make_writable(f) == 0);

        for (int y = 0; y < height; ++y)
        {
            uint8_t *row = f->data[0] + y * f->linesize[0];
            for (int x = 0; x < width; ++x)
            {
                row[x] = static_cast<uint8_t>(16 + ((x * 3 + y * 5 + static_cast<int>(frameId) * 17) % 219));
            }
        }
        const int cw = (width + 1) / 2;
        const int ch = (height + 1) / 2;
        for (int y = 0; y < ch; ++y)
        {
            uint8_t *uRow = f->data[1] + y * f->linesize[1];
            uint8_t *vRow = f->data[2] + y * f->linesize[2];
            for (int x = 0; x < cw; ++x)
            {
                uRow[x] = static_cast<uint8_t>(16 + ((x * 7 + static_cast<int>(frameId) * 11) % 224));
                vRow[x] = static_cast<uint8_t>(16 + ((y * 9 + static_cast<int>(frameId) * 13) % 224));
            }
        }
        f->pts = static_cast<int64_t>(frameId) * 3003;
        f->pkt_dts = f->pts;
        return f;
    }

    // 精确复现 HEAD 旧路径 MpegFfmpegDecoder::convertFrame + writeDecodedFrameToGuest Alpha=0x80
    std::vector<uint8_t> convertLegacyReference(const AVFrame *f)
    {
        SwsContext *ctx = sws_getContext(
            f->width, f->height, static_cast<AVPixelFormat>(f->format),
            f->width, f->height, AV_PIX_FMT_RGBA,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        assert(ctx != nullptr);
        std::vector<uint8_t> rgba(static_cast<size_t>(f->width) * static_cast<size_t>(f->height) * 4u);
        uint8_t *dstData[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int dstLinesize[4] = {f->width * 4, 0, 0, 0};
        const int rows = sws_scale(ctx, f->data, f->linesize, 0, f->height, dstData, dstLinesize);
        sws_freeContext(ctx);
        assert(rows == f->height);
        for (size_t i = 3; i < rgba.size(); i += 4)
            rgba[i] = 0x80u;
        return rgba;
    }
#endif
} // namespace

int main()
{
#if !PS2X_HAS_FFMPEG
    std::cout << "[TEST] Built without FFmpeg; verifying zero-copy disabled by default.\n";
    ps2x::MpegZeroCopyPipeline pool;
    assert(!pool.enabled());
    std::cout << "[PASS] No-FFmpeg degrade verified.\n";
    return 0;
#else
    // 1) 默认 PS2X_MPEG_ZERO_COPY=0 零行为变化
    setEnvVar("PS2X_MPEG_ZERO_COPY", "0");
    setEnvVar("PS2X_MPEG_AB_VERIFY", "0");
    setEnvVar("PS2X_MPEG_POOL_CAPACITY", "4");
    ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
    ps2x::reloadFfmpegRuntimeConfig();
    assert(!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
    {
        ps2x::MpegZeroCopyPipeline disabledPool;
        assert(!disabledPool.enabled());
        AVFrame *f = makeSyntheticYuv420Frame(320, 240, 0, 32);
        assert(!disabledPool.pushDecodedFrame(f, f->pts, f->pkt_dts));
        // 返回 false 时 f 必须完好（未被 move_ref 清空）
        assert(f->data[0] != nullptr);
        av_frame_free(&f);
    }

    // 2) 开启 PS2X_MPEG_ZERO_COPY=1：固定 YUV（含非 16 对齐尺寸 322x242 + padded stride）逐像素 A/B 等价
    setEnvVar("PS2X_MPEG_ZERO_COPY", "1");
    setEnvVar("PS2X_MPEG_AB_VERIFY", "1");
    setEnvVar("PS2X_MPEG_POOL_CAPACITY", "4");
    ps2x::reloadFfmpegRuntimeConfig();
    assert(ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
    assert(ps2x::getFfmpegRuntimeConfig().mpegAbVerify);

    {
        ps2x::MpegZeroCopyPipeline pool;
        assert(pool.capacity() == 4u);

        AVFrame *f = makeSyntheticYuv420Frame(322, 242, 7, 64);
        const std::vector<uint8_t> legacyRef = convertLegacyReference(f);
        assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
        av_frame_free(&f);

        std::vector<uint8_t> poolOut(322u * 242u * 4u, 0xCCu);
        assert(pool.convertFrontToRgba32(poolOut.data(), 322 * 4, 322, 242, 0x80u));
        const DiffStats st = compareRgba(poolOut, legacyRef, 322);
        std::cout << "[Case2:FixedYUV] size=322x242 maxDiff=" << st.maxChannelDiff
                  << " diffPixels=" << st.diffPixels << "\n";
        assert(st.maxChannelDiff == 0u && st.diffPixels == 0u);
        pool.popFront();
        assert(pool.isEmpty());
    }

    // 3) 环形池多帧循环复用（24 帧穿过 4 槽）+ 突发超 4 槽混排回退：无串帧、无越界、PTS 严格 FIFO
    {
        ps2x::MpegZeroCopyPipeline pool(4u);
        struct OrderItem { bool inPool; int64_t pts; std::vector<uint8_t> expected; };
        std::deque<OrderItem> order;
        std::deque<std::vector<uint8_t>> legacyFallbackQueue;

        for (uint32_t round = 0; round < 4; ++round)
        {
            // 每轮突发塞 6 帧：前 4 帧进池，后 2 帧池满回退旧队列
            for (uint32_t k = 0; k < 6; ++k)
            {
                const uint32_t id = round * 6 + k;
                const int w = (round % 2 == 0) ? 320 : 352; // 顺带验证分辨率变化时 SwsContext 重建
                const int h = (round % 2 == 0) ? 240 : 256;
                AVFrame *f = makeSyntheticYuv420Frame(w, h, id, 32);
                const int64_t pts = f->pts;
                std::vector<uint8_t> ref = convertLegacyReference(f);
                if (pool.pushDecodedFrame(f, pts, pts))
                {
                    order.push_back({true, pts, std::move(ref)});
                }
                else
                {
                    // 池满回退：f 数据完好，直接走旧路径
                    assert(f->data[0] != nullptr);
                    legacyFallbackQueue.push_back(convertLegacyReference(f));
                    order.push_back({false, pts, std::move(ref)});
                }
                av_frame_free(&f);
            }

            // 按严格 FIFO 消费并逐像素验证无串帧
            int64_t lastPts = -1;
            while (!order.empty())
            {
                const auto item = std::move(order.front());
                order.pop_front();
                assert(item.pts > lastPts);
                lastPts = item.pts;

                std::vector<uint8_t> actual;
                if (item.inPool)
                {
                    int64_t gotPts = -1;
                    const AVFrame *front = pool.peekFront(&gotPts);
                    assert(front != nullptr && gotPts == item.pts);
                    actual.resize(static_cast<size_t>(front->width) * static_cast<size_t>(front->height) * 4u);
                    assert(pool.convertFrontToRgba32(actual.data(), front->width * 4, front->width, front->height, 0x80u));
                    pool.popFront();
                }
                else
                {
                    actual = std::move(legacyFallbackQueue.front());
                    legacyFallbackQueue.pop_front();
                }
                const DiffStats st = compareRgba(actual, item.expected, 320);
                assert(st.maxChannelDiff == 0u && st.diffPixels == 0u);
            }
        }
        const auto s = pool.perfSample();
        assert(s.framesPushed == 16u && s.framesPopped == 16u && s.poolMissFull == 8u && s.swsRebuilds >= 2u);
        std::cout << "[Case3:RingCycle+Overflow] pushed=" << s.framesPushed
                  << " popped=" << s.framesPopped << " missFull=" << s.poolMissFull
                  << " swsRebuilds=" << s.swsRebuilds << "\n";
    }

    // 4) flush / resetQueue 后池状态干净，重新喂帧正常
    {
        ps2x::MpegZeroCopyPipeline pool(4u);
        for (uint32_t i = 0; i < 3; ++i)
        {
            AVFrame *f = makeSyntheticYuv420Frame(320, 240, 100 + i, 32);
            assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
            av_frame_free(&f);
        }
        assert(pool.queuedCount() == 3u);
        pool.resetQueue();
        assert(pool.isEmpty() && pool.peekFront() == nullptr);
        assert(pool.perfSample().framesReleasedOnReset == 3u);

        AVFrame *f = makeSyntheticYuv420Frame(320, 240, 200, 32);
        const auto ref = convertLegacyReference(f);
        assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
        av_frame_free(&f);
        std::vector<uint8_t> out(320u * 240u * 4u);
        assert(pool.convertFrontToRgba32(out.data(), 320 * 4, 320, 240, 0x80u));
        assert(compareRgba(out, ref, 320).maxChannelDiff == 0u);
        pool.popFront();
        std::cout << "[Case4:ResetClean] releasedOnReset=" << pool.perfSample().framesReleasedOnReset << "\n";
    }

    // 5) 故障注入：push 分配失败 / sws_getContext 失败 / 缺库均精确回退且输出 A/B 一致
    {
        ps2x::MpegZeroCopyPipeline pool(4u);
        // 5a) push 分配失败
        pool.setFaultInjectionForTesting({true, false, false});
        AVFrame *f = makeSyntheticYuv420Frame(320, 240, 300, 32);
        assert(!pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
        assert(f->data[0] != nullptr); // 未损坏，可回退旧路径
        const auto fallbackA = convertLegacyReference(f);
        av_frame_free(&f);
        assert(pool.perfSample().poolMissAlloc == 1u);

        // 5b) sws_getContext 失败 -> 通过 peekFront() 走旧路径兜底并释放槽
        pool.setFaultInjectionForTesting({false, true, false});
        AVFrame *f2 = makeSyntheticYuv420Frame(320, 240, 300, 32);
        assert(pool.pushDecodedFrame(f2, f2->pts, f2->pkt_dts));
        av_frame_free(&f2);
        std::vector<uint8_t> out(320u * 240u * 4u);
        assert(!pool.convertFrontToRgba32(out.data(), 320 * 4, 320, 240, 0x80u));
        const auto fallbackB = convertLegacyReference(pool.peekFront());
        pool.popFront();
        assert(pool.isEmpty());
        assert(compareRgba(fallbackA, fallbackB, 320).maxChannelDiff == 0u);

        // 5c) 缺 swscale DLL -> 自动降级，enabled() 变 false
        ps2x::FfmpegDllProbeResult missingSws{};
        missingSws.compiledWithFfmpeg = true;
        missingSws.avcodec = true;
        missingSws.avutil = true;
        missingSws.swscale = false;
        ps2x::setFfmpegRuntimeProbeOverrideForTesting(missingSws);
        assert(!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
        assert(!pool.enabled());
        ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
        std::cout << "[Case5:FaultAndMissingDllFallback] PASS\n";
    }

    std::cout << "[SKIP/TODO] sceMpegGetPictureRAW8 / RAW8xy remain TODO_NAMED in HEAD; excluded from verified scope.\n";
    std::cout << "[ALL PASS] test_mpeg_zero_copy_ab\n";
    return 0;
#endif
}
```

---

## 6. 编译、运行命令、预期日志与待验证项

### 编译与离线自检（Windows PowerShell）

```powershell
# 1. 编译 ps2xRuntime、离线缺库自检、MPEG 零拷贝逐像素 A/B 自检
#    （在 ps2xRuntime/tests/CMakeLists.txt 中注册 test_mpeg_zero_copy_ab，链接 ps2xRuntime 与 FFmpeg）
cmake --build build --config Release --target ps2xRuntime test_ffmpeg_degrade_offline test_mpeg_zero_copy_ab

# 2. 运行离线逐像素 A/B + 环形池复用 + 故障注入 + 缺库降级单测
.\build\Release\test_mpeg_zero_copy_ab.exe

# 3. 缺库隔离复验（不删真实 DLL）
$env:PS2X_FFMPEG_FORCE_MISSING_DLL = "swscale"
$env:PS2X_MPEG_ZERO_COPY = "1"
.\build\Release\test_ffmpeg_degrade_offline.exe
Remove-Item Env:PS2X_FFMPEG_FORCE_MISSING_DLL

# 4. 真实游戏/回放 A/B 校验运行开关（默认 0 无需任何环境变量）
$env:PS2X_MPEG_ZERO_COPY = "1"
$env:PS2X_MPEG_AB_VERIFY = "1"
$env:PS2X_MPEG_PERF_LOG = "1"
$env:PS2X_MPEG_POOL_CAPACITY = "4"
```

### 预期日志字段
- 性能与池计数（每 120 帧或 `sceMpegReset`/`sceMpegDelete` 时输出）：
  `[MPEG:Perf] mpeg=0x... zcEnabled=1 poolCap=4 poolHit=... poolMissLegacy=... missFull=... missAlloc=... popped=... releasedOnReset=... convertFallback=... swsRebuilds=1 backpressure=... convertUs=... uploadUs=... abChecked=... abMismatch=0 abMaxDiff=0`
- A/B 校验通过（开启 `PS2X_MPEG_AB_VERIFY=1` + `PS2X_MPEG_PERF_LOG=1`）：
  `[MPEG:AB:OK] mpeg=0x... frame=0 maxDiff=0 diffPixels=0`
- A/B 异常自动兜底（若超容差 `> 1`）：
  `[MPEG:AB:MISMATCH] mpeg=0x... frame=... maxDiff=... diffPixels=... first=(x,y,ch=...) fallback=legacyRef`

### 未做真机 / 真实 `.pss` 视频时的待验证项
- **真实过场 `.pss` 全程 A/B 跑测**：在 i3-4170 / HD4400 真机开启 `PS2X_MPEG_ZERO_COPY=1` + `PS2X_MPEG_AB_VERIFY=1` 播完整段带 B 帧重排与音频轨的 `.pss`，确认 `abMismatch=0`、`abMaxDiff<=1`、音画同步无漂移。
- **快进/跳过过场（频繁 `sceMpegReset` / `sceMpegDelete` / `notifyMpegCdStreamStart`）**：核对退出日志中 `poolHit == popped + releasedOnReset`，无 `AVFrame` 泄漏与 UMA 内存爬升。
- **性能收益实测**：关闭 `PS2X_MPEG_AB_VERIFY` 后对比 `PS2X_MPEG_ZERO_COPY=0` 与 `=1` 的 CPU 占用、帧时间 P99 与工作集峰值（重点观察 `backpressure` 是否过频导致掉帧，必要时微调 `PS2X_MPEG_POOL_CAPACITY=6`）。
- **RAW8 路径**：`sceMpegGetPictureRAW8/xy` 仍为 `TODO_NAMED`，待后续有真实 RAW8 消费端实现与黄金样本后再单独立项验证。
WebChannel 会话已建立并关闭 (SID=Li2c2-...WojQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_793d6d39e1bf1503 requestId=r_d6c6e41ba74e83f5 responseId=rc_b0af023bda801989
生成遥测: 出 26.8K tok · 解码 149.7 t/s (峰值 369) · 端到端 106.1 t/s · 首字 61.5s · 总 252.1s
