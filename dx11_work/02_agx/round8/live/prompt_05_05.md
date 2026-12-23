# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q5 · Q1（FFmpeg）留档主线挂接补丁

## 背景与现状（HEAD 工作树；round7 留档代码贴入作参考，不照抄）

round7 code_q1 已给出 FFmpeg 加速后端的独立类与配置，但尚未挂进主线。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。所有新路径默认关，无 FFmpeg/失败回退现状；禁止游戏名/特定地址/图元/纹理尺寸特化。

留档接口（见参考件头文件）：
- `ps2_ffmpeg_config.{h,cpp}`：`FfmpegRuntimeConfig`（ipuFfmpegDecode/ipuFfmpegAbVerify/mpegZeroCopy/audioSwrResample/audioSwrAbVerify/recordEnabled/recordPath/recordBitrate/recordThreads/screenshotDir）；`getFfmpegRuntimeConfig()`/`reloadFfmpegRuntimeConfig()`，无 FFmpeg 编译时依赖开关降级 false。
- `ps2_mpeg_frame_pool.{h,cpp}`：`MpegZeroCopyPipeline`（4 槽 AVFrame 环形池 + SwsContext 缓存 + RAW8 直通/RGBA 一次性转换；`pushDecodedFrame/peekFront/extractFrontRaw8/convertFrontToRgba32/popFront/resetQueue/perfSample`）。
- `ps2_audio_resampler.{h,cpp}`：`Ps2AudioResampler.resampleS16/resampleS16LinearReference/verifyAb`；VAG 解码与 SPU2 混音保留手写。
- `ps2_recorder.{h,cpp}`：`Ps2Recorder`（startFromEnvIfEnabled/start/stop/submitVideoFrameRgba/submitAudioPcmS16/saveScreenshotRgba/makeTimestampedPath/stats）；后台线程、3 槽队列、满队列丢帧。
- `ps2_ipu_ffmpeg.{h,cpp}`：`Ps2IpuFfmpegAccel.convertMacroblockRgba32/verifyMacroblockAb/resetStats/stats`。
- `cmake/CopyFfmpegDlls.cmake`、`THIRD_PARTY_NOTICES_FFMPEG.txt`。

## 要回答的问题（先结论后完整可编译补丁）

### ① MPEG.cpp 帧输出/上传点接零拷贝帧池（`PS2X_MPEG_ZERO_COPY` 默认 0）
- 定位 `Kernel/Stubs/MPEG.cpp` 解码后帧分配/上传/`GetPicture/RAW8/RAW8xy`/ref buffer 路径；给出接线：解码出的 AVFrame 经 `pushDecodedFrame` 入池，`extractFrontRaw8` 直通 RAW8，需要 RGBA 才 `convertFrontToRgba32`；队列满/格式不支持/异常回退旧分配路径；`sceMpegFlush/ClearRefBuff` 调 `resetQueue`；PTS/ref 语义不回退。
- 给完整函数体补丁（标明落点文件/函数/插入位置），复用 scratch 缓冲避免热路径分配；诊断计数接 `MpegPerfSample`。

### ② Audio.cpp / spu2 混音输出点接 swresample（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）
- 定位 SPU2/VAG/ADPCM 解码与混音输出点；接线仅在已解码 S16 PCM 的采样率/声道重映射环节调用 `resampleS16`；开关关/失败回退手写线性重采样；`audioSwrAbVerify` 开启时 `verifyAb` 对照，超差回退手写结果。
- 说明哪些必须保留手写（循环采样点、ADPCM 系数、声道交织、插值、变调、混响）；给完整函数体补丁。

### ③ 后端 Present / 帧完成点接 recorder submit 与截图（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）
- 定位 DX11/GL/CPU 三条 present 帧路径的取帧点；接线 `submitVideoFrameRgba`（复用已有 staging/呈现缓冲，避免整帧额外拷贝），可选 `submitAudioPcmS16`；截图钩子 `saveScreenshotRgba` 落 `screenshotDir` 时间戳文件名。
- 录像在后台线程、满队列丢帧不阻塞 present；启动/停止生命周期与后端 Initialize/Shutdown/Reset/设备丢失衔接；无 FFmpeg 时不启动、不报错；给完整函数体补丁与成员声明。

### ④ CopyFfmpegDlls 改动后 DLL 缺失降级路径核对补丁
- 核对 `CopyFfmpegDlls.cmake` 是否覆盖全部运行时 DLL（avcodec/avformat/avutil/swscale/swresample 及依赖）；运行期探测缺 DLL 时清晰报错并安全降级（不链接崩溃、不启动录像/解码快路径）；给 CMake/运行期核对补丁与 NOTICES 清单口径。
- LGPL 口径：动态链接、不静态链 GPL 组件、许可声明放置；CMake 默认选项与 env 开关全集（名称/默认值/读取落点/回退动作）。

### ⑤ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点，给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新路径默认关，旧手写/CPU 路径零改动；保留能力探测与回退。

## 现状源码与参考件 FILE 块


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_ffmpeg_config.h -----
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
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h -----
#pragma once

#include <array>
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
        uint64_t framesDirectRaw8 = 0;
        uint64_t framesConvertedRgba = 0;
        uint64_t swsRebuilds = 0;
        uint64_t fallbackCount = 0;
        uint64_t totalConvertUs = 0;
    };

    // 固定容量预分配 AVFrame 环形池 + SwsContext 缓存 + YUV 直通打包器。
    // 受环境变量 PS2X_MPEG_ZERO_COPY（默认 0）控制；不支持的像素格式或边界异常返回 false 由 MPEG.cpp 回退旧路径。
    class MpegZeroCopyPipeline
    {
    public:
        static constexpr size_t kRingCapacity = 4;

        MpegZeroCopyPipeline();
        ~MpegZeroCopyPipeline();

        MpegZeroCopyPipeline(const MpegZeroCopyPipeline &) = delete;
        MpegZeroCopyPipeline &operator=(const MpegZeroCopyPipeline &) = delete;

        // 是否启用零拷贝路径（编译期含 FFmpeg 且 PS2X_MPEG_ZERO_COPY=1）
        bool enabled() const noexcept;

        // 清空队列中尚未消费的帧（对应 sceMpegFlush / sceMpegClearRefBuff），不释放预分配槽位
        void resetQueue();

        size_t queuedCount() const noexcept { return m_count; }
        bool isEmpty() const noexcept { return m_count == 0; }
        bool isFull() const noexcept { return m_count >= kRingCapacity; }

        // 零分配接管刚解码出的 AVFrame（内部用 av_frame_move_ref 移入环形槽位，保留 PTS/DTS）
        // 队列满时返回 false（不覆盖未消费帧，维持 ref buffer 背压语义）。
        bool pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts);

        // 查看队首帧（不弹出），用于查询宽高/PTS
        const AVFrame *peekFront(int64_t *outPts = nullptr, int64_t *outDts = nullptr) const;

        // 直接从队首 YUV420P AVFrame 打包 PS2 RAW8 宏块（16x16 Y + 8x8 Cb + 8x8 Cr = 384B/MB），
        // 完全跳过 swscale 与 RGBA 转换。支持 RAW8xy 局部区域（mbX, mbY, mbW, mbH）。
        bool extractFrontRaw8(uint8_t *dstBuffer, size_t dstBytes,
                              uint32_t startMbX, uint32_t startMbY,
                              uint32_t mbWidth, uint32_t mbHeight);

        // 仅当调用 sceMpegGetPicture 需要 RGBA32 时，复用缓存 SwsContext 一次性写入目标缓冲区
        bool convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                  int dstWidth, int dstHeight, uint8_t fixedAlpha = 0x80u);

        // 弹出并 unref 队首槽位
        void popFront();

        MpegPerfSample perfSample() const noexcept { return m_perf; }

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
        std::array<Slot, kRingCapacity> m_ring{};
        size_t m_head = 0;
        size_t m_tail = 0;
        size_t m_count = 0;
        MpegPerfSample m_perf{};
    };
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_audio_resampler.h -----
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ps2x
{
    struct AudioResampleAbMetrics
    {
        double rmsDiff = 0.0;
        int32_t maxAbsDiff = 0;
        bool passed = true;
    };

    // 基于 libswresample 的可选 PCM 重采样器（默认关闭，PS2X_AUDIO_SWR_RESAMPLE=1 开启）。
    // 仅处理已解码的 S16 PCM（VAG 解码与 SPU2 混音严格保留手写）。
    class Ps2AudioResampler
    {
    public:
        // 将交织 S16 PCM 从 srcRate/srcChannels 重采样到 dstRate/dstChannels。
        // 失败或开关关闭时返回 false，调用方应直接回退手写重采样/原始样本。
        static bool resampleS16(const std::vector<int16_t> &srcPcm,
                                uint32_t srcRate, uint32_t srcChannels,
                                uint32_t dstRate, uint32_t dstChannels,
                                std::vector<int16_t> &dstPcm);

        // 手写线性重采样参考实现（用于回退与 A/B 基准对比）
        static void resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                               uint32_t srcRate, uint32_t srcChannels,
                                               uint32_t dstRate, uint32_t dstChannels,
                                               std::vector<int16_t> &dstPcm);

        // A/B 误差对照（检查能量/峰值异常，防止声道交织错误或静音）
        static AudioResampleAbMetrics verifyAb(const std::vector<int16_t> &refPcm,
                                               const std::vector<int16_t> &swrPcm);
    };
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_recorder.h -----
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ps2x
{
    struct RecorderStats
    {
        uint64_t encodedVideoFrames = 0;
        uint64_t droppedVideoFrames = 0;
        uint64_t encodedAudioFrames = 0;
        bool active = false;
        std::string activeCodec;
        std::string outputPath;
    };

    // 后台线程视频录像（MP4/MKV）与单帧截图（PNG，无 FFmpeg 回退 BMP）模块。
    // 严格遵守 LGPL（不依赖 GPL libx264）、2C4T 线程上限与非阻塞背压（满队列丢帧）。
    class Ps2Recorder
    {
    public:
        Ps2Recorder();
        ~Ps2Recorder();

        Ps2Recorder(const Ps2Recorder &) = delete;
        Ps2Recorder &operator=(const Ps2Recorder &) = delete;

        // 按 PS2X_RECORD_MP4 配置自动启动（未开启或无 FFmpeg 时返回 false，不报错）
        bool startFromEnvIfEnabled(int width, int height, int fps = 60,
                                   uint32_t audioSampleRate = 0, uint32_t audioChannels = 0);

        // 显式启动录像；任何初始化失败均自动清理并返回 false（回退不录像）
        bool start(const std::string &outputPath, int width, int height, int fps,
                   int64_t bitrate, int threads,
                   uint32_t audioSampleRate = 0, uint32_t audioChannels = 0);

        // 停止录像并冲刷编码器与容器尾（确保 MP4 moov / MKV Cue 完整落盘）
        void stop();

        bool isRecording() const noexcept { return m_running.load(std::memory_order_acquire); }

        // Present 抓屏钩子（非阻塞）：队列满直接丢帧，绝不阻塞渲染线程。
        void submitVideoFrameRgba(const uint8_t *rgba, int width, int height, int strideBytes);

        // 可选音频轨钩子（交织 S16 PCM）
        void submitAudioPcmS16(const int16_t *pcm, size_t frameCount);

        // 单帧截图：优先 FFmpeg PNG 编码，无 FFmpeg 或编码失败自动回退无依赖 24-bit BMP
        static bool saveScreenshotRgba(const std::string &filePath,
                                       const uint8_t *rgba, int width, int height, int strideBytes);

        // 在 screenshotDir 下生成时间戳文件名（ext 如 ".mp4" / ".png"）
        static std::string makeTimestampedPath(const std::string &dir, const std::string &ext);

        RecorderStats stats() const;

    private:
        struct VideoSlot
        {
            std::vector<uint8_t> rgba;
            int width = 0;
            int height = 0;
            int64_t pts = 0;
            bool ready = false;
        };

        void workerLoop();

        struct Impl;
        std::unique_ptr<Impl> m_impl;

        static constexpr size_t kVideoQueueSlots = 3;
        std::mutex m_queueMutex;
        std::condition_variable m_queueCv;
        VideoSlot m_slots[kVideoQueueSlots];
        size_t m_readIdx = 0;
        size_t m_writeIdx = 0;
        size_t m_queuedCount = 0;

        std::atomic<bool> m_running{false};
        std::atomic<bool> m_stopRequested{false};
        std::atomic<uint64_t> m_encodedVideoFrames{0};
        std::atomic<uint64_t> m_droppedVideoFrames{0};
        std::atomic<uint64_t> m_encodedAudioFrames{0};
        int64_t m_nextVideoPts = 0;
        std::thread m_worker;
    };
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_ipu_ffmpeg.h -----
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace ps2x
{
    struct IpuFfmpegStats
    {
        uint64_t cscFastCalls = 0;
        uint64_t cscFallbackCalls = 0;
        uint64_t abChecks = 0;
        uint64_t abMismatchFallbacks = 0;
        uint8_t maxChannelDiffSeen = 0;
    };

    // IPU FFmpeg 加速后端：封装 libswscale 宏块色彩转换与可选 A/B 校验，
    // 严格遵守 Ps2Ipu 的同步/无副作用契约（不持有 FIFO 状态，失败直接返回 false 由调用方回退手写）。
    class Ps2IpuFfmpegAccel
    {
    public:
        Ps2IpuFfmpegAccel();
        ~Ps2IpuFfmpegAccel();

        Ps2IpuFfmpegAccel(const Ps2IpuFfmpegAccel &) = delete;
        Ps2IpuFfmpegAccel &operator=(const Ps2IpuFfmpegAccel &) = delete;

        // 加速单个 16x16 YUV420P 宏块 -> RGBA32（仅在无 TH0/TH1 阈值、非 RGB16 时调用）。
        // 成功写入 1024 字节到 outRgba 并返回 true；失败或未启用 FFmpeg 返回 false。
        bool convertMacroblockRgba32(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr,
                                     uint8_t *outRgba);

        // A/B 误差对照：对比手写输出与 FFmpeg 输出，返回最大通道绝对差值。
        // 若超过 maxAllowedDiff，统计递增并返回 false（调用方应采用手写结果）。
        bool verifyMacroblockAb(const uint8_t *handwrittenRgba, const uint8_t *ffmpegRgba,
                                uint8_t maxAllowedDiff = 3);

        void resetStats();
        IpuFfmpegStats stats() const noexcept { return m_stats; }

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
        IpuFfmpegStats m_stats{};
    };
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp -----
#include "runtime/ps2_ffmpeg_config.h"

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

            // 截图/自动录像输出目录，无 FFmpeg 时仍可供 BMP 截图使用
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

#if !PS2X_HAS_FFMPEG
            // 无 FFmpeg 编译时，安全降级所有依赖 FFmpeg 的快路径开关，绝不崩溃
            const bool anyRequested = cfg.ipuFfmpegDecode || cfg.mpegZeroCopy ||
                                      cfg.audioSwrResample || cfg.recordEnabled;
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
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/cmake/CopyFfmpegDlls.cmake -----
if(NOT DEFINED source_dir OR source_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Dsource_dir=<ffmpeg bin dir>")
endif()

if(NOT DEFINED dest_dir OR dest_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Ddest_dir=<target output dir>")
endif()

if(NOT EXISTS "${source_dir}")
    message(FATAL_ERROR
        "FFmpeg runtime DLL directory does not exist: '${source_dir}'. "
        "Rebuild target 'ffmpeg_external' or disable -DPS2X_ENABLE_FFMPEG=OFF.")
endif()

# 逐一强校验 5 个核心 FFmpeg 运行时 DLL，防止缺失单个库导致运行期 0xc0000135 崩溃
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
    message(FATAL_ERROR
        "Missing required FFmpeg runtime DLL(s) in '${source_dir}': ${missing_str}. "
        "Verify the prebuilt archive extracted completely or configure with -DPS2X_ENABLE_FFMPEG=OFF.")
endif()

# 拷贝全部运行时 DLL（含核心 5 库及可能存在的附属共享库如 openh264/zlib）
file(GLOB ffmpeg_runtime_dlls "${source_dir}/*.dll")
file(MAKE_DIRECTORY "${dest_dir}")

foreach(ffmpeg_runtime_dll IN LISTS ffmpeg_runtime_dlls)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${ffmpeg_runtime_dll}" "${dest_dir}"
        RESULT_VARIABLE copy_result
    )
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Failed to copy '${ffmpeg_runtime_dll}' to '${dest_dir}'")
    endif()
endforeach()

# 若提供 LGPL 许可声明文件，一并拷贝到 exe 同目录以满足动态链接合规要求
if(DEFINED notice_file AND NOT notice_file STREQUAL "" AND EXISTS "${notice_file}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${notice_file}" "${dest_dir}"
        RESULT_VARIABLE notice_result
    )
    if(NOT notice_result EQUAL 0)
        message(WARNING "Failed to copy LGPL notice '${notice_file}' to '${dest_dir}'")
    endif()
endif()
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q1/ps2xRuntime/THIRD_PARTY_NOTICES_FFMPEG.txt -----
FFmpeg Runtime Library Notice (LGPL v2.1+)
==========================================

This application dynamically links to unmodified shared libraries from FFmpeg
(avcodec, avformat, avutil, swresample, swscale) licensed under the GNU Lesser
General Public License (LGPL) version 2.1 or later.

- Prebuilt binary source:
  https://github.com/System233/ffmpeg-msvc-prebuilt (tag: n7.1-241205, variant: lgpl-amd64-shared)
- Upstream FFmpeg source code:
  https://ffmpeg.org/download.html
- Full LGPL v2.1 license text:
  https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html

Compliance Notes:
1. No GPL-only or non-free components (such as libx264, libx265, or libfdk-aac)
   are statically linked or required by this build.
2. Users may replace the FFmpeg shared DLLs alongside ps2EntryRunner.exe with
   ABI-compatible LGPL builds of FFmpeg 7.x.
----- END FILE -----

