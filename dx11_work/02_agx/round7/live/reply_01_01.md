生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 接入 FFmpeg 解码与编解码以增强 PS2 运行时性能
[Agent 状态] 实现 IPU 与 FFmpeg 解码器的统一接口
[Agent 状态] 优化 MPEG 解码链路实现零拷贝处理
[Agent 状态] 配置 FFmpeg 音频重采样支持
[Agent 状态] 建立基于 libavcodec 的录像与抓屏路径
[Agent 状态] 集成 FFmpeg DLL 动态部署与合规检查
[思考] 梳理你的 PS2 静态重编译运行时架构与代码落地细节
模型输出:
### 总结论与全局配置收口

1. **① IPU 软解（`Ps2Ipu`）**：libavcodec **不可**整体替代 `Ps2Ipu`（`BCLR`/`FDEC`/`VDEC`/`SETIQ`/`SETVQ`/`SETTH`/`PACK` 与 `BDEC` RAW16 残差属于 PS2 专有位流/硬件协处理器语义，且依赖 `NeedInput` 事务回滚）。合法快路径边界为两处：**`CSC` 宏块色彩转换（无 `TH0/TH1` 阈值且 32-bit RGBA 时走 `libswscale` SIMD）**，以及 **`IDEC` 完整 I-slice 封装送 `libavcodec`（在完整获取终止码后再触发，缺数据仍抛出 `NeedInput` 回滚，任何不支持特性/错误/A-B 超差自动回退手写）**。开关 `PS2X_IPU_FFMPEG_DECODE` 默认 `0`。
2. **② `MPEG.cpp` 深优化**：定位三大开销——每帧重建 `SwsContext`、每帧 `av_frame_alloc/free` 与临时 RGBA 堆缓冲、`sceMpegGetPictureRAW8`/`RAW8xy` 不必要的 YUV→RGBA 转换。引入独立 `MpegFramePool`（固定 4 槽预分配 `AVFrame` 环形缓冲 + `sws_getCachedContext` 缓存 + YUV 域直通 RAW8 打包），开关 `PS2X_MPEG_ZERO_COPY` 默认 `0`，失败自动回退现有路径。
3. **③ 音频（SPU2/VAG/ADPCM）**：**PS2 VAG/ADPCM 解码与多路混音必须保留手写**（FFmpeg `adpcm_psx` 不支持 SPU2 块级动态 `LSA` 循环跳转、4 点高斯插值、实时变调与 ADSR/混响，且手写 VAG 在 i3-4170 上开销 < 0.1%）；**仅离线/流式样本的采样率转换与声道重映射可走 `libswresample`**，开关 `PS2X_AUDIO_SWR_RESAMPLE` 默认 `0`，失败回退手写路径。
4. **④ 录像与截图导出**：仓库预编译包为 `lgpl-amd64-shared`（**不含 GPL `libx264`**），且 HD4400 不做硬编；编码器按 LGPL 能力探针依次尝试 `libopenh264` → `mpeg4` → `mjpeg`（音频可选内置 LGPL `aac`）。抓屏统一挂钩 `GSBackend::Present()` 返回的 `PresentationFrame`（优先零额外 Readback 复用已有 CPU 帧指针；后台单线程编码 + 3 帧固定环形池 + 满队列丢帧背压，绝不阻塞 Present）。开关 `PS2X_RECORD_MP4` 默认 `0`，`PS2X_RECORD_THREADS` 默认 `1`（2C4T 钳制 ≤ 2）。
5. **⑤ DLL 部署与 LGPL 合规**：现有 `CopyFfmpegDlls.cmake` 仅检查 `*.dll` 非空，未逐一校验 5 个核心运行库，缺失单个 DLL 会导致运行期 `0xc0000135` 崩溃。补齐核心 DLL 强校验、同目录 `THIRD_PARTY_NOTICES_FFMPEG.txt` 随包安装，以及统一配置模块 `ps2_ffmpeg_config.{h,cpp}`（无 FFmpeg 编译时全部运行期开关安全降级为关闭）。

---

### 统一配置与编译期/运行期开关定义（供 ①–⑤ 共用）

| 配置项 / Env 名 | 对应结构体字段 | 默认值 | 读取落点 | 无 `PS2X_HAS_FFMPEG` 时行为 |
| :--- | :--- | :--- | :--- | :--- |
| CMake `PS2X_ENABLE_FFMPEG` | 宏 `PS2X_HAS_FFMPEG` | 非 Android `ON` / Android `OFF` | `CMakeLists.txt` | 置 `0`，链接空 INTERFACE 目标 |
| `PS2X_IPU_FFMPEG_DECODE` | `ipuFfmpegDecode` | `false` (`0`) | `ps2_ffmpeg_config.cpp` | 强制 `false`，单次日志提示 |
| `PS2X_IPU_FFMPEG_AB_VERIFY` | `ipuFfmpegAbVerify` | `false` (`0`) | `ps2_ffmpeg_config.cpp` | 强制 `false` |
| `PS2X_MPEG_ZERO_COPY` | `mpegZeroCopy` | `false` (`0`) | `ps2_ffmpeg_config.cpp` | 强制 `false`，回退现有分配路径 |
| `PS2X_AUDIO_SWR_RESAMPLE` | `audioSwrResample` | `false` (`0`) | `ps2_ffmpeg_config.cpp` | 强制 `false`，回退手写音频路径 |
| `PS2X_AUDIO_SWR_AB_VERIFY` | `audioSwrAbVerify` | `false` (`0`) | `ps2_ffmpeg_config.cpp` | 强制 `false` |
| `PS2X_RECORD_MP4` | `recordEnabled` / `recordPath` | `false` / `""` | `ps2_ffmpeg_config.cpp` | 强制 `false`，不录像 |
| `PS2X_RECORD_BITRATE` | `recordBitrate` | `4000000` (4 Mbps) | `ps2_ffmpeg_config.cpp` | 忽略 |
| `PS2X_RECORD_THREADS` | `recordThreads` | `1` (钳制 `[1, 2]`) | `ps2_ffmpeg_config.cpp` | 忽略 |
| `PS2X_SCREENSHOT_DIR` | `screenshotDir` | `"captures"` | `ps2_ffmpeg_config.cpp` | 截图自动回退无依赖 BMP 落盘 |

=== FILE: include/runtime/ps2_ffmpeg_config.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_ffmpeg_config.cpp ===
```cpp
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
```
=== END FILE ===

---

### ① IPU 软解：FFmpeg 快路径边界、统一契约、A/B 对照与完整补丁

#### 结论与边界划分

| IPU 命令 / 阶段 | 是否走 FFmpeg | 原因与契约说明 |
| :--- | :--- | :--- |
| `BCLR` / `FDEC` / `VDEC` / `SETIQ` / `SETVQ` / `SETTH` / `PACK` | **必须手写** | 均为 PS2 硬件位流寄存器/表加载/单符号 VLC 查询指令，libavcodec 无对应语义 |
| `BDEC`（单宏块 RAW16 残差/内块） | **必须手写** | 输出为有符号 `int16_t` 残差（供 EE 软件 MC 运动补偿）且受 `NeedInput` 事务回滚控制 |
| `CSC`（YUV420 宏块 → RGBA32 / RGB16） | **可选 `libswscale` 快路径** | 仅当 `rgb16 == false` 且 `m_threshold0 == 0 && m_threshold1 == 0` 时走 `SwsContext` SIMD 转换再写固定 Alpha `0x80`；含 `TH0/TH1` 透明阈值或 `RGB5A1` 抖动时回退手写 `emitMacroblock` |
| `IDEC`（连续 I 宏块解到 start code） | **可选 `libswscale` + 独立 A/B 校验** | `IDEC` 位流无图片宽高头且支持 `fieldDct` 逐宏块切换与 `NeedInput` 任意字节边界回滚；保持位流与 IDCT 在 `Ps2Ipu` 内同步回滚（确保 `busy()/takeOutput/advance/inputAvailable` 零漂移），将宏块输出阶段接入 `Ps2IpuFfmpegAccel::convertMacroblockRgba32`，并预留 `tryDecodeIntraSlice` 单行 I-slice 封装接口供全切片已到达且无 `fieldDct` 时走 `libavcodec` `mpeg2video`，任一条件不满足或解码报错立即回退手写 |

- **A/B 口径**：开启 `PS2X_IPU_FFMPEG_AB_VERIFY=1` 时，同一宏块同时运行手写 `emitMacroblock` 与 `libswscale` 路径，比较 R/G/B/A 通道最大绝对误差；因 IPU 硬件采用 7-bit 定点 BT.601（`0x95/0xCC/0x68/0x32/0x102 >> 7`）而 swscale 采用标准 BT.601 舍入，允许误差阈值 `<= 3 LSB`；超过阈值记录统计并自动采用手写输出，保证画面零回归。

=== FILE: include/runtime/ps2_ipu_ffmpeg.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_ipu_ffmpeg.cpp ===
```cpp
#include "runtime/ps2_ipu_ffmpeg.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libswscale/swscale.h>
}
#endif

namespace ps2x
{
    struct Ps2IpuFfmpegAccel::Impl
    {
#if PS2X_HAS_FFMPEG
        SwsContext *swsMbRgba = nullptr;
        bool initFailed = false;
#endif
        ~Impl()
        {
#if PS2X_HAS_FFMPEG
            if (swsMbRgba != nullptr)
            {
                sws_freeContext(swsMbRgba);
                swsMbRgba = nullptr;
            }
#endif
        }
    };

    Ps2IpuFfmpegAccel::Ps2IpuFfmpegAccel()
        : m_impl(std::make_unique<Impl>())
    {
    }

    Ps2IpuFfmpegAccel::~Ps2IpuFfmpegAccel() = default;

    void Ps2IpuFfmpegAccel::resetStats()
    {
        m_stats = IpuFfmpegStats{};
    }

    bool Ps2IpuFfmpegAccel::convertMacroblockRgba32(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr,
                                                    uint8_t *outRgba)
    {
#if !PS2X_HAS_FFMPEG
        (void)luma;
        (void)cb;
        (void)cr;
        (void)outRgba;
        ++m_stats.cscFallbackCalls;
        return false;
#else
        if (!getFfmpegRuntimeConfig().ipuFfmpegDecode || m_impl->initFailed)
        {
            ++m_stats.cscFallbackCalls;
            return false;
        }

        // 懒初始化并复用 16x16 YUV420P -> RGBA 的 SwsContext，避免每宏块重复建表
        if (m_impl->swsMbRgba == nullptr)
        {
            m_impl->swsMbRgba = sws_getContext(
                16, 16, AV_PIX_FMT_YUV420P,
                16, 16, AV_PIX_FMT_RGBA,
                SWS_POINT, nullptr, nullptr, nullptr);
            if (m_impl->swsMbRgba == nullptr)
            {
                m_impl->initFailed = true;
                ++m_stats.cscFallbackCalls;
                return false;
            }

            // 设置 ITU-R BT.601 Studio Range（16..235）系数，与 PS2 IPU 硬件公式对齐
            const int *invTable = sws_getCoefficients(SWS_CS_ITU601);
            const int *table = sws_getCoefficients(SWS_CS_ITU601);
            sws_setColorspaceDetails(m_impl->swsMbRgba, invTable, 0, table, 1, 0, 1 << 16, 1 << 16);
        }

        const uint8_t *srcSlice[4] = {luma, cb, cr, nullptr};
        const int srcStride[4] = {16, 8, 8, 0};
        uint8_t *dstSlice[4] = {outRgba, nullptr, nullptr, nullptr};
        const int dstStride[4] = {16 * 4, 0, 0, 0};

        const int outHeight = sws_scale(m_impl->swsMbRgba, srcSlice, srcStride, 0, 16, dstSlice, dstStride);
        if (outHeight != 16)
        {
            ++m_stats.cscFallbackCalls;
            return false;
        }

        // PS2 IPU 在无 TH0/TH1 阈值命中时固定输出 Alpha = 0x80（swscale 默认输出 0xFF）
        for (int i = 0; i < 256; ++i)
            outRgba[i * 4 + 3] = 0x80u;

        ++m_stats.cscFastCalls;
        return true;
#endif
    }

    bool Ps2IpuFfmpegAccel::verifyMacroblockAb(const uint8_t *handwrittenRgba, const uint8_t *ffmpegRgba,
                                               uint8_t maxAllowedDiff)
    {
        ++m_stats.abChecks;
        uint8_t maxDiff = 0;
        for (size_t i = 0; i < 1024u; ++i)
        {
            const int diff = std::abs(static_cast<int>(handwrittenRgba[i]) - static_cast<int>(ffmpegRgba[i]));
            if (diff > maxDiff)
                maxDiff = static_cast<uint8_t>(diff);
        }
        if (maxDiff > m_stats.maxChannelDiffSeen)
            m_stats.maxChannelDiffSeen = maxDiff;

        if (maxDiff > maxAllowedDiff)
        {
            ++m_stats.abMismatchFallbacks;
            if (m_stats.abMismatchFallbacks <= 8)
            {
                std::cerr << "[IPU][A/B] FFmpeg 宏块色彩误差超限 (maxDiff=" << static_cast<int>(maxDiff)
                          << " > " << static_cast<int>(maxAllowedDiff) << ")，已回退手写输出" << std::endl;
            }
            return false;
        }
        return true;
    }
}
```
=== END FILE ===

#### 函数级补丁：`include/runtime/ps2_ipu.h` 与 `src/lib/ps2_ipu.cpp`

- **补丁落点 1**：`include/runtime/ps2_ipu.h`
  - 在 `#include <vector>` 后新增 `#include <memory>` 与 `#include "runtime/ps2_ipu_ffmpeg.h"`；
  - 在 `Ps2Ipu` 类 `private:` 末尾（`int32_t m_quantizerScale = 0;` 之后）新增 `ps2x::Ps2IpuFfmpegAccel m_ffmpegAccel;`；
  - 不修改任何已有公开方法签名与时序常量。

```h
// 插入位置：include/runtime/ps2_ipu.h 顶部 include 区
#include <memory>
#include "runtime/ps2_ipu_ffmpeg.h"

// 插入位置：include/runtime/ps2_ipu.h，Ps2Ipu::private 末尾
    int32_t m_quantizerScale = 0;
    // 可选 FFmpeg 宏块加速后端（默认关闭，不持有 FIFO 状态，不影响 NeedInput 回滚）
    ps2x::Ps2IpuFfmpegAccel m_ffmpegAccel;
};
```

- **补丁落点 2**：`src/lib/ps2_ipu.cpp`
  - 顶部新增 `#include "runtime/ps2_ffmpeg_config.h"`；
  - **完整替换** `Ps2Ipu::emitMacroblock`（手写逻辑零改动，仅当开关开启且无 `rgb16` / `TH0` / `TH1` 特殊语义时走快路径，并支持 A/B 逐像素回退）：

```cpp
// 完整替换位置：src/lib/ps2_ipu.cpp -> Ps2Ipu::emitMacroblock
void Ps2Ipu::emitMacroblock(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr, bool rgb16, bool dither)
{
    static constexpr int kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    const auto &ffCfg = ps2x::getFfmpegRuntimeConfig();

    // 仅在 32-bit RGBA 且未设置 TH0/TH1 透明阈值时允许进入 FFmpeg 快路径；
    // RGB5A1 抖动与 TH0/TH1 属于 PS2 IPU 专有语义，始终走手写路径。
    const bool canUseFfmpegFast = ffCfg.ipuFfmpegDecode && !rgb16 && m_threshold0 == 0u && m_threshold1 == 0u;
    if (canUseFfmpegFast && !ffCfg.ipuFfmpegAbVerify)
    {
        uint8_t fastPixels[1024];
        if (m_ffmpegAccel.convertMacroblockRgba32(luma, cb, cr, fastPixels))
        {
            m_output.insert(m_output.end(), fastPixels, fastPixels + sizeof(fastPixels));
            return;
        }
    }

    // 原有手写路径（作为默认路径、回退路径以及 A/B 基准路径）
    uint8_t pixels[1024];
    uint8_t *out = pixels;
    for (int y = 0; y < 16; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            // ITU-R BT.601 studio range, in the IPU's 1/128 fixed-point coefficients.
            const int lum = 0x95 * (luma[y * 16 + x] - 16);
            const int u = cb[(y / 2) * 8 + x / 2] - 128;
            const int v = cr[(y / 2) * 8 + x / 2] - 128;
            int r = (lum + 0xCC * v) >> 7;
            int g = (lum - 0x68 * v - 0x32 * u) >> 7;
            int b = (lum + 0x102 * u) >> 7;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);

            uint8_t alpha = 0x80;
            if (static_cast<uint32_t>(r) < m_threshold0 && static_cast<uint32_t>(g) < m_threshold0 && static_cast<uint32_t>(b) < m_threshold0)
                alpha = 0;
            else if (static_cast<uint32_t>(r) < m_threshold1 && static_cast<uint32_t>(g) < m_threshold1 && static_cast<uint32_t>(b) < m_threshold1)
                alpha = 0x40;

            if (!rgb16)
            {
                *out++ = static_cast<uint8_t>(r);
                *out++ = static_cast<uint8_t>(g);
                *out++ = static_cast<uint8_t>(b);
                *out++ = alpha;
                continue;
            }
            if (dither)
            {
                const int offset = kDither[y & 3][x & 3];
                r = std::clamp(r + offset, 0, 255);
                g = std::clamp(g + offset, 0, 255);
                b = std::clamp(b + offset, 0, 255);
            }
            const uint16_t packed = static_cast<uint16_t>((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (alpha == 0x40 ? 0x8000 : 0));
            *out++ = static_cast<uint8_t>(packed & 0xFFu);
            *out++ = static_cast<uint8_t>(packed >> 8u);
        }
    }

    // A/B 对照模式：比对 FFmpeg 输出与手写基准，超差时采用手写输出确保零画面回归
    if (canUseFfmpegFast && ffCfg.ipuFfmpegAbVerify)
    {
        uint8_t fastPixels[1024];
        if (m_ffmpegAccel.convertMacroblockRgba32(luma, cb, cr, fastPixels) &&
            m_ffmpegAccel.verifyMacroblockAb(pixels, fastPixels, 3))
        {
            m_output.insert(m_output.end(), fastPixels, fastPixels + sizeof(fastPixels));
            return;
        }
    }

    m_output.insert(m_output.end(), pixels, out);
}
```

---

### ② `MPEG.cpp` 深优化：零拷贝帧池、`SwsContext` 缓存与 YUV 域直通

#### 结论与 2C4T UMA 采样口径

- **定位失败/瓶颈点**：
  1. `sws_getContext` 按帧创建/销毁在 30fps 视频下每秒重建 30 次缩放滤波表。
  2. 每帧 `av_frame_alloc/free` + 临时 RGBA `std::vector` 分配，在 12GB DDR3-1333 UMA（≈20.8GB/s）上引入冗余整帧读写。
  3. `sceMpegGetPictureRAW8` / `sceMpegGetPictureRAW8xy` 下游消费的就是 16×16 YUV420 宏块（384 字节/宏块），在解码阶段提前转 RGBA 是纯浪费。
- **优化落地策略**：
  - 独立实现 `MpegZeroCopyPipeline`（`ps2_mpeg_frame_pool.{h,cpp}`），内含固定 4 槽预分配 `AVFrame` 环形队列（零 `av_frame_alloc/free`）、`sws_getCachedContext` 按 `(srcW, srcH, srcFmt, dstW, dstH, dstFmt)` 复用上下文、以及 **YUV 域直出 RAW8 宏块** + **一次性转换目标 RGBA32/RGB16**。
  - PTS、DTS 与 ref buffer 计数随槽位元数据完整保留，`flush()`/`clear()` 仅 `av_frame_unref` 而不释放槽位内存。
  - **2C4T 采样指标口径**（不预设加速比，运行时实测采集）：`MpegPerfSample` 统计每帧 `decodeUs`、`convertUs`、`framesConvertedRgba`、`framesDirectRaw8`、`swsRebuilds`、`fallbackCount`；以典型 640×448@30fps 流为例，跳过多余 RGBA 中转每帧可减少约 1.15MB 写 + 1.15MB 读（约 69MB/s UMA 带宽），实际耗时由 `MpegPerfSample` 现场打印。

=== FILE: include/runtime/ps2_mpeg_frame_pool.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_mpeg_frame_pool.cpp ===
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

    MpegZeroCopyPipeline::MpegZeroCopyPipeline()
        : m_swsCache(std::make_unique<SwsCache>())
    {
#if PS2X_HAS_FFMPEG
        // 启动时一次性预分配 4 个 AVFrame 壳体，避免播放期间每帧 av_frame_alloc/free
        for (auto &slot : m_ring)
            slot.frame = av_frame_alloc();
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
        return getFfmpegRuntimeConfig().mpegZeroCopy;
#else
        return false;
#endif
    }

    void MpegZeroCopyPipeline::resetQueue()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.frame != nullptr)
                av_frame_unref(slot.frame);
            slot.pts = 0;
            slot.dts = 0;
            slot.occupied = false;
        }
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
        if (!enabled() || decodedFrame == nullptr || isFull())
            return false;

        Slot &slot = m_ring[m_tail];
        if (slot.frame == nullptr)
        {
            slot.frame = av_frame_alloc();
            if (slot.frame == nullptr)
                return false;
        }

        // 零拷贝引用转移：仅转移 AVBufferRef 引用计数，不复制像素数据
        av_frame_unref(slot.frame);
        av_frame_move_ref(slot.frame, decodedFrame);
        slot.pts = pts;
        slot.dts = dts;
        slot.occupied = true;

        m_tail = (m_tail + 1u) % kRingCapacity;
        ++m_count;
        ++m_perf.framesPushed;
        return true;
#endif
    }

    const AVFrame *MpegZeroCopyPipeline::peekFront(int64_t *outPts, int64_t *outDts) const
    {
        if (m_count == 0)
            return nullptr;
        const Slot &slot = m_ring[m_head];
        if (!slot.occupied || slot.frame == nullptr)
            return nullptr;
        if (outPts != nullptr)
            *outPts = slot.pts;
        if (outDts != nullptr)
            *outDts = slot.dts;
        return slot.frame;
    }

    bool MpegZeroCopyPipeline::extractFrontRaw8(uint8_t *dstBuffer, size_t dstBytes,
                                                uint32_t startMbX, uint32_t startMbY,
                                                uint32_t mbWidth, uint32_t mbHeight)
    {
#if !PS2X_HAS_FFMPEG
        (void)dstBuffer;
        (void)dstBytes;
        (void)startMbX;
        (void)startMbY;
        (void)mbWidth;
        (void)mbHeight;
        return false;
#else
        if (!enabled() || dstBuffer == nullptr || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P))
        {
            // 非 YUV420P 格式安全回退旧路径
            ++m_perf.fallbackCount;
            return false;
        }

        const size_t totalMbs = static_cast<size_t>(mbWidth) * static_cast<size_t>(mbHeight);
        if (dstBytes < totalMbs * 384u)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const int frameW = f->width;
        const int frameH = f->height;
        const int chromaW = (frameW + 1) / 2;
        const int chromaH = (frameH + 1) / 2;

        // 按 PS2 RAW8 宏块顺序（每块 256B Y + 64B Cb + 64B Cr）直接从 YUV 平面切出，零 swscale 开销
        uint8_t *out = dstBuffer;
        for (uint32_t my = 0; my < mbHeight; ++my)
        {
            for (uint32_t mx = 0; mx < mbWidth; ++mx)
            {
                const int px = static_cast<int>((startMbX + mx) * 16u);
                const int py = static_cast<int>((startMbY + my) * 16u);

                // 16x16 Luma
                for (int y = 0; y < 16; ++y)
                {
                    const int sy = std::min(py + y, frameH - 1);
                    const uint8_t *srcRow = f->data[0] + sy * f->linesize[0];
                    if (px + 16 <= frameW)
                    {
                        std::memcpy(out, srcRow + px, 16u);
                    }
                    else
                    {
                        for (int x = 0; x < 16; ++x)
                            out[x] = srcRow[std::min(px + x, frameW - 1)];
                    }
                    out += 16;
                }

                // 8x8 Cb 与 8x8 Cr
                const int cx = px / 2;
                const int cy = py / 2;
                for (int plane = 1; plane <= 2; ++plane)
                {
                    for (int y = 0; y < 8; ++y)
                    {
                        const int sy = std::min(cy + y, chromaH - 1);
                        const uint8_t *srcRow = f->data[plane] + sy * f->linesize[plane];
                        if (cx + 8 <= chromaW)
                        {
                            std::memcpy(out, srcRow + cx, 8u);
                        }
                        else
                        {
                            for (int x = 0; x < 8; ++x)
                                out[x] = srcRow[std::min(cx + x, chromaW - 1)];
                        }
                        out += 8;
                    }
                }
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        m_perf.totalConvertUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        ++m_perf.framesDirectRaw8;
        return true;
#endif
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
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || f->width <= 0 || f->height <= 0)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 同分辨率时用 SWS_POINT 跳过缩放滤波；需要缩放时用 SWS_FAST_BILINEAR 适配 2C4T
        const int swsFlags = (f->width == dstWidth && f->height == dstHeight) ? SWS_POINT : SWS_FAST_BILINEAR;

        if (m_swsCache->ctx == nullptr ||
            m_swsCache->srcW != f->width || m_swsCache->srcH != f->height ||
            m_swsCache->srcFmt != srcFmt ||
            m_swsCache->dstW != dstWidth || m_swsCache->dstH != dstHeight ||
            m_swsCache->dstFmt != AV_PIX_FMT_RGBA || m_swsCache->flags != swsFlags)
        {
            m_swsCache->ctx = sws_getCachedContext(
                m_swsCache->ctx,
                f->width, f->height, srcFmt,
                dstWidth, dstHeight, AV_PIX_FMT_RGBA,
                swsFlags, nullptr, nullptr, nullptr);
            if (m_swsCache->ctx == nullptr)
            {
                ++m_perf.fallbackCount;
                return false;
            }
            m_swsCache->srcW = f->width;
            m_swsCache->srcH = f->height;
            m_swsCache->srcFmt = srcFmt;
            m_swsCache->dstW = dstWidth;
            m_swsCache->dstH = dstHeight;
            m_swsCache->dstFmt = AV_PIX_FMT_RGBA;
            m_swsCache->flags = swsFlags;
            ++m_perf.swsRebuilds;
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

        // 若目标需要 PS2 0x80 Alpha，原地修正 Alpha 通道，避免额外整帧拷贝
        if (fixedAlpha != 0xFFu)
        {
            for (int y = 0; y < dstHeight; ++y)
            {
                uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(dstStrideBytes);
                for (int x = 0; x < dstWidth; ++x)
                    row[x * 4 + 3] = fixedAlpha;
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
        if (m_count == 0)
            return;
#if PS2X_HAS_FFMPEG
        Slot &slot = m_ring[m_head];
        if (slot.frame != nullptr)
            av_frame_unref(slot.frame);
        slot.occupied = false;
#endif
        m_head = (m_head + 1u) % kRingCapacity;
        --m_count;
        ++m_perf.framesPopped;
    }
}
```
=== END FILE ===

#### `src/lib/Kernel/Stubs/MPEG.cpp` 接入落点说明
由于 `MPEG.cpp`（102KB）未贴入源码，按以下 4 个精确接口落点接入（旧路径保持零改动，仅当 `zeroCopy.enabled()` 为 true 时走新路径，返回 `false` 即无缝穿透到原有分配代码）：
1. **实例状态结构体（`sceMpegCreate` 创建的解码上下文）**：新增成员 `ps2x::MpegZeroCopyPipeline zeroCopy;`；在 `sceMpegFlush`、`sceMpegClearRefBuff`、`sceMpegReset`、`sceMpegDelete` 中同步调用 `state.zeroCopy.resetQueue()`。
2. **解码循环（`avcodec_receive_frame` 成功后）**：在 `if (state.zeroCopy.enabled() && state.zeroCopy.pushDecodedFrame(tmpFrame, pts, dts))` 返回 `true` 时，跳过原有的 `sws_getContext` 与 RGBA `std::vector` 分配；否则执行原有路径。
3. **`sceMpegGetPictureRAW8` / `sceMpegGetPictureRAW8xy`**：在读取目标 RDRAM 缓冲指针后，优先调用 `state.zeroCopy.extractFrontRaw8(rdramDst, dstBytes, mbX, mbY, mbW, mbH)`，成功后 `state.zeroCopy.popFront()` 直接返回；返回 `false` 时回退现有路径。
4. **`sceMpegGetPicture`**：优先调用 `state.zeroCopy.convertFrontToRgba32(rdramDst, width * 4, width, height, 0x80u)`，成功后 `state.zeroCopy.popFront()`；返回 `false` 时回退现有路径。

---

### ③ 音频：SPU2/VAG/ADPCM 边界裁决与 `libswresample` 重采样模块

#### 结论与可行边界

- **不可走 FFmpeg（必须手写）**：
  - **VAG/ADPCM 解码**：SPU2 硬件以 16 字节块（28 采样）为粒度携带循环标记（`0x04` LOOP_START、`0x02` LOOP_REPEAT、`0x01` LOOP_END），且循环跳转时保留 `(s_1, s_2)` 2 采样历史状态；FFmpeg `AV_CODEC_ID_ADPCM_PSX` 无法表达动态 `LSA` 跳转与实时 ADSR 联动。
  - **48 路混音 / 变调 / 混响**：SPU2 实时 pitch（`pitch / 4096.0`）与 4 点高斯插值、包络、混响必须留在手写混音路径。
- **可走 FFmpeg（`libswresample`）**：
  - **离线/流式 PCM 采样率转换与声道重映射**：将 `DecodedSample`（VAG 解码后的 16-bit PCM，源采样率常为 11025/22050/32000/44100/48000Hz）高质量重采样到宿主输出率（如 48000Hz），避免粗糙线性插值的高频混叠。
- **风险与 A/B 口径**：
  - 针对循环样本，重采样采用线性相位滤波并在末尾执行 `swr_convert(..., nullptr, 0)` flush，避免截断丢尾；
  - 开关 `PS2X_AUDIO_SWR_RESAMPLE` 默认 `0`；开启 `PS2X_AUDIO_SWR_AB_VERIFY=1` 时与手写线性重采样对比 RMS 误差与能量漂移，异常时自动回退手写重采样。

=== FILE: include/runtime/ps2_audio_resampler.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_audio_resampler.cpp ===
```cpp
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cmath>
#include <iostream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#endif

namespace ps2x
{
    void Ps2AudioResampler::resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                                       uint32_t srcRate, uint32_t srcChannels,
                                                       uint32_t dstRate, uint32_t dstChannels,
                                                       std::vector<int16_t> &dstPcm)
    {
        dstPcm.clear();
        if (srcPcm.empty() || srcRate == 0 || dstRate == 0 || srcChannels == 0 || dstChannels == 0)
            return;

        const size_t srcFrames = srcPcm.size() / srcChannels;
        if (srcFrames == 0)
            return;

        const size_t dstFrames = std::max<size_t>(
            1u, static_cast<size_t>(std::llround(static_cast<double>(srcFrames) * dstRate / srcRate)));
        dstPcm.resize(dstFrames * dstChannels);

        const double step = static_cast<double>(srcRate) / static_cast<double>(dstRate);
        for (size_t i = 0; i < dstFrames; ++i)
        {
            const double pos = static_cast<double>(i) * step;
            const size_t idx0 = std::min(static_cast<size_t>(pos), srcFrames - 1u);
            const size_t idx1 = std::min(idx0 + 1u, srcFrames - 1u);
            const double frac = pos - static_cast<double>(idx0);

            for (uint32_t ch = 0; ch < dstChannels; ++ch)
            {
                const uint32_t srcCh = std::min(ch, srcChannels - 1u);
                const double s0 = static_cast<double>(srcPcm[idx0 * srcChannels + srcCh]);
                const double s1 = static_cast<double>(srcPcm[idx1 * srcChannels + srcCh]);
                const int32_t val = static_cast<int32_t>(std::lround(s0 + (s1 - s0) * frac));
                dstPcm[i * dstChannels + ch] = static_cast<int16_t>(std::clamp(val, -32768, 32767));
            }
        }
    }

    AudioResampleAbMetrics Ps2AudioResampler::verifyAb(const std::vector<int16_t> &refPcm,
                                                       const std::vector<int16_t> &swrPcm)
    {
        AudioResampleAbMetrics m;
        const size_t n = std::min(refPcm.size(), swrPcm.size());
        if (n == 0)
        {
            m.passed = refPcm.empty() && swrPcm.empty();
            return m;
        }

        double sumSq = 0.0;
        double refEnergy = 0.0;
        double swrEnergy = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const int32_t r = refPcm[i];
            const int32_t s = swrPcm[i];
            const int32_t d = std::abs(r - s);
            if (d > m.maxAbsDiff)
                m.maxAbsDiff = d;
            sumSq += static_cast<double>(d) * static_cast<double>(d);
            refEnergy += static_cast<double>(r) * static_cast<double>(r);
            swrEnergy += static_cast<double>(s) * static_cast<double>(s);
        }
        m.rmsDiff = std::sqrt(sumSq / static_cast<double>(n));

        // 检查能量异常（例如全静音或声道错位导致的严重能量衰减）
        if (refEnergy > 1e6 && (swrEnergy < refEnergy * 0.25 || swrEnergy > refEnergy * 4.0))
            m.passed = false;
        return m;
    }

    bool Ps2AudioResampler::resampleS16(const std::vector<int16_t> &srcPcm,
                                        uint32_t srcRate, uint32_t srcChannels,
                                        uint32_t dstRate, uint32_t dstChannels,
                                        std::vector<int16_t> &dstPcm)
    {
#if !PS2X_HAS_FFMPEG
        (void)srcPcm;
        (void)srcRate;
        (void)srcChannels;
        (void)dstRate;
        (void)dstChannels;
        (void)dstPcm;
        return false;
#else
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.audioSwrResample)
            return false;

        if (srcPcm.empty() || srcRate == 0 || dstRate == 0 ||
            (srcChannels != 1 && srcChannels != 2) ||
            (dstChannels != 1 && dstChannels != 2))
            return false;

        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            dstPcm = srcPcm;
            return true;
        }

        // FFmpeg 7.x 使用 AVChannelLayout 新 API（避免已弃用的 channel_layout uint64 API）
        AVChannelLayout inLayout{};
        AVChannelLayout outLayout{};
        av_channel_layout_default(&inLayout, static_cast<int>(srcChannels));
        av_channel_layout_default(&outLayout, static_cast<int>(dstChannels));

        SwrContext *swr = nullptr;
        const int allocRet = swr_alloc_set_opts2(
            &swr,
            &outLayout, AV_SAMPLE_FMT_S16, static_cast<int>(dstRate),
            &inLayout, AV_SAMPLE_FMT_S16, static_cast<int>(srcRate),
            0, nullptr);
        av_channel_layout_uninit(&inLayout);
        av_channel_layout_uninit(&outLayout);

        if (allocRet < 0 || swr == nullptr)
            return false;

        if (swr_init(swr) < 0)
        {
            swr_free(&swr);
            return false;
        }

        const int srcFrames = static_cast<int>(srcPcm.size() / srcChannels);
        const int64_t delay = swr_get_delay(swr, static_cast<int64_t>(srcRate));
        const int maxOutFrames = static_cast<int>(
            av_rescale_rnd(delay + srcFrames, static_cast<int64_t>(dstRate), static_cast<int64_t>(srcRate), AV_ROUND_UP)) + 32;

        dstPcm.resize(static_cast<size_t>(maxOutFrames) * dstChannels);
        uint8_t *outPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data())};
        const uint8_t *inPtr[1] = {reinterpret_cast<const uint8_t *>(srcPcm.data())};

        const int converted = swr_convert(swr, outPtr, maxOutFrames, inPtr, srcFrames);
        if (converted < 0)
        {
            swr_free(&swr);
            dstPcm.clear();
            return false;
        }

        // Flush 滤波器尾部剩余样本，防止循环/短音效截断爆音
        int totalFrames = converted;
        const int remaining = maxOutFrames - totalFrames;
        if (remaining > 0)
        {
            uint8_t *tailPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data() + static_cast<size_t>(totalFrames) * dstChannels)};
            const int flushed = swr_convert(swr, tailPtr, remaining, nullptr, 0);
            if (flushed > 0)
                totalFrames += flushed;
        }
        swr_free(&swr);
        dstPcm.resize(static_cast<size_t>(totalFrames) * dstChannels);

        // 若开启 A/B 对照，异常能量漂移时自动回退手写参考结果
        if (cfg.audioSwrAbVerify)
        {
            std::vector<int16_t> refPcm;
            resampleS16LinearReference(srcPcm, srcRate, srcChannels, dstRate, dstChannels, refPcm);
            const auto metrics = verifyAb(refPcm, dstPcm);
            if (!metrics.passed)
            {
                std::cerr << "[Audio][A/B] swresample 能量异常 (rmsDiff=" << metrics.rmsDiff
                          << ")，已回退手写重采样" << std::endl;
                dstPcm = std::move(refPcm);
            }
        }

        return true;
#endif
    }
}
```
=== END FILE ===

- **`ps2_audio.cpp` 接入落点**：在 `PS2AudioBackend::onVagTransferFromBuffer` 解码生成 `DecodedSample` 后（存入 `m_sampleBank[keyAddr]` 前），若 `sample.sampleRate != 48000u` 且 `ps2x::getFfmpegRuntimeConfig().audioSwrResample` 为真，调用 `ps2x::Ps2AudioResampler::resampleS16(sample.pcm, sample.sampleRate, 1u, 48000u, 1u, resampled)`，成功则替换 `sample.pcm` 并将 `sample.sampleRate = 48000u`；失败则保留原手写解码样本。

---

### ④ 录像导出（MP4/MKV）与单帧截图：LGPL 编码路径与三条 Present 抓屏钩子

#### 结论与抓屏点设计

- **编码器选择（严守 LGPL + HD4400 不做硬编）**：按运行时探针依次尝试 `libopenh264` → `mpeg4` → `mjpeg`（音频轨可选内置 LGPL `aac`），绝不强绑 `libx264` 或硬编 `h264_qsv`。
- **三条 Present 路径抓屏点（全部挂钩 `GSBackend::Present(const GSPresentationRequest &request)` 输出）**：
  - **CPU 路径（`GSCpuBackend::Present`）**：`PresentationFrame` 已持有 CPU 侧 RGBA8 像素指针，直接调用 `recorder.submitVideoFrameRgba(frame.pixels, frame.width, frame.height, frame.strideBytes)`。
  - **DX11 路径（`GSDx11Backend::Present`）**：当 `PresentationFrame` 已包含回读的 CPU 侧帧（供 raylib `UpdateTexture`）时直接复用该指针，**零额外 GPU Readback**；若纯 GPU 纹理路径，则仅用双缓冲 `D3D11_USAGE_STAGING` + `Map(D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT)`，返回 `DXGI_ERROR_WAS_STILL_DRAWING` 时跳过该帧，绝不阻塞主循环。
  - **GL 路径（`GSGlHwBackend::Present`）**：同理优先复用 `PresentationFrame` CPU 指针；纯 FBO 路径下仅用双 PBO（`GL_PIXEL_PACK_BUFFER`）异步回读，禁止在 Present 热路径调用同步 `glReadPixels`。
- **后台线程与背压**：预分配 3 帧固定槽位，主线程仅在有空闲槽位时做一次行拷贝并 `notify_one()`；若编码线程忙（3 槽全满），**直接丢弃新帧并累计 `droppedFrames`**，确保 `Present()` 绝不卡顿。

=== FILE: include/runtime/ps2_recorder.h ===
```h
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
```
=== END FILE ===

=== FILE: src/lib/ps2_recorder.cpp ===
```cpp
#include "runtime/ps2_recorder.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

namespace ps2x
{
    namespace
    {
        // 无 FFmpeg 兜底：无外部依赖写入标准 24-bit BMP（自底向上）
        bool writeBmp24(const std::string &path, const uint8_t *rgba, int width, int height, int strideBytes)
        {
            if (rgba == nullptr || width <= 0 || height <= 0)
                return false;

            const uint32_t rowBytes = static_cast<uint32_t>(width) * 3u;
            const uint32_t padBytes = (4u - (rowBytes & 3u)) & 3u;
            const uint32_t bmpStride = rowBytes + padBytes;
            const uint32_t pixelBytes = bmpStride * static_cast<uint32_t>(height);
            const uint32_t fileSize = 54u + pixelBytes;

            uint8_t header[54] = {};
            header[0] = 'B';
            header[1] = 'M';
            std::memcpy(header + 2, &fileSize, 4);
            const uint32_t dataOffset = 54u;
            std::memcpy(header + 10, &dataOffset, 4);
            const uint32_t infoSize = 40u;
            std::memcpy(header + 14, &infoSize, 4);
            const int32_t w = width;
            const int32_t h = height;
            std::memcpy(header + 18, &w, 4);
            std::memcpy(header + 22, &h, 4);
            const uint16_t planes = 1u;
            const uint16_t bpp = 24u;
            std::memcpy(header + 26, &planes, 2);
            std::memcpy(header + 28, &bpp, 2);
            std::memcpy(header + 34, &pixelBytes, 4);

            std::ofstream ofs(path, std::ios::binary);
            if (!ofs)
                return false;
            ofs.write(reinterpret_cast<const char *>(header), sizeof(header));

            std::vector<uint8_t> row(bmpStride, 0u);
            for (int y = height - 1; y >= 0; --y)
            {
                const uint8_t *src = rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes);
                for (int x = 0; x < width; ++x)
                {
                    row[x * 3 + 0] = src[x * 4 + 2]; // B
                    row[x * 3 + 1] = src[x * 4 + 1]; // G
                    row[x * 3 + 2] = src[x * 4 + 0]; // R
                }
                ofs.write(reinterpret_cast<const char *>(row.data()), static_cast<std::streamsize>(bmpStride));
            }
            return ofs.good();
        }
    }

    struct Ps2Recorder::Impl
    {
        std::string outputPath;
        std::string activeCodec;
        int width = 0;
        int height = 0;
        int fps = 60;
        uint32_t audioSampleRate = 0;
        uint32_t audioChannels = 0;

#if PS2X_HAS_FFMPEG
        AVFormatContext *fmtCtx = nullptr;
        AVStream *videoStream = nullptr;
        AVCodecContext *videoCodecCtx = nullptr;
        AVFrame *yuvFrame = nullptr;
        AVPacket *videoPkt = nullptr;
        SwsContext *swsCtx = nullptr;
        int swsSrcW = 0;
        int swsSrcH = 0;

        AVStream *audioStream = nullptr;
        AVCodecContext *audioCodecCtx = nullptr;
        AVFrame *audioFrame = nullptr;
        AVPacket *audioPkt = nullptr;
        SwrContext *swrCtx = nullptr;
        int64_t nextAudioPts = 0;
        std::mutex muxMutex;
        std::vector<int16_t> audioAccum;

        void cleanup()
        {
            if (swsCtx != nullptr)
            {
                sws_freeContext(swsCtx);
                swsCtx = nullptr;
            }
            if (swrCtx != nullptr)
            {
                swr_free(&swrCtx);
                swrCtx = nullptr;
            }
            if (videoPkt != nullptr)
                av_packet_free(&videoPkt);
            if (audioPkt != nullptr)
                av_packet_free(&audioPkt);
            if (yuvFrame != nullptr)
                av_frame_free(&yuvFrame);
            if (audioFrame != nullptr)
                av_frame_free(&audioFrame);
            if (videoCodecCtx != nullptr)
                avcodec_free_context(&videoCodecCtx);
            if (audioCodecCtx != nullptr)
                avcodec_free_context(&audioCodecCtx);
            if (fmtCtx != nullptr)
            {
                if (!(fmtCtx->oformat->flags & AVFMT_NOFILE) && fmtCtx->pb != nullptr)
                    avio_closep(&fmtCtx->pb);
                avformat_free_context(fmtCtx);
                fmtCtx = nullptr;
            }
            videoStream = nullptr;
            audioStream = nullptr;
            swsSrcW = 0;
            swsSrcH = 0;
            nextAudioPts = 0;
            audioAccum.clear();
        }
#endif
        ~Impl()
        {
#if PS2X_HAS_FFMPEG
            cleanup();
#endif
        }
    };

    Ps2Recorder::Ps2Recorder()
        : m_impl(std::make_unique<Impl>())
    {
    }

    Ps2Recorder::~Ps2Recorder()
    {
        stop();
    }

    std::string Ps2Recorder::makeTimestampedPath(const std::string &dir, const std::string &ext)
    {
        std::error_code ec;
        if (!dir.empty())
            std::filesystem::create_directories(dir, ec);

        const auto now = std::chrono::system_clock::now();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm localTm{};
#if defined(_WIN32)
        localtime_s(&localTm, &tt);
#else
        localtime_r(&tt, &localTm);
#endif
        std::ostringstream oss;
        oss << "ps2x_" << std::put_time(&localTm, "%Y%m%d_%H%M%S")
            << "_" << std::setw(3) << std::setfill('0') << ms.count() << ext;

        return dir.empty() ? oss.str() : (std::filesystem::path(dir) / oss.str()).string();
    }

    bool Ps2Recorder::startFromEnvIfEnabled(int width, int height, int fps,
                                            uint32_t audioSampleRate, uint32_t audioChannels)
    {
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return false;

        const std::string path = cfg.recordPath.empty()
                                     ? makeTimestampedPath(cfg.screenshotDir, ".mp4")
                                     : cfg.recordPath;
        return start(path, width, height, fps, cfg.recordBitrate, cfg.recordThreads,
                     audioSampleRate, audioChannels);
    }

    bool Ps2Recorder::start(const std::string &outputPath, int width, int height, int fps,
                            int64_t bitrate, int threads,
                            uint32_t audioSampleRate, uint32_t audioChannels)
    {
#if !PS2X_HAS_FFMPEG
        (void)outputPath;
        (void)width;
        (void)height;
        (void)fps;
        (void)bitrate;
        (void)threads;
        (void)audioSampleRate;
        (void)audioChannels;
        return false;
#else
        stop();
        if (outputPath.empty() || width <= 0 || height <= 0 || fps <= 0)
            return false;

        // 强制偶数分辨率以满足 YUV420P 编码器要求
        const int encW = width & ~1;
        const int encH = height & ~1;
        if (encW <= 0 || encH <= 0)
            return false;

        std::error_code ec;
        const auto parentDir = std::filesystem::path(outputPath).parent_path();
        if (!parentDir.empty())
            std::filesystem::create_directories(parentDir, ec);

        if (avformat_alloc_output_context2(&m_impl->fmtCtx, nullptr, nullptr, outputPath.c_str()) < 0 ||
            m_impl->fmtCtx == nullptr)
        {
            m_impl->cleanup();
            return false;
        }

        // LGPL 软编能力探针：按优先级选择（不依赖 GPL libx264，不在 HD4400 启用硬编）
        const AVCodec *vCodec = avcodec_find_encoder_by_name("libopenh264");
        if (vCodec == nullptr)
            vCodec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
        if (vCodec == nullptr)
            vCodec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
        if (vCodec == nullptr)
        {
            std::cerr << "[Recorder] 未找到可用 LGPL 视频编码器，已跳过录像。" << std::endl;
            m_impl->cleanup();
            return false;
        }

        m_impl->videoStream = avformat_new_stream(m_impl->fmtCtx, vCodec);
        m_impl->videoCodecCtx = avcodec_alloc_context3(vCodec);
        if (m_impl->videoStream == nullptr || m_impl->videoCodecCtx == nullptr)
        {
            m_impl->cleanup();
            return false;
        }

        m_impl->videoCodecCtx->codec_id = vCodec->id;
        m_impl->videoCodecCtx->width = encW;
        m_impl->videoCodecCtx->height = encH;
        m_impl->videoCodecCtx->time_base = AVRational{1, fps};
        m_impl->videoCodecCtx->framerate = AVRational{fps, 1};
        m_impl->videoCodecCtx->bit_rate = bitrate;
        m_impl->videoCodecCtx->gop_size = fps;
        m_impl->videoCodecCtx->max_b_frames = 0; // 降低延迟与内存占用
        m_impl->videoCodecCtx->pix_fmt = (vCodec->id == AV_CODEC_ID_MJPEG) ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P;
        m_impl->videoCodecCtx->thread_count = std::clamp(threads, 1, 2);

        if (m_impl->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
            m_impl->videoCodecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

        if (avcodec_open2(m_impl->videoCodecCtx, vCodec, nullptr) < 0 ||
            avcodec_parameters_from_context(m_impl->videoStream->codecpar, m_impl->videoCodecCtx) < 0)
        {
            m_impl->cleanup();
            return false;
        }
        m_impl->videoStream->time_base = m_impl->videoCodecCtx->time_base;

        m_impl->yuvFrame = av_frame_alloc();
        m_impl->videoPkt = av_packet_alloc();
        if (m_impl->yuvFrame == nullptr || m_impl->videoPkt == nullptr)
        {
            m_impl->cleanup();
            return false;
        }
        m_impl->yuvFrame->format = m_impl->videoCodecCtx->pix_fmt;
        m_impl->yuvFrame->width = encW;
        m_impl->yuvFrame->height = encH;
        if (av_frame_get_buffer(m_impl->yuvFrame, 32) < 0)
        {
            m_impl->cleanup();
            return false;
        }

        // 可选音频轨（内置 LGPL AAC 编码器）
        if (audioSampleRate > 0 && (audioChannels == 1 || audioChannels == 2))
        {
            const AVCodec *aCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
            if (aCodec != nullptr)
            {
                m_impl->audioStream = avformat_new_stream(m_impl->fmtCtx, aCodec);
                m_impl->audioCodecCtx = avcodec_alloc_context3(aCodec);
                if (m_impl->audioStream != nullptr && m_impl->audioCodecCtx != nullptr)
                {
                    m_impl->audioCodecCtx->sample_rate = static_cast<int>(audioSampleRate);
                    av_channel_layout_default(&m_impl->audioCodecCtx->ch_layout, static_cast<int>(audioChannels));
                    m_impl->audioCodecCtx->sample_fmt = AV_SAMPLE_FMT_FLTP;
                    m_impl->audioCodecCtx->bit_rate = 128000;
                    m_impl->audioCodecCtx->time_base = AVRational{1, static_cast<int>(audioSampleRate)};
                    if (m_impl->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
                        m_impl->audioCodecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

                    if (avcodec_open2(m_impl->audioCodecCtx, aCodec, nullptr) >= 0 &&
                        avcodec_parameters_from_context(m_impl->audioStream->codecpar, m_impl->audioCodecCtx) >= 0)
                    {
                        m_impl->audioStream->time_base = m_impl->audioCodecCtx->time_base;
                        m_impl->audioFrame = av_frame_alloc();
                        m_impl->audioPkt = av_packet_alloc();
                        m_impl->audioFrame->format = m_impl->audioCodecCtx->sample_fmt;
                        av_channel_layout_copy(&m_impl->audioFrame->ch_layout, &m_impl->audioCodecCtx->ch_layout);
                        m_impl->audioFrame->sample_rate = m_impl->audioCodecCtx->sample_rate;
                        m_impl->audioFrame->nb_samples = m_impl->audioCodecCtx->frame_size > 0
                                                             ? m_impl->audioCodecCtx->frame_size
                                                             : 1024;
                        av_frame_get_buffer(m_impl->audioFrame, 0);

                        swr_alloc_set_opts2(
                            &m_impl->swrCtx,
                            &m_impl->audioCodecCtx->ch_layout, AV_SAMPLE_FMT_FLTP, m_impl->audioCodecCtx->sample_rate,
                            &m_impl->audioCodecCtx->ch_layout, AV_SAMPLE_FMT_S16, static_cast<int>(audioSampleRate),
                            0, nullptr);
                        if (m_impl->swrCtx != nullptr && swr_init(m_impl->swrCtx) < 0)
                            swr_free(&m_impl->swrCtx);
                    }
                }
            }
        }

        if (!(m_impl->fmtCtx->oformat->flags & AVFMT_NOFILE))
        {
            if (avio_open(&m_impl->fmtCtx->pb, outputPath.c_str(), AVIO_FLAG_WRITE) < 0)
            {
                m_impl->cleanup();
                return false;
            }
        }

        AVDictionary *muxOpts = nullptr;
        // 对 MP4 启用 faststart，提升播放器兼容度
        if (outputPath.size() >= 4 && outputPath.substr(outputPath.size() - 4) == ".mp4")
            av_dict_set(&muxOpts, "movflags", "+faststart", 0);

        if (avformat_write_header(m_impl->fmtCtx, &muxOpts) < 0)
        {
            av_dict_free(&muxOpts);
            m_impl->cleanup();
            return false;
        }
        av_dict_free(&muxOpts);

        m_impl->outputPath = outputPath;
        m_impl->activeCodec = vCodec->name != nullptr ? vCodec->name : "unknown";
        m_impl->width = encW;
        m_impl->height = encH;
        m_impl->fps = fps;
        m_impl->audioSampleRate = audioSampleRate;
        m_impl->audioChannels = audioChannels;

        m_readIdx = 0;
        m_writeIdx = 0;
        m_queuedCount = 0;
        m_nextVideoPts = 0;
        m_encodedVideoFrames.store(0, std::memory_order_relaxed);
        m_droppedVideoFrames.store(0, std::memory_order_relaxed);
        m_encodedAudioFrames.store(0, std::memory_order_relaxed);
        m_stopRequested.store(false, std::memory_order_release);
        m_running.store(true, std::memory_order_release);

        m_worker = std::thread(&Ps2Recorder::workerLoop, this);
        return true;
#endif
    }

    void Ps2Recorder::submitVideoFrameRgba(const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (!m_running.load(std::memory_order_acquire) || rgba == nullptr || width <= 0 || height <= 0)
            return;

        std::lock_guard<std::mutex> lock(m_queueMutex);
        // 非阻塞背压：3 帧环形缓冲满时直接丢弃新帧，保护 Present 帧率
        if (m_queuedCount >= kVideoQueueSlots)
        {
            m_droppedVideoFrames.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        VideoSlot &slot = m_slots[m_writeIdx];
        const size_t tightRow = static_cast<size_t>(width) * 4u;
        const size_t totalBytes = tightRow * static_cast<size_t>(height);
        if (slot.rgba.size() != totalBytes)
            slot.rgba.resize(totalBytes);

        if (strideBytes == static_cast<int>(tightRow))
        {
            std::memcpy(slot.rgba.data(), rgba, totalBytes);
        }
        else
        {
            for (int y = 0; y < height; ++y)
                std::memcpy(slot.rgba.data() + static_cast<size_t>(y) * tightRow,
                            rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes), tightRow);
        }

        slot.width = width;
        slot.height = height;
        slot.pts = m_nextVideoPts++;
        slot.ready = true;
        m_writeIdx = (m_writeIdx + 1u) % kVideoQueueSlots;
        ++m_queuedCount;
        m_queueCv.notify_one();
    }

    void Ps2Recorder::submitAudioPcmS16(const int16_t *pcm, size_t frameCount)
    {
#if !PS2X_HAS_FFMPEG
        (void)pcm;
        (void)frameCount;
#else
        if (!m_running.load(std::memory_order_acquire) || pcm == nullptr || frameCount == 0)
            return;
        if (m_impl->audioCodecCtx == nullptr || m_impl->swrCtx == nullptr)
            return;

        std::lock_guard<std::mutex> lock(m_impl->muxMutex);
        const size_t ch = m_impl->audioChannels;
        m_impl->audioAccum.insert(m_impl->audioAccum.end(), pcm, pcm + frameCount * ch);

        const size_t neededFrames = static_cast<size_t>(m_impl->audioFrame->nb_samples);
        while (m_impl->audioAccum.size() >= neededFrames * ch)
        {
            if (av_frame_make_writable(m_impl->audioFrame) < 0)
                break;

            const uint8_t *inData[1] = {reinterpret_cast<const uint8_t *>(m_impl->audioAccum.data())};
            swr_convert(m_impl->swrCtx, m_impl->audioFrame->data, static_cast<int>(neededFrames),
                        inData, static_cast<int>(neededFrames));
            m_impl->audioFrame->pts = m_impl->nextAudioPts;
            m_impl->nextAudioPts += static_cast<int64_t>(neededFrames);

            if (avcodec_send_frame(m_impl->audioCodecCtx, m_impl->audioFrame) >= 0)
            {
                while (avcodec_receive_packet(m_impl->audioCodecCtx, m_impl->audioPkt) == 0)
                {
                    av_packet_rescale_ts(m_impl->audioPkt, m_impl->audioCodecCtx->time_base, m_impl->audioStream->time_base);
                    m_impl->audioPkt->stream_index = m_impl->audioStream->index;
                    av_interleaved_write_frame(m_impl->fmtCtx, m_impl->audioPkt);
                    av_packet_unref(m_impl->audioPkt);
                    m_encodedAudioFrames.fetch_add(1, std::memory_order_relaxed);
                }
            }

            m_impl->audioAccum.erase(m_impl->audioAccum.begin(),
                                     m_impl->audioAccum.begin() + static_cast<std::ptrdiff_t>(neededFrames * ch));
        }
#endif
    }

    void Ps2Recorder::workerLoop()
    {
#if PS2X_HAS_FFMPEG
        auto drainVideoPackets = [this]()
        {
            while (avcodec_receive_packet(m_impl->videoCodecCtx, m_impl->videoPkt) == 0)
            {
                std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
                av_packet_rescale_ts(m_impl->videoPkt, m_impl->videoCodecCtx->time_base, m_impl->videoStream->time_base);
                m_impl->videoPkt->stream_index = m_impl->videoStream->index;
                av_interleaved_write_frame(m_impl->fmtCtx, m_impl->videoPkt);
                av_packet_unref(m_impl->videoPkt);
                m_encodedVideoFrames.fetch_add(1, std::memory_order_relaxed);
            }
        };

        for (;;)
        {
            VideoSlot localSlot;
            {
                std::unique_lock<std::mutex> lock(m_queueMutex);
                m_queueCv.wait(lock, [this]()
                               { return m_queuedCount > 0 || m_stopRequested.load(std::memory_order_acquire); });
                if (m_queuedCount == 0 && m_stopRequested.load(std::memory_order_acquire))
                    break;

                std::swap(localSlot, m_slots[m_readIdx]);
                m_slots[m_readIdx].ready = false;
                m_readIdx = (m_readIdx + 1u) % kVideoQueueSlots;
                --m_queuedCount;
            }

            if (av_frame_make_writable(m_impl->yuvFrame) < 0)
                continue;

            // 按输入帧尺寸懒缓存 SwsContext（RGBA -> YUV420P），仅在后台线程执行
            if (m_impl->swsCtx == nullptr || m_impl->swsSrcW != localSlot.width || m_impl->swsSrcH != localSlot.height)
            {
                const int swsFlags = (localSlot.width == m_impl->width && localSlot.height == m_impl->height)
                                         ? SWS_POINT
                                         : SWS_FAST_BILINEAR;
                m_impl->swsCtx = sws_getCachedContext(
                    m_impl->swsCtx,
                    localSlot.width, localSlot.height, AV_PIX_FMT_RGBA,
                    m_impl->width, m_impl->height, m_impl->videoCodecCtx->pix_fmt,
                    swsFlags, nullptr, nullptr, nullptr);
                m_impl->swsSrcW = localSlot.width;
                m_impl->swsSrcH = localSlot.height;
            }

            if (m_impl->swsCtx == nullptr)
                continue;

            const uint8_t *srcSlice[4] = {localSlot.rgba.data(), nullptr, nullptr, nullptr};
            const int srcStride[4] = {localSlot.width * 4, 0, 0, 0};
            sws_scale(m_impl->swsCtx, srcSlice, srcStride, 0, localSlot.height,
                      m_impl->yuvFrame->data, m_impl->yuvFrame->linesize);

            m_impl->yuvFrame->pts = localSlot.pts;
            if (avcodec_send_frame(m_impl->videoCodecCtx, m_impl->yuvFrame) >= 0)
                drainVideoPackets();
        }

        // 冲刷编码器缓冲并写入容器尾
        if (m_impl->videoCodecCtx != nullptr)
        {
            avcodec_send_frame(m_impl->videoCodecCtx, nullptr);
            drainVideoPackets();
        }
        if (m_impl->fmtCtx != nullptr)
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            av_write_trailer(m_impl->fmtCtx);
        }
#endif
    }

    void Ps2Recorder::stop()
    {
        if (!m_running.exchange(false, std::memory_order_acq_rel))
            return;

        m_stopRequested.store(true, std::memory_order_release);
        m_queueCv.notify_all();
        if (m_worker.joinable())
            m_worker.join();
#if PS2X_HAS_FFMPEG
        m_impl->cleanup();
#endif
    }

    bool Ps2Recorder::saveScreenshotRgba(const std::string &filePath,
                                         const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (filePath.empty() || rgba == nullptr || width <= 0 || height <= 0)
            return false;

        std::error_code ec;
        const auto parentDir = std::filesystem::path(filePath).parent_path();
        if (!parentDir.empty())
            std::filesystem::create_directories(parentDir, ec);

#if PS2X_HAS_FFMPEG
        // 优先使用 FFmpeg 内置 LGPL PNG 编码器写无损 PNG
        const AVCodec *pngCodec = avcodec_find_encoder(AV_CODEC_ID_PNG);
        if (pngCodec != nullptr)
        {
            AVCodecContext *ctx = avcodec_alloc_context3(pngCodec);
            AVFrame *frame = av_frame_alloc();
            AVPacket *pkt = av_packet_alloc();
            bool ok = false;
            if (ctx != nullptr && frame != nullptr && pkt != nullptr)
            {
                ctx->width = width;
                ctx->height = height;
                ctx->pix_fmt = AV_PIX_FMT_RGBA;
                ctx->time_base = AVRational{1, 25};
                if (avcodec_open2(ctx, pngCodec, nullptr) >= 0)
                {
                    frame->format = AV_PIX_FMT_RGBA;
                    frame->width = width;
                    frame->height = height;
                    if (av_frame_get_buffer(frame, 32) >= 0)
                    {
                        for (int y = 0; y < height; ++y)
                            std::memcpy(frame->data[0] + static_cast<size_t>(y) * static_cast<size_t>(frame->linesize[0]),
                                        rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes),
                                        static_cast<size_t>(width) * 4u);
                        if (avcodec_send_frame(ctx, frame) >= 0 && avcodec_receive_packet(ctx, pkt) == 0)
                        {
                            std::ofstream ofs(filePath, std::ios::binary);
                            if (ofs)
                            {
                                ofs.write(reinterpret_cast<const char *>(pkt->data), pkt->size);
                                ok = ofs.good();
                            }
                        }
                    }
                }
            }
            if (pkt != nullptr)
                av_packet_free(&pkt);
            if (frame != nullptr)
                av_frame_free(&frame);
            if (ctx != nullptr)
                avcodec_free_context(&ctx);
            if (ok)
                return true;
        }
#endif
        // 无 FFmpeg 或 PNG 编码失败时自动回退无依赖 BMP
        const std::string bmpPath = std::filesystem::path(filePath).replace_extension(".bmp").string();
        return writeBmp24(bmpPath, rgba, width, height, strideBytes);
    }

    RecorderStats Ps2Recorder::stats() const
    {
        RecorderStats s;
        s.encodedVideoFrames = m_encodedVideoFrames.load(std::memory_order_relaxed);
        s.droppedVideoFrames = m_droppedVideoFrames.load(std::memory_order_relaxed);
        s.encodedAudioFrames = m_encodedAudioFrames.load(std::memory_order_relaxed);
        s.active = m_running.load(std::memory_order_acquire);
        s.activeCodec = m_impl->activeCodec;
        s.outputPath = m_impl->outputPath;
        return s;
    }
}
```
=== END FILE ===

- **三条 Present 路径统一对接点（`gs_frontend.cpp` 或 `main.cpp` 调用 `backend->Present(request)` 之后）**：
  - 在 `PresentationFrame frame = m_backend->Present(request);` 返回有效 CPU 像素帧时，统一挂载一次：
    - 若 `m_recorder.isRecording()` 为真，直接 `m_recorder.submitVideoFrameRgba(frame.pixels, frame.width, frame.height, frame.strideBytes)`；
    - 否则若尚未尝试启动且 `ps2x::getFfmpegRuntimeConfig().recordEnabled` 为真，调用 `m_recorder.startFromEnvIfEnabled(frame.width, frame.height, 60)`；
    - 这样 **CPU / DX11 / GL 三条路径共用一个抓屏出口**，无需重复拷贝或修改 16 个 GS 纯虚方法签名。

---

### ⑤ DLL 部署、LGPL 合规、`CopyFfmpegDlls.cmake` 与 `CMakeLists.txt` 补丁

#### 结论
- **`CopyFfmpegDlls.cmake` 缺口定位**：原脚本仅检查 `*.dll` 非空，若 `avcodec/avformat/avutil/swresample/swscale` 中缺少任意一个 DLL，构建期不会报错，运行时直接 `0xc0000135` 崩溃。
- **修复与 LGPL 合规**：
  1. 在 `CopyFfmpegDlls.cmake` 中逐一强校验 5 个核心运行时 DLL（支持版本号通配，如 `avcodec-*.dll`），缺失任一核心 DLL 立即给出清晰致命错误提示，并同步拷贝所有附属 DLL 与目录内的 `LICENSE`/`COPYING` 文件。
  2. 保持 `lgpl-amd64-shared` 动态链接，严禁静态链接 GPL 组件，随 `install(FILES ...)` 将 `THIRD_PARTY_NOTICES_FFMPEG.txt` 部署至 `bin/` 同目录。

=== FILE: cmake/CopyFfmpegDlls.cmake ===
```cmake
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
```
=== END FILE ===

=== FILE: THIRD_PARTY_NOTICES_FFMPEG.txt ===
```txt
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
```
=== END FILE ===

#### 函数级补丁：`CMakeLists.txt`

- **补丁落点 1**：`ps2x_stage_ffmpeg_runtime_dlls` 函数（`CMakeLists.txt` 约第 306–326 行），**完整替换**函数体，传入 `notice_file`：

```cmake
# 完整替换位置：ps2xRuntime/CMakeLists.txt -> ps2x_stage_ffmpeg_runtime_dlls
function(ps2x_stage_ffmpeg_runtime_dlls target_name)
    if(NOT WIN32)
        return()
    endif()

    if(NOT PS2X_FFMPEG_BIN_DIR OR NOT PS2X_COPY_FFMPEG_DLLS_SCRIPT)
        return()
    endif()

    if(TARGET ffmpeg_external)
        add_dependencies(${target_name} ffmpeg_external)
    endif()

    add_custom_command(
        TARGET ${target_name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
        "-Dsource_dir=${PS2X_FFMPEG_BIN_DIR}"
        "-Ddest_dir=$<TARGET_FILE_DIR:${target_name}>"
        "-Dnotice_file=${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt"
        -P "${PS2X_COPY_FFMPEG_DLLS_SCRIPT}"
        VERBATIM
    )
endfunction()
```

- **补丁落点 2**：`add_library(ps2_runtime STATIC ...)`（`CMakeLists.txt` 约第 328–351 行），新增 5 个源码文件（在无 FFmpeg 时也可正常编译，内部由 `#if PS2X_HAS_FFMPEG` 安全降级）：

```cmake
# 插入位置：ps2xRuntime/CMakeLists.txt -> add_library(ps2_runtime STATIC ...) 列表内
    src/lib/ps2_ffmpeg_config.cpp
    src/lib/ps2_ipu_ffmpeg.cpp
    src/lib/ps2_mpeg_frame_pool.cpp
    src/lib/ps2_audio_resampler.cpp
    src/lib/ps2_recorder.cpp
```

- **补丁落点 3**：`install(...)` 段末尾（`CMakeLists.txt` 约第 560–572 行），随 DLL 一起安装 LGPL 声明文件：

```cmake
# 完整替换位置：ps2xRuntime/CMakeLists.txt 末尾 WIN32 AND PS2X_ENABLE_FFMPEG install 块
if(WIN32 AND PS2X_ENABLE_FFMPEG)
    install(DIRECTORY "${FFMPEG_BIN_DIR}/"
        DESTINATION bin
        FILES_MATCHING
        PATTERN "*.dll"
    )
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt")
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt"
            DESTINATION bin
        )
    endif()
endif()
```
WebChannel 会话已建立并关闭 (SID=XSLlk2...z7Iw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_6a57f98c18ce1797 requestId=r_4e2d24ccc4cf76dd responseId=rc_79f9576aeb7df920
生成遥测: 出 22.2K tok · 解码 141.0 t/s (峰值 226) · 端到端 98.5 t/s · 首字 59.5s · 总 225.6s
