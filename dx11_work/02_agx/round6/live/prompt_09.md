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


# Q9（R6-D12）真机移植：IsoDisc 光盘层对接 CD stub + config 桩表注册

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 阻断现状（`dx11_work/03_impl/round5_sccache_report.md` §7.1、`round5_elf_recon.md`）：三后端各 70s 超时，卡入口 `DirectJump 0x100134→0x100134`（`[guest-branch:missing-target]`，本地无静态重编译函数表 + 无 IsoDisc 光盘层），未出帧、无 ISO 读盘。参考 fork 从 `config_scaj201.toml` 注册 202 桩 + 内置 IsoDisc；本地 clean 树未见 `.toml` 桩表文件，也未见 `PS2X_VM_CONFIG_PATH`/`PS2X_STUB_CONFIG` 环境变量引用。
- 光盘层现状：`ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` 实现 `sceCdRead` 等桩查表/时序状态（`tryRead` 按 a0/a1/a2 等参数组合回退）；`CD.h` 列出现有 CD 桩签名（`sceCdRead/Seek/Status/StRead/Stream/SearchFile/GetToc/...`）。**未见 IsoDisc 镜像读取层**（ISO9660 目录解析、LBN→文件偏移、扇区读）。
- 桩分发：数值 syscall 经 `ps2_syscalls::dispatchNumericSyscall`（`Syscalls/Dispatcher.cpp`）；RE 跳转目标缺失在 EE 调度/重编译函数表侧报 missing-target。
- 目标：先在模拟器路径验证桩表解析与光盘读，再上真机；不追求特定游戏可启动，禁止游戏名/特定地址特化。

## 要回答的问题（逐条先结论后完整代码/片段）

### ① IsoDisc 层在现有 CD stub 接口上的补齐面
- 现有 CD 桩（`CD.h` 全集）哪些需要接真实镜像读：read/seek/stat/目录搜索/TOC/流读/异步回调与时序；哪些保持桩时序即可。
- 设计一个最小 IsoDisc 读取层（新文件建议 `ps2xRuntime/src/lib/Kernel/Stubs/iso_disc.{h,cpp}`）：ISO9660 根目录/路径解析、LBN 与扇区大小、文件大小、读扇区到 RDRAM 的拷贝路径；与现有 `CdDebugSnapshot`（cdRoot/cdImage/leafIndexRoot/loosePathIndex）的关系；镜像来源（单文件 ISO 或 loose 目录）选择口径；失败/未挂载时回退现状桩行为。
- 异步读/seek 时序与 EE 线程同步：CD 回调/中断在现有桩模型里如何挂接，避免卡死；给出状态机与回退判据。

### ② config 桩表注册格式与既有范例
- 仓库内既有桩注册/查表范例（Dispatcher、Support.h、各 Stubs 表）的注册格式；新增 config 桩表（桩名 → 函数地址/实现/参数口径）应挂在哪一层；toml/配置文件解析在本仓库有无既有依赖可复用；env/路径开关（如 `PS2X_VM_CONFIG_PATH`）字段定义、默认值、读取落点。
- 桩表缺失条目（missing-target）的兜底：现状报 missing-target 跳过的路径，在桩表注册后如何对照；给出桩表条目结构（名/地址/签名/备注）与注册顺序。
- 真机/光盘路径不默认开：不设对应环境变量即回退现状桩；回滚方式说明。

### ③ 模拟器侧探针与验收
- 定位 missing-target 与读盘阻塞需要哪些日志/探针：分支目标查表命中/未命中、CD 命令参数与返回、扇区读 LBN/长度/错误码；探针开关默认关。
- 最小验收用例：挂载镜像→TOC/目录搜索命中→读首文件扇区→RDRAM 校验；桩表解析后 missing-target 计数变化口径；未出帧时的分层排查顺序（ELF 加载→函数表→CD 初始化→首帧）。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧桩行为零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留失败回退。

## 现状源码与侦察报告 FILE 块


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/CD.h -----
#pragma once

#include "ps2_stubs.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ps2_stubs
{

    struct CdDebugFileEntry
    {
        std::string key;
        std::filesystem::path hostPath;
        uint32_t sizeBytes = 0;
        uint32_t baseLbn = 0;
        uint32_t sectors = 0;
    };

    struct CdDebugSnapshot
    {
        bool initialized = false;
        int32_t lastError = 0;
        uint32_t mode = 0;
        uint32_t streamingLbn = 0;
        uint32_t streamingEndLbn = 0;
        uint32_t nextPseudoLbn = 0;
        uint64_t imageSizeBytes = 0;
        bool imageSizeValid = false;
        std::filesystem::path cdRoot;
        std::filesystem::path cdImage;
        std::filesystem::path imageSizePath;
        std::filesystem::path leafIndexRoot;
        bool leafIndexBuilt = false;
        size_t leafIndexCount = 0;
        size_t loosePathIndexCount = 0;
        std::vector<CdDebugFileEntry> files;
    };

    CdDebugSnapshot getCdDebugSnapshot();
    void sceCdRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdGetError(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdRI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdRM(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdApplyNCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdBreak(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdChangeThreadPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdDelayThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdDiskReady(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdGetDiskType(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdGetReadPos(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdGetToc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdInitEeCB(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdIntToPos(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdLayerSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdMmode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdNcmdDiskReady(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdPause(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdPosToInt(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdReadChain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdReadClock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdReadIOPm(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdSeek(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStandby(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStatus(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStPause(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStream(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStResume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStSeek(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStSeekF(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStStart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStStat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdStStop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdSyncS(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceCdTrayReq(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp -----
#include "Common.h"
#include "CD.h"
#include "MPEG.h"
#include "runtime/ee_scheduler.h"

namespace ps2_stubs
{
    namespace
    {
        constexpr uint32_t kCdStreamBlocking = 1u;
        constexpr uint32_t kDvdSectorsPerSecondX1 = 675u;
        constexpr uint32_t kDvdSectorsPerSecondX4 = kDvdSectorsPerSecondX1 * 4u;
        constexpr uint64_t kNtScFieldsPerSecondNumerator = 60000u;
        constexpr uint64_t kNtScFieldsPerSecondDenominator = 1001u;

        struct CdStreamTimingState
        {
            bool initialized = false;
            bool active = false;
            bool paused = false;
            uint32_t capacitySectors = 64u;
            uint32_t bankCount = 4u;
            uint32_t sectorsPerBank = 16u;
            uint32_t sectorsPerSecond = kDvdSectorsPerSecondX4;
            uint64_t producedSectors = 0u;
            uint64_t consumedSectors = 0u;
            uint64_t productionRemainder = 0u;
            uint64_t lastVSyncTick = 0u;
        };

        uint32_t g_cdStReadTraceCount = 0u;
        CdStreamTimingState g_cdStreamTiming;

        uint64_t currentCdStreamTick(PS2Runtime *runtime)
        {
            return runtime != nullptr ? runtime->eeScheduler().currentVSyncTick() : 0u;
        }

        uint32_t dvdStreamSectorsPerSecond(uint8_t spindleControl)
        {
            switch (spindleControl)
            {
            case 2u: // SCECdSpinX1
                return kDvdSectorsPerSecondX1;
            case 3u: // SCECdSpinX2
                return kDvdSectorsPerSecondX1 * 2u;
            case 11u: // SCECdSpin1p6
                return 1080u;
            case 4u:  // SCECdSpinX4
            case 0u:  // SCECdSpinStm / max
            case 1u:  // optimized
            case 20u: // max
            default:
                return kDvdSectorsPerSecondX4;
            }
        }

        void resetCdStreamProduction(PS2Runtime *runtime)
        {
            g_cdStreamTiming.producedSectors = 0u;
            g_cdStreamTiming.consumedSectors = 0u;
            g_cdStreamTiming.productionRemainder = 0u;
            g_cdStreamTiming.lastVSyncTick = currentCdStreamTick(runtime);
        }

        uint64_t totalCdStreamSectors()
        {
            if (g_cdStreamingEndLbn == 0xFFFFFFFFu || g_cdStreamingEndLbn < g_cdStreamingLbn)
            {
                return std::numeric_limits<uint64_t>::max();
            }
            return g_cdStreamTiming.consumedSectors + static_cast<uint64_t>(g_cdStreamingEndLbn - g_cdStreamingLbn);
        }

        void updateCdStreamProduction(PS2Runtime *runtime)
        {
            if (!g_cdStreamTiming.active || g_cdStreamTiming.paused || runtime == nullptr)
            {
                return;
            }

            const uint64_t tick = currentCdStreamTick(runtime);
            if (tick <= g_cdStreamTiming.lastVSyncTick)
            {
                return;
            }

            const uint64_t elapsedTicks = tick - g_cdStreamTiming.lastVSyncTick;
            g_cdStreamTiming.lastVSyncTick = tick;

            // 59.94 Hz field clock: sectors = fields * sectors/s * 1001 / 60000.
            const uint64_t unitsPerTick = static_cast<uint64_t>(g_cdStreamTiming.sectorsPerSecond) * kNtScFieldsPerSecondDenominator;
            const uint64_t accumulated = g_cdStreamTiming.productionRemainder + elapsedTicks * unitsPerTick;
            const uint64_t elapsedProduction = accumulated / kNtScFieldsPerSecondNumerator;
            g_cdStreamTiming.productionRemainder = accumulated % kNtScFieldsPerSecondNumerator;
            if (elapsedProduction == 0u)
            {
                return;
            }

            const uint64_t buffered = g_cdStreamTiming.producedSectors - g_cdStreamTiming.consumedSectors;
            const uint64_t effectiveCapacity = std::max<uint32_t>(1u, g_cdStreamTiming.capacitySectors);
            const uint64_t space = buffered < effectiveCapacity ? effectiveCapacity - buffered : 0u;
            uint64_t newlyProduced = std::min(elapsedProduction, space);

            const uint64_t streamTotal = totalCdStreamSectors();
            if (streamTotal != std::numeric_limits<uint64_t>::max())
            {
                const uint64_t remainingToProduce = streamTotal > g_cdStreamTiming.producedSectors
                                                        ? streamTotal - g_cdStreamTiming.producedSectors
                                                        : 0u;
                newlyProduced = std::min(newlyProduced, remainingToProduce);
            }

            g_cdStreamTiming.producedSectors += newlyProduced;
            if (elapsedProduction > newlyProduced)
            {
                g_cdStreamTiming.productionRemainder = 0u;
            }
        }

        uint32_t bufferedCdStreamSectors(PS2Runtime *runtime)
        {
            updateCdStreamProduction(runtime);
            const uint64_t buffered = g_cdStreamTiming.producedSectors - g_cdStreamTiming.consumedSectors;
            return static_cast<uint32_t>(std::min<uint64_t>(buffered, std::numeric_limits<uint32_t>::max()));
        }

        uint32_t readableCdStreamSectors(PS2Runtime *runtime)
        {
            const uint32_t buffered = bufferedCdStreamSectors(runtime);
            if (buffered == 0u)
            {
                return 0u;
            }

            const uint64_t streamTotal = totalCdStreamSectors();
            if (streamTotal != std::numeric_limits<uint64_t>::max() && g_cdStreamTiming.producedSectors >= streamTotal)
            {
                return buffered;
            }

            const uint32_t bank = std::max(1u, g_cdStreamTiming.sectorsPerBank);
            return (buffered / bank) * bank;
        }

        uint64_t cdStreamWakeTickForSectors(PS2Runtime *runtime, uint32_t sectorsNeeded)
        {
            const uint64_t now = currentCdStreamTick(runtime);
            if (sectorsNeeded == 0u || g_cdStreamTiming.sectorsPerSecond == 0u)
            {
                return now;
            }

            const uint64_t requiredUnits = static_cast<uint64_t>(sectorsNeeded) * kNtScFieldsPerSecondNumerator;
            const uint64_t remainingUnits = requiredUnits > g_cdStreamTiming.productionRemainder
                                                ? requiredUnits - g_cdStreamTiming.productionRemainder
                                                : 0u;
            const uint64_t unitsPerTick = static_cast<uint64_t>(g_cdStreamTiming.sectorsPerSecond) * kNtScFieldsPerSecondDenominator;
            const uint64_t ticks = std::max<uint64_t>(1u, (remainingUnits + unitsPerTick - 1u) / unitsPerTick);
            return now + ticks;
        }

        void restartCdStreamAt(uint32_t lbn, PS2Runtime *runtime)
        {
            g_cdStreamingLbn = lbn;
            g_cdStreamingEndLbn = cdStreamingEndLbnForStart(lbn);
            resetCdStreamProduction(runtime);
        }
    }

    CdDebugSnapshot getCdDebugSnapshot()
    {
        CdDebugSnapshot snapshot{};
        snapshot.initialized = g_cdInitialized;
        snapshot.lastError = g_lastCdError;
        snapshot.mode = g_cdMode;
        snapshot.streamingLbn = g_cdStreamingLbn;
        snapshot.streamingEndLbn = g_cdStreamingEndLbn;
        snapshot.nextPseudoLbn = g_nextPseudoLbn;
        snapshot.imageSizeBytes = g_cdImageSizeBytes;
        snapshot.imageSizeValid = g_cdImageSizeValid;
        snapshot.cdRoot = getCdRootPath();
        snapshot.cdImage = getCdImagePath();
        snapshot.imageSizePath = g_cdImageSizePath;
        snapshot.leafIndexRoot = g_cdLeafIndexRoot;
        snapshot.leafIndexBuilt = g_cdLeafIndexBuilt;
        snapshot.leafIndexCount = g_cdLeafIndex.size();
        snapshot.loosePathIndexCount = g_cdLoosePathIndex.size();

        snapshot.files.reserve(g_cdFilesByKey.size());
        for (const auto &[key, entry] : g_cdFilesByKey)
        {
            CdDebugFileEntry row{};
            row.key = key;
            row.hostPath = entry.hostPath;
            row.sizeBytes = entry.sizeBytes;
            row.baseLbn = entry.baseLbn;
            row.sectors = entry.sectors;
            snapshot.files.push_back(std::move(row));
        }
        std::sort(snapshot.files.begin(), snapshot.files.end(), [](const CdDebugFileEntry &a, const CdDebugFileEntry &b)
                  { return a.baseLbn < b.baseLbn; });
        return snapshot;
    }

    void sceCdRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t a0 = getRegU32(ctx, 4); // usually lbn
        const uint32_t a1 = getRegU32(ctx, 5); // usually sector count
        const uint32_t a2 = getRegU32(ctx, 6); // usually destination buffer

        struct CdReadArgs
        {
            uint32_t lbn = 0;
            uint32_t sectors = 0;
            uint32_t buf = 0;
            const char *tag = "";
        };

        auto clampReadBytes = [](uint32_t sectors, uint32_t offset) -> size_t
        {
            const uint64_t requested = static_cast<uint64_t>(sectors) * static_cast<uint64_t>(kCdSectorSize);
            if (requested == 0)
            {
                return 0;
            }

            const uint64_t maxBytes = static_cast<uint64_t>(PS2_RAM_SIZE - offset);
            const uint64_t clamped = std::min<uint64_t>(requested, maxBytes);
            return static_cast<size_t>(clamped);
        };

        auto tryRead = [&](const CdReadArgs &args) -> bool
        {
            const uint32_t offset = args.buf & PS2_RAM_MASK;
            const size_t bytes = clampReadBytes(args.sectors, offset);
            if (bytes == 0)
            {
                return true;
            }

            return readCdSectors(args.lbn, args.sectors, rdram + offset, bytes);
        };

        CdReadArgs selected{a0, a1, a2, "a0/a1/a2"};
        bool ok = tryRead(selected);

        if (!ok)
        {
            // Some game-side wrappers use a nonstandard register layout.
            // If primary decode does not resolve to a known LBN, try safe alternatives.
            constexpr uint32_t kMaxReasonableSectors = PS2_RAM_SIZE / kCdSectorSize;
            if (!isResolvableCdLbn(selected.lbn))
            {
                const std::array<CdReadArgs, 5> alternatives = {
                    CdReadArgs{a2, a1, a0, "a2/a1/a0"},
                    CdReadArgs{a0, a2, a1, "a0/a2/a1"},
                    CdReadArgs{a1, a0, a2, "a1/a0/a2"},
                    CdReadArgs{a1, a2, a0, "a1/a2/a0"},
                    CdReadArgs{a2, a0, a1, "a2/a0/a1"}};

                for (const CdReadArgs &candidate : alternatives)
                {
                    if (candidate.sectors > kMaxReasonableSectors)
                    {
                        continue;
                    }
                    if (!isResolvableCdLbn(candidate.lbn))
                    {
                        continue;
                    }

                    if (tryRead(candidate))
                    {
                        static uint32_t recoverLogCount = 0;
                        if (recoverLogCount < 16)
                        {
                            RUNTIME_LOG("[sceCdRead] recovered with alternate args " << candidate.tag
                                                                                     << " (pc=0x" << std::hex << ctx->pc
                                                                                     << " ra=0x" << getRegU32(ctx, 31)
                                                                                     << " a0=0x" << a0
                                                                                     << " a1=0x" << a1
                                                                                     << " a2=0x" << a2 << std::dec << ")" << std::endl);
                            ++recoverLogCount;
                        }
                        selected = candidate;
                        ok = true;
                        break;
                    }
                }
            }

            if (!ok)
            {
                const uint32_t offset = a2 & PS2_RAM_MASK;
                const size_t bytes = clampReadBytes(a1, offset);
                if (bytes > 0)
                {
                    std::memset(rdram + offset, 0, bytes);
                }

                static uint32_t unresolvedLogCount = 0;
                if (unresolvedLogCount < 32)
                {
                    std::cerr << "[sceCdRead] unresolved request pc=0x" << std::hex << ctx->pc
                              << " ra=0x" << getRegU32(ctx, 31)
                              << " a0=0x" << a0
                              << " a1=0x" << a1
                              << " a2=0x" << a2 << std::dec << std::endl;
                    ++unresolvedLogCount;
                }
            }
        }

        if (ok)
        {
            g_cdStreamingLbn = selected.lbn + selected.sectors;
            setReturnS32(ctx, 1); // command accepted/success
            return;
        }

        setReturnS32(ctx, 0);
    }

    void sceCdSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0); // 0 = completed/not busy
    }

    void sceCdGetError(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, g_lastCdError);
    }

    void sceCdRI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceCdRI", rdram, ctx, runtime);
    }

    void sceCdRM(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceCdRM", rdram, ctx, runtime);
    }

    void sceCdApplyNCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdBreak(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceCdChangeThreadPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdDelayThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceCdDiskReady(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 2);
    }

    void sceCdGetDiskType(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // SCECdPS2DVD
        setReturnS32(ctx, 0x14);
    }

    void sceCdGetReadPos(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnU32(ctx, g_cdStreamingLbn);
    }

    void sceCdGetToc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t tocAddr = getRegU32(ctx, 4);
        if (uint8_t *toc = getMemPtr(rdram, tocAddr))
        {
            std::memset(toc, 0, 1024);
        }
        setReturnS32(ctx, 1);
    }

    void sceCdInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cdInitialized = true;
        g_lastCdError = 0;
        g_cdStreamTiming = {};
        setReturnS32(ctx, 1);
    }

    void sceCdInitEeCB(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdIntToPos(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t lsn = getRegU32(ctx, 4);
        uint32_t posAddr = getRegU32(ctx, 5);
        uint8_t *pos = getMemPtr(rdram, posAddr);
        if (!pos)
        {
            setReturnS32(ctx, 0);
            return;
        }

        uint32_t adjusted = lsn + 150;
        const uint32_t minutes = adjusted / (60 * 75);
        adjusted %= (60 * 75);
        const uint32_t seconds = adjusted / 75;
        const uint32_t sectors = adjusted % 75;

        pos[0] = toBcd(minutes);
        pos[1] = toBcd(seconds);
        pos[2] = toBcd(sectors);
        pos[3] = 0;
        setReturnS32(ctx, 1);
    }

    void sceCdMmode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cdMode = getRegU32(ctx, 4);
        setReturnS32(ctx, 1);
    }

    void sceCdNcmdDiskReady(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 2);
    }

    void sceCdPause(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdPosToInt(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t posAddr = getRegU32(ctx, 4);
        const uint8_t *pos = getConstMemPtr(rdram, posAddr);
        if (!pos)
        {
            setReturnS32(ctx, -1);
            return;
        }

        const uint32_t minutes = fromBcd(pos[0]);
        const uint32_t seconds = fromBcd(pos[1]);
        const uint32_t sectors = fromBcd(pos[2]);
        const uint32_t absolute = (minutes * 60 * 75) + (seconds * 75) + sectors;
        const int32_t lsn = static_cast<int32_t>(absolute) - 150;
        setReturnS32(ctx, lsn);
    }

    void sceCdReadChain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t chainAddr = getRegU32(ctx, 4);
        bool ok = true;

        for (int i = 0; i < 64; ++i)
        {
            uint32_t *entry = reinterpret_cast<uint32_t *>(getMemPtr(rdram, chainAddr + (i * 16)));
            if (!entry)
            {
                ok = false;
                break;
            }

            const uint32_t lbn = entry[0];
            const uint32_t sectors = entry[1];
            const uint32_t buf = entry[2];
            if (lbn == 0xFFFFFFFFu || sectors == 0)
            {
                break;
            }

            uint32_t offset = buf & PS2_RAM_MASK;
            size_t bytes = static_cast<size_t>(sectors) * kCdSectorSize;
            const size_t maxBytes = PS2_RAM_SIZE - offset;
            if (bytes > maxBytes)
            {
                bytes = maxBytes;
            }

            if (!readCdSectors(lbn, sectors, rdram + offset, bytes))
            {
                ok = false;
                break;
            }

            g_cdStreamingLbn = lbn + sectors;
        }

        setReturnS32(ctx, ok ? 1 : 0);
    }

    void sceCdReadClock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t clockAddr = getRegU32(ctx, 4);
        uint8_t *clockData = getMemPtr(rdram, clockAddr);
        if (!clockData)
        {
            setReturnS32(ctx, 0);
            return;
        }

        std::time_t now = std::time(nullptr);
        std::tm localTm{};
#ifdef _WIN32
        localtime_s(&localTm, &now);
#else
        localtime_r(&now, &localTm);
#endif

        // sceCdCLOCK format (BCD fields).
        clockData[0] = 0;
        clockData[1] = toBcd(static_cast<uint32_t>(localTm.tm_sec));
        clockData[2] = toBcd(static_cast<uint32_t>(localTm.tm_min));
        clockData[3] = toBcd(static_cast<uint32_t>(localTm.tm_hour));
        clockData[4] = 0;
        clockData[5] = toBcd(static_cast<uint32_t>(localTm.tm_mday));
        clockData[6] = toBcd(static_cast<uint32_t>(localTm.tm_mon + 1));
        clockData[7] = toBcd(static_cast<uint32_t>((localTm.tm_year + 1900) % 100));
        setReturnS32(ctx, 1);
    }

    void sceCdReadIOPm(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // The buffer is an IOP address; writing it into EE RAM corrupts the EE and leaves the IOP buffer stale.
        const uint32_t lbn = getRegU32(ctx, 4);
        const uint32_t sectors = getRegU32(ctx, 5);
        const uint32_t iopBuffer = getRegU32(ctx, 6);
        constexpr uint32_t kIopRamSize = 2u * 1024u * 1024u;
        std::vector<uint8_t> data(static_cast<size_t>(sectors) * kCdSectorSize);
        const bool ok = runtime && sectors != 0u && sectors <= kIopRamSize / kCdSectorSize &&
                        readCdSectors(lbn, sectors, data.data(), data.size()) &&
                        runtime->writeIopMemory(iopBuffer, data.data(), data.size());
        if (!ok)
        {
            std::cerr << "[sceCdReadIOPm] failed lbn=0x" << std::hex << lbn << " sectors=0x" << sectors
                      << " iopBuffer=0x" << iopBuffer << std::dec << std::endl;
        }
        if (ok)
            g_cdStreamingLbn = lbn + sectors;
        setReturnS32(ctx, ok ? 1 : 0);
    }

    void sceCdSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t fileAddr = getRegU32(ctx, 4);
        uint32_t pathAddr = getRegU32(ctx, 5);
        const std::string path = readPs2CStringBounded(rdram, pathAddr, 260);
        const std::string normalizedPath = normalizeCdPathNoPrefix(path);
        static uint32_t traceCount = 0;
        const uint32_t callerRa = getRegU32(ctx, 31);
        const bool shouldTrace = (traceCount < 128u) || ((traceCount % 512u) == 0u);
        if (shouldTrace)
        {
            RUNTIME_LOG("[sceCdSearchFile] pc=0x" << std::hex << ctx->pc
                                                  << " ra=0x" << callerRa
                                                  << " file=0x" << fileAddr
                                                  << " pathAddr=0x" << pathAddr
                                                  << " path=\"" << sanitizeForLog(path) << "\""
                                                  << std::dec << std::endl);
        }
        ++traceCount;

        if (path.empty())
        {
            static uint32_t emptyPathCount = 0;
            if (emptyPathCount < 64 || (emptyPathCount % 512u) == 0u)
            {
                std::ostringstream preview;
                preview << std::hex;
                for (uint32_t i = 0; i < 16; ++i)
                {
                    const uint8_t byte = *getConstMemPtr(rdram, pathAddr + i);
                    preview << (i == 0 ? "" : " ") << static_cast<uint32_t>(byte);
                }
                std::cerr << "[sceCdSearchFile] empty path at 0x" << std::hex << pathAddr
                          << " preview=" << preview.str()
                          << " ra=0x" << callerRa << std::dec << std::endl;
            }
            ++emptyPathCount;
            g_lastCdError = -1;
            setReturnS32(ctx, 0);
            return;
        }

        if (normalizedPath.empty())
        {
            static uint32_t emptyNormalizedCount = 0;
            if (emptyNormalizedCount < 64u || (emptyNormalizedCount % 512u) == 0u)
            {
                std::cerr << "sceCdSearchFile failed: " << sanitizeForLog(path)
                          << " (normalized path is empty, root: " << getCdRootPath().string() << ")"
                          << std::endl;
            }
            ++emptyNormalizedCount;
            g_lastCdError = -1;
            setReturnS32(ctx, 0);
            return;
        }

        CdFileEntry entry;
        bool found = registerCdFile(path, entry);
        CdFileEntry resolvedEntry = entry;
        std::string resolvedPath;

        if (!found)
        {
            static std::string lastFailedPath;
            static uint32_t samePathFailCount = 0;
            if (path == lastFailedPath)
            {
                ++samePathFailCount;
            }
            else
            {
                lastFailedPath = path;
                samePathFailCount = 1;
            }

            if (samePathFailCount <= 16u || (samePathFailCount % 512u) == 0u)
            {
                std::cerr << "sceCdSearchFile failed: " << sanitizeForLog(path)
                          << " (root: " << getCdRootPath().string()
                          << ", repeat=" << samePathFailCount << ")" << std::endl;
            }
            setReturnS32(ctx, 0);
            return;
        }

        if (!writeCdSearchResult(rdram, fileAddr, path, resolvedEntry))
        {
            g_lastCdError = -1;
            setReturnS32(ctx, 0);
            return;
        }

        g_cdStreamingLbn = resolvedEntry.baseLbn;
        g_cdStreamingEndLbn = resolvedEntry.baseLbn + resolvedEntry.sectors;
        if (shouldTrace)
        {
            RUNTIME_LOG("[sceCdSearchFile:ok] path=\"" << sanitizeForLog(path)
                                                       << "\" lsn=0x" << std::hex << resolvedEntry.baseLbn
                                                       << " size=0x" << resolvedEntry.sizeBytes
                                                       << " sectors=0x" << resolvedEntry.sectors
                                                       << std::dec << std::endl);
        }
        setReturnS32(ctx, 1);
    }

    void sceCdLayerSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // Host files have no disc layers, so the layer argument in $a2 is irrelevant.
        // Left to the guest libcdvd, this binds CDVDFSV's RPC, which no BIOS-free IOP registers.
        sceCdSearchFile(rdram, ctx, runtime);
    }

    void sceCdSeek(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        restartCdStreamAt(getRegU32(ctx, 4), runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdStandby(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdStatus(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, g_cdInitialized ? 6 : 0);
    }

    void sceCdStInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t bufferSectors = getRegU32(ctx, 4);
        const uint32_t bankCount = getRegU32(ctx, 5);
        const uint32_t bufferAddr = getRegU32(ctx, 6);

        if (bufferSectors == 0u || bankCount == 0u || bufferAddr == 0u || bufferSectors / bankCount == 0u)
        {
            setReturnS32(ctx, 0);
            return;
        }

        g_cdStreamTiming.initialized = true;
        g_cdStreamTiming.active = false;
        g_cdStreamTiming.paused = false;
        g_cdStreamTiming.capacitySectors = bufferSectors;
        g_cdStreamTiming.bankCount = bankCount;
        g_cdStreamTiming.sectorsPerBank = std::max(1u, bufferSectors / bankCount);
        resetCdStreamProduction(runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdStop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdStPause(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        updateCdStreamProduction(runtime);
        g_cdStreamTiming.paused = true;
        setReturnS32(ctx, 1);
    }

    namespace
    {
        struct CdStReadContinuation
        {
            uint32_t requestedSectors = 0u;
            uint32_t buffer = 0u;
            uint32_t errorAddress = 0u;
            uint32_t sectorsRead = 0u;
        };

        void finishCdStRead(uint8_t *rdram, R5900Context *ctx, const CdStReadContinuation &state, int32_t error)
        {
            if (int32_t *errorOut = reinterpret_cast<int32_t *>(getMemPtr(rdram, state.errorAddress)); errorOut)
            {
                *errorOut = error;
            }
            setReturnS32(ctx, static_cast<int32_t>(state.sectorsRead));
        }

        void continueCdStRead(uint8_t *rdram,
                              R5900Context *ctx,
                              PS2Runtime *runtime,
                              CdStReadContinuation state)
        {
            if (!g_cdStreamTiming.active || state.requestedSectors == 0u)
            {
                finishCdStRead(rdram, ctx, state, 0);
                return;
            }

            for (;;)
            {
                uint32_t remaining = state.requestedSectors - state.sectorsRead;
                bool atEnd = false;
                if (g_cdStreamingEndLbn != 0xFFFFFFFFu)
                {
                    if (g_cdStreamingLbn >= g_cdStreamingEndLbn)
                    {
                        remaining = 0u;
                        atEnd = true;
                    }
                    else
                    {
                        const uint32_t streamRemaining = g_cdStreamingEndLbn - g_cdStreamingLbn;
                        if (remaining > streamRemaining)
                        {
                            remaining = streamRemaining;
                            atEnd = true;
                        }
                    }
                }

                if (remaining == 0u)
                {
                    if (atEnd || (g_cdStreamingEndLbn != 0xFFFFFFFFu && g_cdStreamingLbn >= g_cdStreamingEndLbn))
                    {
                        notifyMpegCdStreamEof(runtime);
                    }
                    finishCdStRead(rdram, ctx, state, 0);
                    return;
                }

                uint32_t available = readableCdStreamSectors(runtime);
                if (runtime == nullptr)
                {
                    available = remaining;
                }

                if (available == 0u)
                {
                    if (!runtime)
                    {
                        finishCdStRead(rdram, ctx, state, 0);
                        return;
                    }

                    const uint32_t bank = std::max(1u, g_cdStreamTiming.sectorsPerBank);
                    const uint32_t wakeSectors = std::min(remaining, bank);
                    const uint32_t buffered = bufferedCdStreamSectors(runtime);
                    const uint32_t needed = wakeSectors > buffered ? wakeSectors - buffered : 1u;
                    const uint64_t wakeTick = cdStreamWakeTickForSectors(runtime, needed);
                    runtime->eeScheduler().waitVSync(
                        wakeTick - 1u,
                        -1,
                        [rdram, runtime, state](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                            {
                                return;
                            }
                            continueCdStRead(rdram, &resumeContext, runtime, state);
                        });
                }

                uint32_t sectors = std::min(remaining, available);
                const uint64_t destination64 = static_cast<uint64_t>(state.buffer) + static_cast<uint64_t>(state.sectorsRead) * kCdSectorSize;
                const uint32_t destination = static_cast<uint32_t>(destination64);
                const uint32_t offset = destination & PS2_RAM_MASK;
                const size_t maxBytes = PS2_RAM_SIZE - offset;
                sectors = std::min<uint32_t>(sectors, static_cast<uint32_t>(maxBytes / kCdSectorSize));

                if (sectors == 0u)
                {
                    g_lastCdError = -1;
                    finishCdStRead(rdram, ctx, state, g_lastCdError);
                    return;
                }

                const uint32_t readLbn = g_cdStreamingLbn;
                const size_t readBytes = static_cast<size_t>(sectors) * kCdSectorSize;
                if (!readCdSectors(readLbn, sectors, rdram + offset, readBytes))
                {
                    finishCdStRead(rdram, ctx, state, g_lastCdError);
                    return;
                }

                g_cdStreamingLbn += sectors;
                if (runtime == nullptr)
                {
                    g_cdStreamTiming.producedSectors += sectors;
                }
                g_cdStreamTiming.consumedSectors += sectors;
                state.sectorsRead += sectors;

                const bool hitStreamEnd = g_cdStreamingEndLbn != 0xFFFFFFFFu && g_cdStreamingLbn >= g_cdStreamingEndLbn;
                notifyMpegCdStreamDataProduced(static_cast<uint32_t>(readBytes), hitStreamEnd);

                if (g_cdStReadTraceCount < 32u)
                {
                    std::cerr << "[sceCdStRead] requested=" << state.requestedSectors
                              << " accumulated=" << state.sectorsRead
                              << " chunk=" << sectors
                              << " buffered=" << readableCdStreamSectors(runtime)
                              << " lbn=0x" << std::hex << readLbn
                              << " end=0x" << g_cdStreamingEndLbn
                              << std::dec << std::endl;
                    ++g_cdStReadTraceCount;
                }

                if (state.sectorsRead >= state.requestedSectors || hitStreamEnd)
                {
                    finishCdStRead(rdram, ctx, state, 0);
                    return;
                }

                // STMBLK is implemented by repeatedly consuming the stream ring.
                // If a complete bank is still available, keep draining it before
                // yielding.  Otherwise the next iteration parks on the producer.
            }
        }
    }

    void sceCdStRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t requestedSectors = getRegU32(ctx, 4);
        const uint32_t buffer = getRegU32(ctx, 5);
        const uint32_t mode = getRegU32(ctx, 6);
        const uint32_t errorAddress = getRegU32(ctx, 7);

        CdStReadContinuation state{};
        state.requestedSectors = requestedSectors;
        state.buffer = buffer;
        state.errorAddress = errorAddress;

        if (int32_t *errorOut = reinterpret_cast<int32_t *>(getMemPtr(rdram, errorAddress)); errorOut)
        {
            *errorOut = 0;
        }

        if (!g_cdStreamTiming.active || requestedSectors == 0u)
        {
            setReturnS32(ctx, 0);
            return;
        }

        if (mode == kCdStreamBlocking)
        {
            continueCdStRead(rdram, ctx, runtime, state);
            return;
        }

        uint32_t remaining = requestedSectors;
        if (g_cdStreamingEndLbn != 0xFFFFFFFFu)
        {
            remaining = g_cdStreamingLbn < g_cdStreamingEndLbn
                            ? std::min(remaining, g_cdStreamingEndLbn - g_cdStreamingLbn)
                            : 0u;
        }

        const uint32_t available = runtime != nullptr
                                       ? readableCdStreamSectors(runtime)
                                       : remaining;
        const uint32_t sectors = std::min(remaining, available);
        if (sectors == 0u)
        {
            if (g_cdStreamingEndLbn != 0xFFFFFFFFu && g_cdStreamingLbn >= g_cdStreamingEndLbn)
            {
                notifyMpegCdStreamEof(runtime);
            }
            setReturnS32(ctx, 0);
            return;
        }

        state.requestedSectors = sectors;
        continueCdStRead(rdram, ctx, runtime, state);
    }

    void sceCdStream(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void sceCdStResume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cdStreamTiming.paused = false;
        g_cdStreamTiming.lastVSyncTick = currentCdStreamTick(runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdStSeek(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        restartCdStreamAt(getRegU32(ctx, 4), runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdStSeekF(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        restartCdStreamAt(getRegU32(ctx, 4), runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdStStart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t lbn = getRegU32(ctx, 4);
        const uint32_t modeAddr = getRegU32(ctx, 5);
        uint8_t spindleControl = 0u;
        if (const uint8_t *mode = getConstMemPtr(rdram, modeAddr); mode)
        {
            spindleControl = mode[1u];
        }

        restartCdStreamAt(lbn, runtime);
        g_cdStreamTiming.active = true;
        g_cdStreamTiming.paused = false;
        g_cdStreamTiming.sectorsPerSecond = dvdStreamSectorsPerSecond(spindleControl);
        g_cdStReadTraceCount = 0u;

        notifyMpegCdStreamStart(runtime);

        std::cerr << "[sceCdStStart] lbn=0x" << std::hex << g_cdStreamingLbn
                  << " endLbn=0x" << g_cdStreamingEndLbn << std::dec
                  << " rate=" << g_cdStreamTiming.sectorsPerSecond << " sectors/s"
                  << " buffer=" << g_cdStreamTiming.capacitySectors << " sectors"
                  << " bank=" << g_cdStreamTiming.sectorsPerBank << " sectors"
                  << std::endl;
        setReturnS32(ctx, 1);
    }

    void sceCdStStat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t buffered = bufferedCdStreamSectors(runtime);
        const uint32_t bankSize = std::max(1u, g_cdStreamTiming.sectorsPerBank);
        setReturnS32(ctx, static_cast<int32_t>((buffered / bankSize) * bankSize));
    }

    void sceCdStStop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        updateCdStreamProduction(runtime);
        g_cdStreamTiming.active = false;
        g_cdStreamTiming.paused = false;
        notifyMpegCdStreamEof(runtime);
        setReturnS32(ctx, 1);
    }

    void sceCdSyncS(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceCdTrayReq(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t statusPtr = getRegU32(ctx, 5);
        if (uint32_t *status = reinterpret_cast<uint32_t *>(getMemPtr(rdram, statusPtr)); status)
        {
            *status = 0;
        }
        setReturnS32(ctx, 1);
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.cpp -----
#include "Common.h"
#include "Dispatcher.h"
#include "System.h"

namespace ps2_syscalls
{
    bool dispatchNumericSyscall(uint32_t syscallNumber, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (dispatchSyscallOverride(syscallNumber, rdram, ctx, runtime))
        {
            return true;
        }

        switch (syscallNumber)
        {
        case 0x01:
            ResetEE(rdram, ctx, runtime);
            return true;
        case 0x02:
            GsSetCrt(rdram, ctx, runtime);
            return true;
        case 0x04:
            ExitThread(rdram, ctx, runtime);
            return true;
        case 0x10:
            AddIntcHandler(rdram, ctx, runtime);
            return true;
        case 0x11:
            RemoveIntcHandler(rdram, ctx, runtime);
            return true;
        case 0x12:
            AddDmacHandler(rdram, ctx, runtime);
            return true;
        case 0x13:
            RemoveDmacHandler(rdram, ctx, runtime);
            return true;
        case 0x14:
            EnableIntc(rdram, ctx, runtime);
            return true;
        case 0x15:
            DisableIntc(rdram, ctx, runtime);
            return true;
        case 0x16:
            EnableDmac(rdram, ctx, runtime);
            return true;
        case 0x17:
            DisableDmac(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1A):
            iEnableIntc(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1B):
            iDisableIntc(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1C):
            iEnableDmac(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1D):
            iDisableDmac(rdram, ctx, runtime);
            return true;
        case 0x18:
        case 0xFC:
            SetAlarm(rdram, ctx, runtime);
            return true;
        case 0x19:
        case 0xFE:
            CancelAlarm(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1E):
        case static_cast<uint32_t>(-0xFD):
            iSetAlarm(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x1F):
        case static_cast<uint32_t>(-0xFF):
            iCancelAlarm(rdram, ctx, runtime);
            return true;
        case 0x20:
            CreateThread(rdram, ctx, runtime);
            return true;
        case 0x21:
            DeleteThread(rdram, ctx, runtime);
            return true;
        case 0x22:
            StartThread(rdram, ctx, runtime);
            return true;
        case 0x23:
            ExitThread(rdram, ctx, runtime);
            return true;
        case 0x24:
            ExitDeleteThread(rdram, ctx, runtime);
            return true;
        case 0x25:
        case static_cast<uint32_t>(-0x26):
            TerminateThread(rdram, ctx, runtime);
            return true;
        case 0x29:
            ChangeThreadPriority(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x2A):
            iChangeThreadPriority(rdram, ctx, runtime);
            return true;
        case 0x2B:
            RotateThreadReadyQueue(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x2C):
            iRotateThreadReadyQueue(rdram, ctx, runtime);
            return true;
        case 0x2D:
            ReleaseWaitThread(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x2E):
            iReleaseWaitThread(rdram, ctx, runtime);
            return true;
        case 0x2F:
        case static_cast<uint32_t>(-0x2F):
            GetThreadId(rdram, ctx, runtime);
            return true;
        case 0x30:
            ReferThreadStatus(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x31):
            iReferThreadStatus(rdram, ctx, runtime);
            return true;
        case 0x32:
            SleepThread(rdram, ctx, runtime);
            return true;
        case 0x33:
            WakeupThread(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x34):
            iWakeupThread(rdram, ctx, runtime);
            return true;
        case 0x35:
            CancelWakeupThread(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x36):
            iCancelWakeupThread(rdram, ctx, runtime);
            return true;
        case 0x37:
        case static_cast<uint32_t>(-0x38):
            SuspendThread(rdram, ctx, runtime);
            return true;
        case 0x39:
        case static_cast<uint32_t>(-0x3A):
            ResumeThread(rdram, ctx, runtime);
            return true;
        case 0x3C:
            SetupThread(rdram, ctx, runtime);
            return true;
        case 0x3D:
            SetupHeap(rdram, ctx, runtime);
            return true;
        case 0x3E:
            EndOfHeap(rdram, ctx, runtime);
            return true;
        case 0x40:
            CreateSema(rdram, ctx, runtime);
            return true;
        case 0x41:
            DeleteSema(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x49):
            iDeleteSema(rdram, ctx, runtime);
            return true;
        case 0x42:
            SignalSema(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x43):
            iSignalSema(rdram, ctx, runtime);
            return true;
        case 0x44:
            WaitSema(rdram, ctx, runtime);
            return true;
        case 0x45:
            PollSema(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x46):
            iPollSema(rdram, ctx, runtime);
            return true;
        case 0x47:
            ReferSemaStatus(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x48):
            iReferSemaStatus(rdram, ctx, runtime);
            return true;
        case 0x4A:
            SetOsdConfigParam(rdram, ctx, runtime);
            return true;
        case 0x4B:
            GetOsdConfigParam(rdram, ctx, runtime);
            return true;
        case 0x50:
            CreateEventFlag(rdram, ctx, runtime);
            return true;
        case 0x51:
            DeleteEventFlag(rdram, ctx, runtime);
            return true;
        case 0x52:
            SetEventFlag(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x53):
            iSetEventFlag(rdram, ctx, runtime);
            return true;
        case 0x54:
            ClearEventFlag(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x55):
            iClearEventFlag(rdram, ctx, runtime);
            return true;
        case 0x56:
            WaitEventFlag(rdram, ctx, runtime);
            return true;
        case 0x57:
            PollEventFlag(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x58):
            iPollEventFlag(rdram, ctx, runtime);
            return true;
        case 0x59:
            ReferEventFlagStatus(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x5A):
            iReferEventFlagStatus(rdram, ctx, runtime);
            return true;
        case 0x5A:
            Copy(rdram, ctx, runtime);
            return true;
        case 0x5B:
            GetEntryAddress(rdram, ctx, runtime);
            return true;
        case 0x5C:
        case static_cast<uint32_t>(-0x5C):
            EnableIntcHandler(rdram, ctx, runtime);
            return true;
        case 0x5D:
        case static_cast<uint32_t>(-0x5D):
            DisableIntcHandler(rdram, ctx, runtime);
            return true;
        case 0x5E:
        case static_cast<uint32_t>(-0x5E):
            EnableDmacHandler(rdram, ctx, runtime);
            return true;
        case 0x5F:
        case static_cast<uint32_t>(-0x5F):
            DisableDmacHandler(rdram, ctx, runtime);
            return true;
        case 0x61:
            EnableCache(rdram, ctx, runtime);
            return true;
        case 0x62:
            DisableCache(rdram, ctx, runtime);
            return true;
        case 0x64:
            FlushCache(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x68):
            iFlushCache(rdram, ctx, runtime);
            return true;
        case 0x6E:
            SetOsdConfigParam2(rdram, ctx, runtime);
            return true;
        case 0x6F:
            GetOsdConfigParam2(rdram, ctx, runtime);
            return true;
        case 0x70:
            GsGetIMR(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x70):
            iGsGetIMR(rdram, ctx, runtime);
            return true;
        case 0x71:
            GsPutIMR(rdram, ctx, runtime);
            return true;
        case static_cast<uint32_t>(-0x71):
            iGsPutIMR(rdram, ctx, runtime);
            return true;
        case 0x73:
            SetVSyncFlag(rdram, ctx, runtime);
            return true;
        case 0x74:
            SetSyscall(rdram, ctx, runtime);
            return true;
        case 0x76:
        case static_cast<uint32_t>(-0x76):
            ps2_stubs::sceSifDmaStat(rdram, ctx, runtime);
            return true;
        case 0x77:
        case static_cast<uint32_t>(-0x77):
            ps2_stubs::sceSifSetDma(rdram, ctx, runtime);
            return true;
        case 0x78:
        case static_cast<uint32_t>(-0x78):
            ps2_stubs::sceSifSetDChain(rdram, ctx, runtime);
            return true;
        // SIF register syscalls. sceSifInitCmd (0x11A480) issues syscall 0x7A and the
        // runtime answered "Unimplemented PS2 syscall" 11 271 times, with zero CD reads
        // and a black screen (run168). Identified from the disassembly, not guessed:
        //   0x118B60: `li v1,0x79; syscall` called with (0x80000000, value) then
        //             (0x80000001, address) -> TWO arguments -> sceSifSetReg(reg,val)
        //   0x118B70: `li v1,0x7A; syscall` called with (0x80000000), (4), (2)
        //             -> ONE argument -> sceSifGetReg(reg)
        // The neighbours confirm the family: 0x76 DmaStat, 0x77 SetDma, 0x78 SetDChain.
        // Both handlers ALREADY exist in Stubs/SIF.cpp and read a0/a1, exactly the
        // syscall convention - only the dispatch branch was missing.
        // Bit 31 of `reg` is the PS2 convention (0x80000000 | SIF register number).
        case 0x79:
        case static_cast<uint32_t>(-0x79):
            ps2_stubs::sceSifSetReg(rdram, ctx, runtime);
            return true;
        case 0x7A:
        case static_cast<uint32_t>(-0x7A):
            ps2_stubs::sceSifGetReg(rdram, ctx, runtime);
            return true;
        case 0x7F:
            GetMemorySize(rdram, ctx, runtime);
            return true;
        case 0x82:
            InitTLB(rdram, ctx, runtime);
            return true;
        case 0x7C:
        case static_cast<uint32_t>(-0x7C):
            Deci2Call(rdram, ctx, runtime);
            return true;
        case 0x83:
            FindAddress(rdram, ctx, runtime);
            return true;
        case 0x85:
            SetMemoryMode(rdram, ctx, runtime);
            return true;
        default:
            return false;
        }
    }
}

----- END FILE -----


----- FILE: dx11_work/03_impl/round5_elf_recon.md -----
# round5 ELF / 真机启动 侦察报告（只读，未修改参考目录）

> 阶段 A 侦察结论。本报告只做只读查阅：`C:\Users\nb\Desktop\ApeEscape3_Recomp` 全程未改、未删；
> 本地 `ps2xRuntime\` 源码未改、未 commit；未操作 `baseline_build` 做构建/清理。
> 侦察时间：2026-12-22。

## 1. 结论摘要

- **可用 ELF**：`C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44`（亚洲版 Ape Escape 3，`SCAJ_201.44`），32-bit MIPS LE EXEC，entry `0x00100134`，6,157,436 字节。ELF 头校验通过，本地 `ps2EntryRunner.exe` 的 `loadELF()` 接受该格式（magic / class / endian / machine / type 全部匹配）。
- **我们的 runner 直接接收 ELF 路径作为 argv[1]**：本地 `main.cpp` 无 `--help`/`--iso` 等参数解析；`argv[1]` 非空即当作 guest ELF 路径（打印 `Using argv boot path`），随后 `runtime.loadELF(path)`。
- **不能直接照搬参考仓库的启动方式**：参考 exe 是同一上游分叉的**重度补丁静态重编译构建**（链接 23k+ 生成函数、内置 IsoDisc 光盘层、config.toml 桩表注册、PS2X_FRONTEND/SDL/RD 开关等）；我们的 baseline runner 是本地上游树构建，**没有 ISO 光盘层、没有 config.toml 桩表注册**，直接跑零售 ELF 能否启动存在阻断风险（见 §6）。
- **三后端现状**（当前 baseline_build 缓存：`PS2X_ENABLE_DX11=OFF`、`PS2X_ENABLE_OPENGL=ON`）：CPU 默认可用；GL 已编入可经 env 选用；DX11 **未编入当前 exe**，env 打开也不会走 DX11，需先 `PS2X_ENABLE_DX11=ON` 重编。
- ISO 根目录内确有同名 ELF（`SCAJ_201.44;1`，LSN 271，6,157,436 字节），与磁盘文件大小一致；**磁盘 ELF 已是提取好的副本，无需再从 ISO 解包**。

## 2. 可用 ELF 与 ELF 头解析

### 2.1 磁盘文件

| 项 | 值 |
|---|---|
| 绝对路径 | `C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44` |
| 大小 | 6,157,436 字节 |
| 头 16 字节 | `7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00` |
| EI_CLASS | `01` = 32-bit（ELFCLASS32） |
| EI_DATA | `01` = 小端（ELFDATA2LSB） |
| EI_VERSION | `01` |
| e_type | `0x0002` = ET_EXEC（可执行文件） |
| e_machine | `0x0008` = EM_MIPS（R5900/EE 属 MIPS 族） |
| e_entry | `0x00100134` |
| e_phoff | 52；e_shoff 6,156,596 |

本地 `ps2_runtime.cpp::loadELF()` 的校验顺序（`ps2xRuntime/src/lib/ps2_runtime.cpp` 877–926 行）：
magic == `\x7FELF` → `elf_class==1`（32-bit）→ `endianness==1`（LE）→ `machine==EM_MIPS` → `type==ET_EXEC`。本文件逐项通过；段表范围校验也在代码内。

### 2.2 ISO 内对应条目（参考日志证据，未解包）

来自 `logs/run_20261221_040805.log`（IsoDisc 打开 ISO 后列出的根目录）：

```
[IsoDisc] Successfully opened ISO: C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso
[IsoDisc] Disc size: 2207350784 bytes (1077808 sectors), Root directory at LSN 261 (size 336 bytes)
  [IsoDisc] Entry: '.' LSN=261 Size=336 Flags=0x02
  [IsoDisc] Entry: '..' LSN=261 Size=336 Flags=0x02
  [IsoDisc] Entry: 'SYSTEM.CNF;1' LSN=270 Size=57 Flags=0x00
  [IsoDisc] Entry: 'SCAJ_201.44;1' LSN=271 Size=6157436 Flags=0x00
  [IsoDisc] Entry: 'IOPRP300.IMG;1' LSN=3278 Size=275345 Flags=0x00
  [IsoDisc] Entry: 'DATA.BIN;1' LSN=3413 Size=2179360768 Flags=0x00
```

- 磁盘 ELF 大小 6,157,436 == ISO 条目 Size 6157436，互为印证。
- 参考仓库 `scripts/extract_iso_elf.py` 提供只读 ISO9660 根目录文件提取（`python scripts/extract_iso_elf.py <iso> <name> <out>`）；本轮未使用，磁盘 ELF 已在。
- 备用 ISO：`C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso`（2,207,350,784 字节，只读参考，未改动）。

## 3. 我们的 runner：启动方式、参数、依赖文件

### 3.1 二进制位置与现状

| 项 | 值 |
|---|---|
| 我们的 runner | `C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe` |
| 大小 / 构建时间 | 2,593,280 B / 2026-12-22 01:30:49 |
| 同目录运行时 DLL | 33 个文件（ffmpeg-61 系列、SDL2.dll、raylib/imgui 依赖等），DLL 与 exe 同目录 |
| 源码入口 | `ps2xRuntime/src/main.cpp`（`int main(int argc, char *argv[])`） |

### 3.2 命令行参数解析（代码确认）

`main.cpp` 143–164、167–249 行：

- 无 `--help`、`--iso`、`--backend` 等开关解析；`argv[1]` 只要非空即作为 guest ELF 路径：
  - `argc >= 2 && argv[1][0] != '\0'` → 打印 `Using argv boot path`，返回 `argv[1]`。
  - 无 argv[1] 时才走编译期 `PS2X_DEFAULT_BOOT_ELF`（当前缓存为空字符串）；都没有则抛 `Unable to determine executable path...`。
- 流程：`runtime.initialize(title)`（raylib 开窗 + 音频设备）→ `runtime.loadELF(filePathStr)`（失败打印 `Failed to load ELF file: <path>`，返回 1）→ `runtime.run()`。
- 注意：`--help` 不会被识别为帮助参数，会被当成 ELF 文件名，随后在 `loadELF` 打开阶段失败（`Failed to open ELF file: --help` / 无效 magic）。

### 3.3 启动命令（阶段 B 待试）

工作目录建议为 exe 所在目录（DLL 与 IO 相对路径依赖）；IO 路径由 ELF 所在目录推导（`configureIoPathsFromElf`：`hostRoot/cdRoot = ELF 目录`，`mcRoot = ELF 目录/mc0`）。

```powershell
$exe = 'C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe'
& $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
```

后端对照试跑（CPU / GL；DX11 见 §4）：

```powershell
# CPU（默认）
& $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
# GL
$env:PS2X_GS_BACKEND='gl'; & $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
```

### 3.4 必需 / 可选文件与 env（本地源码口径）

- **ps2x.ini**：本地运行时**不解析**任何 ini/config 文件（`ps2xRuntime` 全树 grep 无 `ps2x.ini`/`PS2X_NO_CONFIG`/config.toml 读取点）；不需要在 exe 旁放 `ps2x.ini`。参考仓库的 `ps2x.ini`（renderer/aspect/msaa/window/vsync 等）是补丁版运行时才读。
- **config.toml**：本地无桩表注册机制（无 `registerConfigStubs`/toml 加载点）；参考仓库是运行时从 `config_scaj201.toml`（202 桩）/`config.toml`（589 桩）注册函数表。
- **ISO / PS2X_ISO**：本地 `CD.cpp` 是计时桩，源码内无 `getenv("PS2X_ISO")`、无 IsoDisc/光盘打开；env `PS2X_ISO`、CLI `--iso` 在本地均无效。
- **数据目录**：记忆卡目录 `mc0/` 按 ELF 目录推导；本地仓库根已有 `mc0/`、`mc1/`。
- **raylib 窗口**：启动即 `InitWindow`（`HOST_WINDOW_WIDTH/HEIGHT`），随后 `InitAudioDevice`；运行期 F1 调试面板（`PS2X_ENABLE_DEBUG_UI=ON` 已编入）。

## 4. 三后端（CPU / DX11 / GL）可行性与 env

### 4.1 当前 baseline_build 编译开关（CMakeCache 实测）

| 开关 | 值 | 说明 |
|---|---|---|
| `PS2X_ENABLE_DX11` | **OFF** | DX11 后端源码未编入当前 exe |
| `PS2X_ENABLE_OPENGL` | **ON** | GL 后端（旧 `gs/gl/` + 新 `gs/glhw/`）已编入 |
| `PS2X_ENABLE_FFMPEG` | ON | MPEG 视频解码 |
| `PS2X_ENABLE_AGRESSIVE_LOGS` | ON | 详细日志 |
| `PS2X_ENABLE_DEBUG_UI` | ON | rlImGui 调试面板 |
| `PS2X_ENABLE_SCCACHE` | ON（但 `PS2X_SCCACHE_PROGRAM=NOTFOUND`） | 本轮 A1 已装 sccache，阶段 B 注入 launcher |

### 4.2 后端选择 env（本地源码实测）

工厂入口：`gs_frontend.cpp::CreateDefaultRasterBackend`；CPU 为兜底默认。

| 后端 | 选用 env（等价别名） | 当前 exe 是否可用 | 代码位置 |
|---|---|---|---|
| CPU | 无 env（默认 `GSCpuBackend`）；`PS2X_GS_BACKEND=cpu` | ✅ 可用 | `gs/gs_cpu_backend.cpp` |
| GL | `PS2X_GS_BACKEND=gl`（或 `opengl`）；别名 `PS2X_GS_GL=1` / `PS2X_GL=1` | ✅ 已编入，可试 | `gs/gl/gs_gl_backend.cpp`、`gs/glhw/gs_gl_hw_backend.cpp` |
| DX11 | `PS2X_GS_BACKEND=dx11`；别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1` | ❌ 当前未编入；即使设 env 也不会走 DX11 | `gs/dx11/gs_dx11_backend.cpp`（需 `PS2X_ENABLE_DX11=ON` 重编） |

后端解析证据：
- `gs/glhw/gs_gl_hw_backend.cpp:1497` `ShouldSelectGSGlHwBackendFromEnv()`：`PS2X_GS_BACKEND∈{gl,opengl}` 或 `PS2X_GS_GL/PS2X_GL=1/true/on`。
- `gs/dx11/gs_dx11_config.cpp:74`：`PS2X_GS_BACKEND=dx11|cpu`；`PS2X_GS_DX11/PS2X_DX11` 别名在 104 行附近。
- 参考文档 `docs/DX11_OLDPC.md` §3：设备/着色器/初始化失败自动回退 CPU 后端，不直接崩溃。

### 4.3 对照相关 env（本地源码，按用途分组）

- **后端对比**：`PS2X_GS_COMPARE=1`（CPU 与 GPU 后端画面比对）；`PS2X_GS_COMPARE_TOLERANCE=<0..255>`。
- **DX11 调参**：`PS2X_GS_DX11_HW_RT`、`PS2X_GS_DX11_BATCH`、`PS2X_GS_DX11_RING_REUSE`、`PS2X_GS_DX11_D1D2`、`PS2X_GS_DX11_GPU_TIMING`、`PS2X_GS_DX11_CLUT_SLOTS`、`PS2X_GS_DX11_PERF_PROBE`、`PS2X_GS_DX11_DIAG_INTERVAL`、`PS2X_GS_DX11_ERR_CHECK_BUDGET`、`PS2X_GS_DX11_PERF_LADDER`、`PS2X_GS_DX11_TARGET_FPS`、`PS2X_GS_DX11_CPU_ASYNC`、`PS2X_GS_DX11_WARP`；故障注入 `PS2X_GS_FAIL_TEST=context|shaders`。
- **GL 调参**：`PS2X_GL_GPU_RASTER`、`PS2X_GL_DUAL_SUBMIT`、`PS2X_GL_DEBUG`、`PS2X_GL_FORCE_GLSL330`、`PS2X_GL_TOPO_EXPAND`、`PS2X_GL_PATH`、`PS2X_GL_RING_MB`、`PS2X_GL_MAX_BATCH_VERTS`、`PS2X_GL_PBO_READBACK`、`PS2X_GL_PBO_NONBLOCK`、`PS2X_GL_PERSISTENT_RING`、`PS2X_GL_ENABLE_DEPTH`、`PS2X_GL_DIAG`、`PS2X_GL_REUSE_CURRENT_CTX`、`PS2X_GL_SHADER_DIR`、`PS2X_GL_FAIL_TEST`。
- **运行 / 性能**：`PS2X_GS_ASYNC`、`PS2X_PERF_LOG`、`PS2X_UPLOAD_OPTIMIZE`、`PS2X_AUDIO_CAPTURE`、`PS2X_GS_STATS`、`PS2X_GS_THREADS`、`PS2X_CPU_FAST_QUEUE`、`PS2X_CPU_AVX2`、`PS2X_GS_RASTER_THREADS`、`PS2X_CPU_DIRTY_PRESENT`；VU1：`PS2X_VU1_NATIVE`、`PS2X_VU1_FORCE_FALLBACK_REPLAY`、`PS2X_VU1_UNDO_CHECK`。

## 5. 我们的 runner 与参考 exe 是否同一代码库 / 是否直接可用

### 5.1 二进制对照

| 项 | 我们的 baseline runner | 参考 exe（ApeEscape3_Recomp） |
|---|---|---|
| 路径 | `…\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe` | `…\build\PS2Recomp\ps2xRuntime\ps2EntryRunner.exe` |
| 大小 | 2,593,280 B | 2,097,152 B |
| 链接库 | `ps2_runtime.lib` 33.1 MB，无生成代码 | `ps2_runtime.lib` 382.2 MB + 静态链接 recomp_source（23,351 个生成 .cpp） |
| 上游关系 | 本地 `ps2recomp` 树（PS2Recomp 分叉） | 同一上游分叉的**补丁 fork**（子模块 `PS2Recomp/` 镜像本地目录结构） |

### 5.2 参考 fork 相对本地多出的补丁（源码 diff 要点）

参考 `PS2Recomp/ps2xRuntime/src/main.cpp` 与本地 `main.cpp` 对比：

1. **ISO 光盘层**：`#include "Stubs/IsoDisc.h"`；解析 `--iso <path>` 与尾随 `.iso` 参数 → `IsoDisc::instance().open(...)`；本地 `main.cpp` 无此项。`Stubs/IsoDisc.cpp/.h` 为参考新增（本地 Stubs 目录无此文件）。
2. **静态重编译函数表**：main 启动即打印 `g_ps2RecompiledFunctionTableBase/End/SlotCount` 与表指针；参考 exe 链接 23k+ 生成函数。本地运行时保留同名表变量，但无生成代码链接时表槽为空。
3. **前端 / 渲染开关**：`PS2X_FRONTEND=sdl`、`PS2X_SDL_RD=1` 及 `PS2X_RD_VIEW/TAKEOVER/FBTEX/SNAP/2DLATE/FORCECLASSIC`、`PS2X_NO_CONFIG` 等 env 处理；本地无。
4. **配置 / 桩表**：参考运行时读 `ps2x.ini`；运行时从 `config.toml`/`config_scaj201.toml` 注册桩函数表（日志见下）；本地无。
5. **游戏覆盖钩子门控**：参考 `ps2_runtime.cpp` 内美版专属补丁经 `ps2x_guest::guestIsUS()` 门控（Asia 不套美版钩子）；本地无该版本判定层。

### 5.3 参考运行日志证据（`logs/run_20261221_040805.log`）

```
[lb2] ON
[cfg] ps2x.ini: renderer=classic aspect=4:3 aspect_max=21:9 msaa=(unset) window=(unset) fullscreen=0 vsync=fifo render_scale=100 hud_anchor=edge enhanced=(unset)
[sdl] rd env: VIEW=(unset) TAKEOVER=(unset) FBTEX=(unset) SNAP=(unset) 2DLATE=(unset) FORCECLASSIC=(unset)
[boot] runner started
[boot] tableBase=0x100000 tableEnd=0x61af28 slotCount=1338314 table[0]=00007FF775679AA0 table[77]=00007FF77567B060
[IsoDisc] Successfully opened ISO: C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso
Using argv boot path
INFO: Initializing raylib 5.5
INFO: Platform backend: DESKTOP (GLFW)
...
ELF file loaded successfully. Entry point: 0x100134Starting execution at address 0x100134
[config-stubs] Registered 202 stubs from C:\Users\nb\Desktop\ApeEscape3_Recomp\build\PS2Recomp\ps2xRuntime\..\..\..\config_scaj201.toml into function table (388 stubs unmatched in runtime)
[decomp] skipped US-specific overrides for guest Asia
...
[fps] FPS: 4 (GS frames/sec), kicks=1, vsyncTick=18
[prof] fps=4 ee_ms=0.00 gs_ms=0.00 xfer_ms=0.00 present_ms=11.84 prims=0 pixels=0
```

要点：参考 exe 启动时依赖静态函数表 + 光盘层 + toml 桩表三件套；raylib 同为 5.5（GLFW/OpenGL present 路径）。

### 5.4 是否直接可用

- **不能直接等同参考 exe 跑游戏**：我们的 runner 是通用上游运行时 + EE 调度器，把原始 ELF 载入后由本地解释/调度路径执行；参考 exe 跑的是预先重编译好的本机代码。两者兼容画像不同。
- **可做的直接尝试**：阶段 B 用 §3.3 命令行把磁盘 ELF 喂给我们的 runner，观察能否过 ELF 加载、进入 EE 执行、输出早期 vblank/统计；这是验证本地运行时覆盖度的最小闭环。
- **同代码库判定**：目录结构、`ps2xRuntime/CMakeLists.txt`、`main.cpp` 骨架、EE 调度器/GS/VU/VIF 子系统命名一致，属同一 PS2Recomp 分叉；参考 fork 在其上做了光盘层、桩表、前端开关与游戏钩子补丁。

## 6. 阻断点预判（阶段 B 真机验证项）

1. **无 ISO 光盘层**：本地 `CD.cpp` 无光盘文件读取，游戏经 IOP/RPC 流式读取 `DATA.BIN`（2.18 GB）时拿不到数据；参考日志可见大量 `CID1:Getstat/ReadPath` 与 `[dvd]` 读盘记录，本地运行时对应桩很可能返回空/零数据，启动早期即可能卡死或空转。
2. **缺 toml 桩表与扩展 HLE RPC**：参考构建额外注册 202 个 Asia 桩（388 桩未匹配）；本地内置 Stubs/*.cpp 覆盖有限，零售游戏的 IOP SIF/RPC/文件/记忆卡/手柄/音频服务可能落到 `Unimplemented` 桩。
3. **EE 解释/调度覆盖度未知**：本地运行时依赖 `m_eeScheduler->run()` 执行 guest 代码；R5900 指令/异常/协处理器覆盖度未在本轮核实，零售 ELF 能否跑到标题画面无把握。
4. **DX11 后端未编入**：当前 exe 只能 CPU/GL 对照；要做三后端对比需先 `cmake -DPS2X_ENABLE_DX11=ON` 重编（阶段 B 由主控安排，不在本轮动作范围）。
5. **参考启动脚本口径**：`scripts/run.ps1` 传参为 `<ELF> --iso <ISO>`；README 给出的 env 组合 `PS2X_FRONTEND=sdl`、`PS2X_SDL_RD=1`、`PS2X_GS_VULKAN=1`、`PS2X_GS_ASYNC=1`、`PS2X_VIF1_ASYNC=1`、`PS2X_EEDC=1` 均属参考 fork/SDL3-Vulkan 路径，本地 baseline 不支持这些 env，照搬无效。

## 7. 本轮产出文件（阶段 A，未执行构建）

- `dx11_work/03_impl/enable_sccache.ps1`：保留式 configure 注入 sccache launcher（脚本已写，未执行）。
- `dx11_work/03_impl/measure_sccache.ps1`：no-op / touch / 重复 touch 三趟增量构建计时 + sccache 命中率统计（脚本已写，未执行）。
- 本报告：`dx11_work/03_impl/round5_elf_recon.md`。

> 阶段 B 待主控指令：在 baseline_build 启用 sccache 并计时；跑 ELF 三后端（CPU/GL；DX11 视重编安排）对照，真实输出写 `round5_elf_compare_*.txt`；若跑不起来，记录阻断点、已尝试命令与输出。

----- END FILE -----

