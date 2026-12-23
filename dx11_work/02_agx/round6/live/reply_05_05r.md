生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 补全Patch代码
模型输出:
## 1. 续完补丁 2（`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`）

- **落点**：完整替换 `GSCpuBackend::ResetUnlocked`、`GSCpuBackend::CaptureFrameNow`，并在 `CaptureFrameNow` 之后插入 `BindSnapshotMemoryView` 与 `SnapshotVramAndTakeDirtyNow`。
- **失效口径**：`InitializeNow`（重绑 VRAM / 设备重建）与 `ResetNow`（显式 Reset）均调用 `ResetUnlocked()`，对 `m_liveDirtyDelta`/`m_capturedDirtyDelta` 置 `SetFullInvalidate()` 并对 `m_dirtyPresent` 调 `InvalidateAll()`；`~GSCpuBackend()`（Shutdown）先 `SetAsync(false)` 排空并 join GS 线程，再在 `m_mutex` 下 `WaitInFlightUnlocked()`，随后安全析构全部成员。

```cpp
void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;

    // 仅在活后端初始化/重置时解析一次开关，禁止在 Submit/Present 热路径调 getenv。
    const bool reqBookkeeping = ps2x::gs::cpu::LoadCpuDirtyPresentEnabledFromEnv();
    const bool reqRead = ps2x::gs::cpu::LoadCpuDirtyPresentReadEnabledFromEnv();
    m_dirtyPresentEnabled = reqBookkeeping;
    // 读侧行级解码强依赖写侧簿记；若仅设 READ=1 而未开 PRESENT=1，强制回退全帧防残影。
    m_dirtyPresentReadEnabled = reqBookkeeping && reqRead;

    if (!m_liveDirtyDelta)
        m_liveDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
    m_liveDirtyDelta->SetFullInvalidate();
    {
        std::lock_guard<std::mutex> capLock(m_captureMutex);
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        m_capturedDirtyDelta->SetFullInvalidate();
    }
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        if (!m_dirtyPresent)
            m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
        m_dirtyPresent->SetEnabled(m_dirtyPresentEnabled);
        m_dirtyPresent->InvalidateAll();
    }
}

void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    ps2x::gs::cpu::GSDirtyDelta takenDelta;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
        // 与 VRAM 快照在同一 m_mutex 临界区内抽走写侧增量，确保增量与该 vblank 帧严格对齐。
        if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        {
            takenDelta = *m_liveDirtyDelta;
            m_liveDirtyDelta->Clear();
        }
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
    if (m_dirtyPresentEnabled)
    {
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        // 连续多次 vblank 捕获未消费时合并增量，防止中间帧脏行丢失。
        m_capturedDirtyDelta->MergeFrom(takenDelta);
    }
}

void GSCpuBackend::BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept
{
    // 无状态解码视图：不触发 ResetUnlocked、不重读环境变量、不清空活后端簿记。
    m_vram = vram;
    m_vramSize = vramSize;
}

void GSCpuBackend::SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out,
                                               ps2x::gs::cpu::GSDirtyDelta &outDelta) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        outDelta.MergeFrom(*m_liveDirtyDelta);
        m_liveDirtyDelta->Clear();
    }
}
```

## ② 读侧行级解码接线

### 结论与 header 需修正处
- **单像素与整行合并成最小重绘矩形**：
  - `MarkSinglePixelDirty(psm, base, bw, x, y)` 将单像素归约为 `[y, y]` 行并标记所属 VRAM 页；`SubmitNow` / `ClearFramebufferNow` / `UploadImageNow` / `PerformLocalToLocalTransfer` 记录 `[y0, y1]` 行区间，均按位或合入 `GSDirtyDelta`。
  - 读侧 `ApplyDirtyDelta` 将同布局（`fbp/fbw/psm` 一致）的 VRAM 绝对行平移 `-slot.key.dby` 合入显示局部 `slot.dirtyRows`，异布局别名写合入 `slot.dirtyPages`。
  - `BeginPresentSlot` 合并 `slot.dirtyRows` 与 `ProjectDirtyPagesToRows(*chosen, outRowsToDecode)` 得到最终显示局部掩码：`CopyFrameToHostRgba` 逐行判 `TestRow(y)`，**仅重绘脏行、未脏行保留上一帧 `slot->rgba`**；`ComputeDirtyBand` 扫描合并后的位图得出最小包围矩形 `[y0, y1]` 存入 `lastDirtyY0_/lastDirtyY1_`。
- **原 `gs_cpu_dirty_present.h` 4 处必须修正的缺陷**：
  1. **`dby` 坐标系不一致**：原 `MarkFrameRowsDirty` 用 VRAM 绝对行写 `slot.dirtyRows`，而 `ProjectDirtyPagesToRows` 输出显示局部行（已减 `dby`）；修正为 `UnionShiftedFrom` 统一转 `[0, height - 1]`。
  2. **非页对齐 `fbpBlocks` 漏页**：`(fbpBlocks & 31u) != 0u` 时 swizzle 块会溢出到 `page + 1`（与 `gs_cpu_backend.cpp` 的 `pageSpan()` 一致）；在写侧记页与 `ProjectDirtyPagesToRows` 均补齐 `+1` 页投影。
  3. **清位非原子**：原 `BeginPresentSlot` 在解码前就清空了 `dirtyRows`/`dirtyPages`，解码失败会留污染槽；改为解码后显式调 `CommitPresentSlot`（成功清位）或 `AbortPresentSlot`（失败作废回退全帧）。
  4. **双 CRT 未拦截**：`BeginPresentSlot` 补充 `key.dualCrt != 0u` 直接返回 `nullptr` 回退全帧。

### 完整文件：`ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h`

=== FILE: ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h ===
```h
#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2x::gs::cpu
{

static constexpr uint32_t kCpuVramPages = 512u;    // 4 MiB / 8 KB
static constexpr uint32_t kCpuPageWords = kCpuVramPages / 64u;
static constexpr uint32_t kCpuMaxScanlines = 2048u;
static constexpr uint32_t kCpuRowWords = kCpuMaxScanlines / 64u;
static constexpr uint32_t kCpuCacheSlotCount = 2u; // 覆盖双缓冲 FBP A/B

struct GSDirtyScanlineMask
{
    std::array<uint64_t, kCpuRowWords> words{};
    bool fullFrame = true;

    void Clear() noexcept
    {
        words.fill(0ull);
        fullFrame = false;
    }

    void SetFullFrame() noexcept
    {
        words.fill(~0ull);
        fullFrame = true;
    }

    void SetRow(uint32_t y) noexcept
    {
        if (y >= kCpuMaxScanlines)
            return;
        words[y >> 6u] |= (1ull << (y & 63u));
    }

    void SetRowRange(uint32_t y0, uint32_t y1) noexcept
    {
        if (y0 >= kCpuMaxScanlines || y0 > y1)
            return;
        const uint32_t endY = std::min<uint32_t>(y1, kCpuMaxScanlines - 1u);
        for (uint32_t y = y0; y <= endY; ++y)
            SetRow(y);
    }

    bool TestRow(uint32_t y) const noexcept
    {
        if (fullFrame)
            return true;
        if (y >= kCpuMaxScanlines)
            return false;
        return (words[y >> 6u] & (1ull << (y & 63u))) != 0ull;
    }

    void UnionWith(const GSDirtyScanlineMask &other) noexcept
    {
        if (other.fullFrame)
        {
            SetFullFrame();
            return;
        }
        for (uint32_t i = 0u; i < kCpuRowWords; ++i)
            words[i] |= other.words[i];
    }

    // 将 VRAM 绝对行掩码平移 -originY 后合入显示局部坐标 [0, maxHeight - 1]
    void UnionShiftedFrom(const GSDirtyScanlineMask &src, uint32_t originY, uint32_t maxHeight) noexcept
    {
        if (maxHeight == 0u)
            return;
        if (src.fullFrame)
        {
            SetFullFrame();
            return;
        }
        const uint32_t limit = std::min<uint32_t>(maxHeight, kCpuMaxScanlines);
        if (originY == 0u)
        {
            UnionWith(src);
            return;
        }
        for (uint32_t localY = 0u; localY < limit; ++localY)
        {
            const uint32_t vramY = originY + localY;
            if (vramY >= kCpuMaxScanlines)
                break;
            if (src.TestRow(vramY))
                SetRow(localY);
        }
    }

    bool ComputeDirtyBand(uint32_t maxHeight, uint32_t &outY0, uint32_t &outY1) const noexcept
    {
        if (maxHeight == 0u)
        {
            outY0 = 0u;
            outY1 = 0u;
            return false;
        }
        if (fullFrame)
        {
            outY0 = 0u;
            outY1 = maxHeight - 1u;
            return true;
        }
        uint32_t first = maxHeight;
        uint32_t last = 0u;
        const uint32_t limit = std::min<uint32_t>(maxHeight, kCpuMaxScanlines);
        for (uint32_t y = 0u; y < limit; ++y)
        {
            if (TestRow(y))
            {
                if (first == maxHeight)
                    first = y;
                last = y;
            }
        }
        if (first == maxHeight)
        {
            outY0 = 0u;
            outY1 = 0u;
            return false;
        }
        outY0 = first;
        outY1 = last;
        return true;
    }
};

struct GSCpuPresentCacheKey
{
    uint32_t fbp = 0u; // 统一使用块单位（256B），与写侧 RecordFrameRows 口径一致
    uint32_t fbw = 0u;
    uint8_t psm = 0u;
    uint8_t alphaNormalize = 0u;
    uint8_t dualCrt = 0u;
    uint8_t interlaceMode = 0u; // SMODE2 bits [1:0]
    uint32_t dbx = 0u;
    uint32_t dby = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t hostWidth = 0u;
    uint32_t hostHeight = 0u;
    uint64_t bgcolor = 0ull;
    uint64_t pmode = 0ull;

    bool operator==(const GSCpuPresentCacheKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm &&
               alphaNormalize == o.alphaNormalize && dualCrt == o.dualCrt &&
               interlaceMode == o.interlaceMode &&
               dbx == o.dbx && dby == o.dby &&
               width == o.width && height == o.height &&
               hostWidth == o.hostWidth && hostHeight == o.hostHeight &&
               bgcolor == o.bgcolor && pmode == o.pmode;
    }

    bool operator!=(const GSCpuPresentCacheKey &o) const noexcept
    {
        return !(*this == o);
    }
};

inline bool ParseDirtyPresentBoolEnv(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (!raw || raw[0] == '\0')
        return false;
    return std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0;
}

// 写侧簿记开关：默认 false（0），保持旧路径零开销。
inline bool LoadCpuDirtyPresentEnabledFromEnv() noexcept
{
    return ParseDirtyPresentBoolEnv("PS2X_CPU_DIRTY_PRESENT");
}

// 读侧行级解码开关：默认 false（0），且生效前提是 PS2X_CPU_DIRTY_PRESENT=1。
inline bool LoadCpuDirtyPresentReadEnabledFromEnv() noexcept
{
    return ParseDirtyPresentBoolEnv("PS2X_CPU_DIRTY_PRESENT_READ");
}

// Present 行数/耗时采样开关：默认 false（0）。
inline bool LoadCpuDirtyPresentStatsEnabledFromEnv() noexcept
{
    return ParseDirtyPresentBoolEnv("PS2X_CPU_DIRTY_STATS");
}

inline uint32_t DirtyPresentPageWidth(uint8_t psm) noexcept
{
    return (psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 ||
            psm == GS_PSM_T4HL || psm == GS_PSM_T4HH)
               ? 128u
               : 64u;
}

inline uint32_t DirtyPresentPageHeight(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
    case GS_PSM_T8:
    case GS_PSM_T8H:
        return 64u;
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 128u;
    default:
        return 32u;
    }
}

// 写侧增量脏记录：独立于读侧解码槽累积，避免异步 CaptureFrameNow 与 Present 的锁竞争与吞脏。
struct GSDirtyDelta
{
    struct FrameRecord
    {
        bool valid = false;
        uint32_t fbpBlocks = 0u;
        uint32_t fbwUnits = 0u;
        uint8_t psm = 0u;
        GSDirtyScanlineMask vramRows{};
        std::array<uint64_t, kCpuPageWords> touchedPages{};
    };

    bool fullInvalidate = false;
    std::array<FrameRecord, kCpuCacheSlotCount> frames{};
    // 超过 2 个不同目标缓冲时的溢出页集合，保守投影到全部读侧槽。
    std::array<uint64_t, kCpuPageWords> overflowPages{};

    void Clear() noexcept
    {
        fullInvalidate = false;
        for (auto &f : frames)
        {
            f.valid = false;
            f.vramRows.Clear();
            f.touchedPages.fill(0ull);
        }
        overflowPages.fill(0ull);
    }

    void SetFullInvalidate() noexcept
    {
        Clear();
        fullInvalidate = true;
    }

    void RecordFrameRows(uint32_t fbpBlocks,
                         uint32_t fbwUnits,
                         uint8_t psm,
                         uint32_t y0,
                         uint32_t y1) noexcept
    {
        if (fullInvalidate || y0 > y1)
            return;
        if (y0 >= kCpuMaxScanlines)
        {
            SetFullInvalidate();
            return;
        }
        const uint32_t clampedY1 = std::min<uint32_t>(y1, kCpuMaxScanlines - 1u);
        const uint32_t normFbw = std::max<uint32_t>(1u, fbwUnits);
        const uint32_t pageW = DirtyPresentPageWidth(psm);
        const uint32_t pageH = DirtyPresentPageHeight(psm);
        const uint32_t stridePixels = normFbw * 64u;
        const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
        const uint32_t basePage = (fbpBlocks >> 5u) & (kCpuVramPages - 1u);
        // 非页对齐基址（32 块 = 1 页）的 swizzle 块会跨入下一页，必须保守计入 +1 页。
        const bool unalignedBase = (fbpBlocks & 31u) != 0u;
        const uint32_t pyStart = y0 / pageH;
        const uint32_t pyEnd = clampedY1 / pageH;

        std::array<uint64_t, kCpuPageWords> pages{};
        for (uint32_t py = pyStart; py <= pyEnd; ++py)
        {
            const uint32_t rowBase = basePage + py * stridePages;
            for (uint32_t px = 0u; px < stridePages; ++px)
            {
                const uint32_t p = (rowBase + px) & (kCpuVramPages - 1u);
                pages[p >> 6u] |= (1ull << (p & 63u));
                if (unalignedBase)
                {
                    const uint32_t pNext = (p + 1u) & (kCpuVramPages - 1u);
                    pages[pNext >> 6u] |= (1ull << (pNext & 63u));
                }
            }
        }

        FrameRecord *dst = nullptr;
        for (auto &f : frames)
        {
            if (f.valid && f.fbpBlocks == fbpBlocks && f.fbwUnits == normFbw && f.psm == psm)
            {
                dst = &f;
                break;
            }
        }
        if (!dst)
        {
            for (auto &f : frames)
            {
                if (!f.valid)
                {
                    f.valid = true;
                    f.fbpBlocks = fbpBlocks;
                    f.fbwUnits = normFbw;
                    f.psm = psm;
                    f.vramRows.Clear();
                    f.touchedPages.fill(0ull);
                    dst = &f;
                    break;
                }
            }
        }

        if (dst)
        {
            dst->vramRows.SetRowRange(y0, clampedY1);
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                dst->touchedPages[w] |= pages[w];
        }
        else
        {
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                overflowPages[w] |= pages[w];
        }
    }

    void MergeFrom(const GSDirtyDelta &other) noexcept
    {
        if (fullInvalidate)
            return;
        if (other.fullInvalidate)
        {
            SetFullInvalidate();
            return;
        }
        for (uint32_t w = 0u; w < kCpuPageWords; ++w)
            overflowPages[w] |= other.overflowPages[w];

        for (const auto &src : other.frames)
        {
            if (!src.valid)
                continue;
            FrameRecord *dst = nullptr;
            for (auto &f : frames)
            {
                if (f.valid && f.fbpBlocks == src.fbpBlocks && f.fbwUnits == src.fbwUnits && f.psm == src.psm)
                {
                    dst = &f;
                    break;
                }
            }
            if (!dst)
            {
                for (auto &f : frames)
                {
                    if (!f.valid)
                    {
                        f = src;
                        dst = &f;
                        break;
                    }
                }
            }
            else
            {
                dst->vramRows.UnionWith(src.vramRows);
                for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                    dst->touchedPages[w] |= src.touchedPages[w];
            }
            if (!dst)
            {
                for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                    overflowPages[w] |= src.touchedPages[w];
            }
        }
    }
};

class GSCpuDirtyPresentCache
{
public:
    struct Slot
    {
        bool valid = false;
        GSCpuPresentCacheKey key{};
        std::vector<uint8_t> rgba;
        // 统一保存显示局部坐标 [0, key.height - 1] 的脏行掩码
        GSDirtyScanlineMask dirtyRows{};
        std::array<uint64_t, kCpuPageWords> dirtyPages{};
        uint64_t lastUseSeq = 0ull;
    };

    void ConfigureFromEnv() noexcept
    {
        enabled_ = LoadCpuDirtyPresentEnabledFromEnv();
        InvalidateAll();
    }

    void SetEnabled(bool enabled) noexcept
    {
        enabled_ = enabled;
        InvalidateAll();
    }

    bool IsEnabled() const noexcept { return enabled_; }

    void InvalidateAll() noexcept
    {
        for (auto &slot : slots_)
        {
            slot.valid = false;
            slot.dirtyRows.SetFullFrame();
            slot.dirtyPages.fill(~0ull);
        }
        lastDirtyY0_ = 0u;
        lastDirtyY1_ = 0u;
        lastWasFullFrame_ = true;
    }

    // 仅在 Present 线程持 m_presentCacheMutex 调用：将本次抽出的写侧增量合入持久槽。
    void ApplyDirtyDelta(const GSDirtyDelta &delta) noexcept
    {
        if (!enabled_)
            return;
        if (delta.fullInvalidate)
        {
            InvalidateAll();
            return;
        }
        for (auto &slot : slots_)
        {
            if (!slot.valid)
                continue;
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                slot.dirtyPages[w] |= delta.overflowPages[w];

            for (const auto &rec : delta.frames)
            {
                if (!rec.valid)
                    continue;
                if (slot.key.fbp == rec.fbpBlocks && slot.key.fbw == rec.fbwUnits && slot.key.psm == rec.psm)
                {
                    // 同目标布局：扣减 slot.key.dby 转成显示局部坐标精确标脏
                    slot.dirtyRows.UnionShiftedFrom(rec.vramRows, slot.key.dby, slot.key.height);
                }
                else
                {
                    // 异目标/异 PSM 别名写入：合入页级脏掩码，等待读侧保守投影
                    for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                        slot.dirtyPages[w] |= rec.touchedPages[w];
                }
            }
        }
    }

    // 兼容单线程直接记脏入口（单元测试/回退用）
    void MarkFrameRowsDirty(uint32_t fbpBlocks,
                            uint32_t fbwUnits,
                            uint8_t psm,
                            uint32_t y0,
                            uint32_t y1) noexcept
    {
        if (!enabled_)
            return;
        GSDirtyDelta d;
        d.RecordFrameRows(fbpBlocks, fbwUnits, psm, y0, y1);
        ApplyDirtyDelta(d);
    }

    void MarkSinglePixelDirty(uint32_t psm, uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
    {
        (void)x;
        MarkFrameRowsDirty(baseBlocks, bwUnits, static_cast<uint8_t>(psm), y, y);
    }

    // 获取持久槽并计算本帧需解码的显示局部行掩码；不安全模式返回 nullptr 回退全帧。
    // 不在此处清位：调用方解码成功后调 CommitPresentSlot，失败调 AbortPresentSlot。
    Slot *BeginPresentSlot(const GSCpuPresentCacheKey &key, GSDirtyScanlineMask &outRowsToDecode) noexcept
    {
        if (!enabled_)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        // 隔行场模式（INT=1, FFMD=0）与双 CRT 合成保守回退全帧解码。
        const bool isInterlacedFieldMode = (key.interlaceMode == 1u);
        if (isInterlacedFieldMode || key.dualCrt != 0u)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        const size_t requiredBytes =
            static_cast<size_t>(key.hostWidth) * static_cast<size_t>(key.hostHeight) * 4u;
        if (requiredBytes == 0u)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        Slot *chosen = nullptr;
        for (auto &slot : slots_)
        {
            if (slot.valid && slot.key == key && slot.rgba.size() == requiredBytes)
            {
                chosen = &slot;
                break;
            }
        }

        if (!chosen)
        {
            // 未命中：驱逐 LRU 槽并强制首帧全量解码，防止旧缓冲像素残留。
            chosen = &slots_[0];
            for (uint32_t i = 1u; i < kCpuCacheSlotCount; ++i)
            {
                if (!slots_[i].valid || slots_[i].lastUseSeq < chosen->lastUseSeq)
                    chosen = &slots_[i];
            }
            chosen->valid = true;
            chosen->key = key;
            chosen->rgba.assign(requiredBytes, 0u);
            chosen->dirtyRows.SetFullFrame();
            chosen->dirtyPages.fill(0ull);
        }

        chosen->lastUseSeq = ++useSeq_;

        outRowsToDecode = chosen->dirtyRows;
        if (!outRowsToDecode.fullFrame)
        {
            ProjectDirtyPagesToRows(*chosen, outRowsToDecode);
        }

        lastWasFullFrame_ = outRowsToDecode.fullFrame;
        if (!outRowsToDecode.ComputeDirtyBand(key.height, lastDirtyY0_, lastDirtyY1_))
        {
            lastDirtyY0_ = 0u;
            lastDirtyY1_ = 0u;
        }
        return chosen;
    }

    // 解码成功写回 slot->rgba 后调用：原子清零该槽脏位。
    void CommitPresentSlot(Slot *slot) noexcept
    {
        if (!slot)
            return;
        slot->dirtyRows.Clear();
        slot->dirtyPages.fill(0ull);
    }

    // 解码失败时调用：作废该槽，确保下一帧走全量重绘。
    void AbortPresentSlot(Slot *slot) noexcept
    {
        if (!slot)
            return;
        slot->valid = false;
        slot->dirtyRows.SetFullFrame();
        slot->dirtyPages.fill(~0ull);
        lastWasFullFrame_ = true;
    }

    void GetLastPresentDirtyRowBand(uint32_t &outY0, uint32_t &outY1, bool &outFullFrame) const noexcept
    {
        outY0 = lastDirtyY0_;
        outY1 = lastDirtyY1_;
        outFullFrame = lastWasFullFrame_;
    }

private:
    static void ProjectDirtyPagesToRows(const Slot &slot, GSDirtyScanlineMask &outRows) noexcept
    {
        bool anyDirtyPage = false;
        for (uint64_t w : slot.dirtyPages)
        {
            if (w != 0ull)
            {
                anyDirtyPage = true;
                break;
            }
        }
        if (!anyDirtyPage || slot.key.height == 0u)
            return;

        const uint32_t pageW = DirtyPresentPageWidth(slot.key.psm);
        const uint32_t pageH = DirtyPresentPageHeight(slot.key.psm);
        const uint32_t stridePixels = std::max<uint32_t>(1u, slot.key.fbw) * 64u;
        const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
        const uint32_t basePage = (slot.key.fbp >> 5u) & (kCpuVramPages - 1u);
        const bool unalignedBase = (slot.key.fbp & 31u) != 0u;

        const uint32_t pyStart = slot.key.dby / pageH;
        const uint32_t pyEnd = (slot.key.dby + slot.key.height - 1u) / pageH;

        for (uint32_t py = pyStart; py <= pyEnd; ++py)
        {
            const uint32_t rowBase = basePage + py * stridePages;
            bool pageRowDirty = false;
            for (uint32_t px = 0u; px < stridePages; ++px)
            {
                const uint32_t p = (rowBase + px) & (kCpuVramPages - 1u);
                if ((slot.dirtyPages[p >> 6u] & (1ull << (p & 63u))) != 0ull)
                {
                    pageRowDirty = true;
                    break;
                }
                if (unalignedBase)
                {
                    const uint32_t pNext = (p + 1u) & (kCpuVramPages - 1u);
                    if ((slot.dirtyPages[pNext >> 6u] & (1ull << (pNext & 63u))) != 0ull)
                    {
                        pageRowDirty = true;
                        break;
                    }
                }
            }
            if (pageRowDirty)
            {
                const uint32_t vramY0 = py * pageH;
                const uint32_t vramY1 = (py + 1u) * pageH - 1u;
                if (vramY1 < slot.key.dby)
                    continue;
                const uint32_t localY0 = (vramY0 > slot.key.dby) ? (vramY0 - slot.key.dby) : 0u;
                const uint32_t localY1 = std::min<uint32_t>(slot.key.height - 1u, vramY1 - slot.key.dby);
                if (localY0 <= localY1)
                    outRows.SetRowRange(localY0, localY1);
            }
        }
    }

    bool enabled_ = false;
    std::array<Slot, kCpuCacheSlotCount> slots_{};
    uint64_t useSeq_ = 0ull;
    uint32_t lastDirtyY0_ = 0u;
    uint32_t lastDirtyY1_ = 0u;
    bool lastWasFullFrame_ = true;
};

} // namespace ps2x::gs::cpu
```
=== END FILE ===

### 补丁：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（读侧主函数、行级解码 helper 与统计采样）
- **落点 1**：在匿名命名空间 `countNonBlackPixels` 之后插入采样统计辅助。

```cpp
    struct DirtyPresentStats
    {
        std::atomic<uint64_t> frames{0u};
        std::atomic<uint64_t> fullFrames{0u};
        std::atomic<uint64_t> totalRows{0u};
        std::atomic<uint64_t> decodedRows{0u};
        std::atomic<uint64_t> decodeNs{0u};
        std::chrono::steady_clock::time_point lastPrint = std::chrono::steady_clock::now();
    };

    void recordDirtyPresentStats(bool fullFrame, uint32_t totalRows, uint32_t decodedRows, uint64_t decodeNs)
    {
        static const bool enabled = ps2x::gs::cpu::LoadCpuDirtyPresentStatsEnabledFromEnv() || gsStatsEnabled();
        if (!enabled)
            return;
        static DirtyPresentStats s;
        s.frames.fetch_add(1u, std::memory_order_relaxed);
        if (fullFrame)
            s.fullFrames.fetch_add(1u, std::memory_order_relaxed);
        s.totalRows.fetch_add(totalRows, std::memory_order_relaxed);
        s.decodedRows.fetch_add(decodedRows, std::memory_order_relaxed);
        s.decodeNs.fetch_add(decodeNs, std::memory_order_relaxed);

        const auto now = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(now - s.lastPrint).count();
        if (sec < 5.0)
            return;
        s.lastPrint = now;
        const uint64_t frames = s.frames.exchange(0u, std::memory_order_relaxed);
        if (frames == 0u)
            return;
        const uint64_t full = s.fullFrames.exchange(0u, std::memory_order_relaxed);
        const uint64_t totR = s.totalRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t decR = s.decodedRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t ns = s.decodeNs.exchange(0u, std::memory_order_relaxed);
        std::fprintf(stderr,
                     "[gsdirty] frames=%llu full=%llu avg_decoded_rows=%.1f/%.1f (%.1f%%) avg_present_decode_ms=%.3f\n",
                     static_cast<unsigned long long>(frames),
                     static_cast<unsigned long long>(full),
                     static_cast<double>(decR) / static_cast<double>(frames),
                     static_cast<double>(totR) / static_cast<double>(frames),
                     totR ? (100.0 * static_cast<double>(decR) / static_cast<double>(totR)) : 0.0,
                     (static_cast<double>(ns) * 1e-6) / static_cast<double>(frames));
    }
```

- **落点 2**：完整替换 `CopyFrameToHostRgba`、`Present`、`PresentFromLocalMemory`（分派点在 `PresentFromLocalMemory` 的 `tryCopyWithOptionalDirty` 内；默认关时走原全帧解码路径零改动）。

```cpp
bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode,
                                       uint32_t *outDecodedRows) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    const bool partialDecode = (rowsToDecode != nullptr && !rowsToDecode->fullFrame);
    const size_t expectedBytes = static_cast<size_t>(kHostFrameWidth) * kHostFrameHeight * 4u;
    if (!partialDecode || outPixels.size() != expectedBytes)
    {
        // 全帧解码或首帧槽未就绪：清零宿主缓冲，避免残留。
        outPixels.assign(expectedBytes, 0u);
    }

    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;
    uint32_t decodedRows = 0u;

    for (uint32_t y = 0; y < height; ++y)
    {
        // 行级跳过：未脏行直接保留持久槽中的上一帧 RGBA 内容。
        if (partialDecode && !rowsToDecode->TestRow(y))
            continue;
        ++decodedRows;

        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    if (outDecodedRows)
        *outDecodedRows = decodedRows;
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    ps2x::gs::cpu::GSDirtyDelta frameDirtyDelta;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        if (!m_capturedVram.empty() && (captureIsCurrent || behind))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
            if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
            {
                frameDirtyDelta = *m_capturedDirtyDelta;
                m_capturedDirtyDelta->Clear();
            }
        }
        else if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
        {
            // 非捕获路径：把之前未消费的捕获增量并入，防止同步/异步切换时漏脏行。
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    // snapshotBackend 仅作无状态 swizzle 解码器，权威簿记留在活后端 m_dirtyPresent 中。
    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));

    std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
    return snapshotBackend.PresentFromLocalMemory(
        shown,
        m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
        m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr,
        m_dirtyPresentReadEnabled);
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request,
                                                       ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache,
                                                       const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta,
                                                       bool enableDirtyRead)
{
    const auto t0 = std::chrono::steady_clock::now();
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
    (void)smode2;

    // 写侧簿记开启时，即便本帧回退全帧也先合入 delta，保证其余槽的脏状态持续累积不丢失。
    if (dirtyCache && dirtyDelta)
        dirtyCache->ApplyDirtyDelta(*dirtyDelta);

    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    uint32_t decodedRowsTotal = 0u;
    bool decodedFullFrame = true;

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          bool allowDirtySlot,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;

        auto tryCopyWithOptionalDirty = [&](const GSFrameReg &srcFrame,
                                            bool baseIsPages,
                                            uint32_t srcOx,
                                            uint32_t srcOy,
                                            std::vector<uint8_t> &dstPixels) -> bool
        {
            // 分派点：仅当 PS2X_CPU_DIRTY_PRESENT=1 且 PS2X_CPU_DIRTY_PRESENT_READ=1 时启用行级解码。
            if (enableDirtyRead && allowDirtySlot && dirtyCache && dirtyCache->IsEnabled())
            {
                ps2x::gs::cpu::GSCpuPresentCacheKey key{};
                key.fbp = baseIsPages ? GSInternal::framePageBaseToBlock(srcFrame.fbp) : srcFrame.fbp;
                key.fbw = srcFrame.fbw ? srcFrame.fbw : (kHostFrameWidth / 64u);
                key.psm = srcFrame.psm;
                key.alphaNormalize = preserveAlpha ? 0u : 1u;
                key.dualCrt = 0u;
                key.interlaceMode = interlaceMode;
                key.dbx = srcOx;
                key.dby = srcOy;
                key.width = width;
                key.height = height;
                key.hostWidth = kHostFrameWidth;
                key.hostHeight = kHostFrameHeight;
                key.bgcolor = request.bgcolor;
                key.pmode = request.pmode;

                ps2x::gs::cpu::GSDirtyScanlineMask rowsMask{};
                if (auto *slot = dirtyCache->BeginPresentSlot(key, rowsMask))
                {
                    uint32_t decRows = 0u;
                    if (!CopyFrameToHostRgba(srcFrame, width, height, slot->rgba, preserveAlpha, true,
                                             baseIsPages, srcOx, srcOy, &rowsMask, &decRows))
                    {
                        dirtyCache->AbortPresentSlot(slot);
                        return false;
                    }
                    // 解码写回 slot->rgba 成功后原子清位。
                    dirtyCache->CommitPresentSlot(slot);
                    decodedRowsTotal += decRows;
                    decodedFullFrame = rowsMask.fullFrame;
                    dstPixels = slot->rgba;
                    return true;
                }
            }
            // 旧全帧解码路径（默认分支，行为零改动）。
            uint32_t decRows = 0u;
            if (!CopyFrameToHostRgba(srcFrame, width, height, dstPixels, preserveAlpha, true,
                                     baseIsPages, srcOx, srcOy, nullptr, &decRows))
                return false;
            decodedRowsTotal += decRows;
            decodedFullFrame = true;
            return true;
        };

        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            tryCopyWithOptionalDirty(request.preferredSource, false, 0u, 0u, pixels))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !tryCopyWithOptionalDirty(displayFrame, true, origin.x, origin.y, pixels))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, height) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, height, candidatePixels, preserveAlpha, true, true, 0u, 0u))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, height) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                decodedFullFrame = true;
                break;
            }
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        // 双 CRT 合成保守走全帧解码（allowDirtySlot=false）。
        if (copySource(displayFrame1, origin1, width1, height1, false, true, false, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, false, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint8_t bgR = static_cast<uint8_t>(request.bgcolor);
            const uint8_t bgG = static_cast<uint8_t>(request.bgcolor >> 8u);
            const uint8_t bgB = static_cast<uint8_t>(request.bgcolor >> 16u);
            for (uint32_t y = 0; y < result.height; ++y)
                for (uint32_t x = 0; x < result.width; ++x)
                {
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    dst[0] = bgR;
                    dst[1] = bgG;
                    dst[2] = bgB;
                    dst[3] = pmode.alp;
                }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            const uint64_t elapsedNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            recordDirtyPresentStats(true, result.height, decodedRowsTotal, elapsedNs);
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, true, selected, result.pixels, result.usedPreferred))
        return {};
    // 单 CRT 路径 preserveAlpha=false 已在 CopyFrameToHostRgba 中把解码行 alpha 置 255，干净行沿用上帧 255。
    if (decodedFullFrame)
        normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    recordDirtyPresentStats(decodedFullFrame, result.height, decodedRowsTotal, elapsedNs);
    return result;
}
```

## ③ 写侧漏标闭环（R6-6）

### 结论与根因
- **`UploadImageNow` 单位错位与逐像素重复记脏**：`m_transfer.bitbltbuf.dbp` 已是**块单位（256B）**（与同函数 `WriteVramUnlocked(dpsm, dbp, ...)` 一致），HEAD 的 `dbp << 5u` 误按页单位左移 5 位，导致同目标键永不命中且页投影错位；同时内循环每像素 `WriteVramUnlocked` 重复执行整页遍历，在 i3-4170 上对大块上传造成数十万次冗余记账。
- **`PerformLocalToLocalTransfer` 无矩形级记脏与越界兜底**：缺少前置目的矩形脏标与越界 `SetFullInvalidate()` 兜底。
- **闭环补丁**：`WriteVramUnlocked` 新增默认参数 `bool recordDirty = true`；`UploadImageNow` 与 `PerformLocalToLocalTransfer` 在循环前按目的矩形 `[dsay, dsay + rrh - 1]` 一次性调 `RecordFrameRows(dbp, dbw, dpsm, ...)`（越界/溢出/未知 PSM 调 `SetFullInvalidate()`），内循环传 `recordDirty = false`；同时补齐 `SubmitNow` 的顶点 `NaN` 兜底与 `ClearFramebufferNow` 的 `fbw` 归一化。

### 补丁：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（4 处写侧落点）
- **落点 1**：`SubmitNow` 中脏行记账块（替换原 `if (m_dirtyPresent) { ... }`）。

```cpp
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const float ofyPx = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f);
        float rawMin = std::numeric_limits<float>::max();
        float rawMax = std::numeric_limits<float>::lowest();
        bool hasNan = false;
        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
        {
            if (std::isnan(batch.vertices[vi].y))
            {
                hasNan = true;
                break;
            }
            const float screenY = static_cast<float>(batch.vertices[vi].y) - ofyPx;
            rawMin = std::min(rawMin, screenY);
            rawMax = std::max(rawMax, screenY);
        }
        const int32_t scY0 = static_cast<int32_t>(batch.state.context.scissor.y0);
        const int32_t scY1 = static_cast<int32_t>(batch.state.context.scissor.y1);
        int32_t yMin = hasNan ? scY0 : static_cast<int32_t>(std::floor(rawMin));
        int32_t yMax = hasNan ? scY1 : static_cast<int32_t>(std::ceil(rawMax));
        if (yMax >= scY0 && yMin <= scY1)
        {
            yMin = std::max(yMin, scY0);
            yMax = std::min(yMax, scY1);
            if (yMin >= 0 && yMin <= yMax)
            {
                const uint32_t fbpBlocks = GSInternal::framePageBaseToBlock(batch.state.context.frame.fbp);
                const uint32_t fbwNorm = std::max<uint32_t>(batch.state.context.frame.fbw, 1u);
                m_liveDirtyDelta->RecordFrameRows(fbpBlocks,
                                                  fbwNorm,
                                                  batch.state.context.frame.psm,
                                                  static_cast<uint32_t>(yMin),
                                                  static_cast<uint32_t>(yMax));
            }
        }
    }
```

- **落点 2**：`WriteVramUnlocked`（完整替换）。

```cpp
void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value, bool recordDirty)
{
    if (!m_vram)
        return;
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
        m_texturePageCache.Snapshot(m_vram);
    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
    // 批量传输已按目的矩形一次性记脏，内循环传 recordDirty=false 避免逐像素重复记账。
    if (recordDirty && m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(base, std::max<uint32_t>(bw, 1u), static_cast<uint8_t>(psm), y, y);
}
```

- **落点 3**：`UploadImageNow` 脏标记与像素写入段（替换原 `if (m_dirtyPresent) { ... }` 至函数结尾）。

```cpp
    // R6-6 闭环：BITBLTBUF.DBP 已是块单位（256B），不可再 <<5；无法界定有效矩形时全量失效兜底。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const uint32_t dsay = m_transfer.trxpos.dsay;
        const uint32_t rrh = m_transfer.trxreg.rrh;
        const bool validRect = (rrh > 0u) && (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    if (bytesPerPixel != 0u)
    {
        auto writeDirectPixel = [&](const uint8_t *bytes)
        {
            uint32_t value = 0u;
            std::memcpy(&value, bytes, bytesPerPixel);
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, value, /*recordDirty=*/false);
            advancePixel(1u);
        };

        if (m_uploadCarryBytes != 0u)
        {
            const uint32_t take = std::min<uint32_t>(bytesPerPixel - m_uploadCarryBytes, sizeBytes);
            std::memcpy(m_uploadCarry.data() + m_uploadCarryBytes, data, take);
            m_uploadCarryBytes += take;
            offset = take;
            if (m_uploadCarryBytes < bytesPerPixel)
                return;
            m_uploadCarryBytes = 0u;
            writeDirectPixel(m_uploadCarry.data());
        }

        while (m_transferState.direction == 0u && sizeBytes - offset >= bytesPerPixel)
        {
            writeDirectPixel(data + offset);
            offset += bytesPerPixel;
        }

        if (m_transferState.direction == 0u && offset < sizeBytes)
        {
            m_uploadCarryBytes = sizeBytes - offset;
            std::memcpy(m_uploadCarry.data(), data + offset, m_uploadCarryBytes);
        }
        return;
    }

    while (offset < sizeBytes && m_transferState.direction == 0u)
    {
        switch (dpsm)
        {
        case GS_PSM_T8:
        case GS_PSM_T8H:
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, data[offset++], /*recordDirty=*/false);
            advancePixel(1u);
            break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH:
        {
            const uint8_t packed = data[offset++];
            const uint32_t firstPixel = m_transferState.copiedPixels;
            WriteVramUnlocked(dpsm, dbp, dbw,
                              dsax + column,
                              m_transfer.trxpos.dsay + row,
                              packed & 0x0Fu,
                              /*recordDirty=*/false);
            if (firstPixel + 1u < m_transferState.totalPixels)
            {
                const bool wraps = column + 1u >= rrw;
                WriteVramUnlocked(dpsm, dbp, dbw,
                                  dsax + (wraps ? column + 1u - rrw : column + 1u),
                                  m_transfer.trxpos.dsay + (wraps ? row + 1u : row),
                                  (packed >> 4u) & 0x0Fu,
                                  /*recordDirty=*/false);
            }
            advancePixel(std::min<uint32_t>(2u, m_transferState.totalPixels - firstPixel));
            break;
        }
        default:
            // 未知目标像素格式：保守全量失效，防止后续行级解码漏刷。
            if (m_dirtyPresentEnabled && m_liveDirtyDelta)
                m_liveDirtyDelta->SetFullInvalidate();
            return;
        }
    }
}
```

- **落点 4**：完整替换 `PerformLocalToLocalTransfer`，并替换 `ClearFramebufferNow` 中原 `if (m_dirtyPresent)` 行。

```cpp
void GSCpuBackend::PerformLocalToLocalTransfer()
{
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t total = rrw * rrh;
    if (total == 0u)
    {
        m_transferState.direction = 3u;
        return;
    }

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t dsay = m_transfer.trxpos.dsay;

    // R6-6 闭环：Local→Local 拷贝无论 dir 翻转与否，写入行集均为 [dsay, dsay + rrh - 1]；
    // dbp 已为块单位，越界时全量失效兜底。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const bool validRect = (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    for (uint32_t pixel = 0; pixel < total; ++pixel)
    {
        uint32_t x = pixel % rrw;
        uint32_t y = pixel / rrw;
        if ((m_transfer.trxpos.dir & 0x2u) != 0u)
            x = rrw - x - 1u;
        if ((m_transfer.trxpos.dir & 0x1u) != 0u)
            y = rrh - y - 1u;

        const uint32_t value = ReadVramUnlocked(m_transfer.bitbltbuf.spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u),
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        WriteVramUnlocked(dpsm,
                          dbp,
                          dbw,
                          x + m_transfer.trxpos.dsax,
                          y + dsay,
                          value,
                          /*recordDirty=*/false);
    }

    m_transferState.copiedPixels = total;
    m_transferState.direction = 3u;
}
```

`ClearFramebufferNow` 中替换原 `if (m_dirtyPresent)` 行：
```cpp
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(fbp, fbw, context.frame.psm, y0, y1);
```

## ④ 隔行场与一致性边界

### 隔行场（SMODE2）对齐与残余风险
- **交替场读行口径**：在 `SMODE2` 隔行场模式（`INT=1, FFMD=0`，`interlaceMode == 1u`）下，硬件偶数场读偶数行、奇数场读奇数行；仓库 `PresentFromLocalMemory` 为避免单场倍行导致垂直分辨率减半，直接按整高 `0..height-1` 呈现全帧缓冲。
- **`interlaceMode == 1u` 回退全帧是否足够？**
  - 对 `INT=1, FFMD=0` 本身充分安全（`BeginPresentSlot` 返回 `nullptr` 回退全帧，无半高或梳状错位）。
  - **两处残余风险**：
    1. **`INT=1, FFMD=1`（`interlaceMode == 3u`）交替 `dby` 抖动**：若游戏在 `FFMD=1` 下每场翻转 `DISPFB.DBY`（`0 <-> 1`）并叠加双缓冲 `FBP A/B`，组合键达 4 种超过 `kCpuCacheSlotCount = 2`，虽不会出残影（换槽会强制全量），但会引发高频槽驱逐退化为每帧全解。
    2. **`DISPLAY.MAGV` 垂直放大**：当前 `decodeDisplaySize` 未除以 `(magv + 1)`，与 `CopyFrameToHostRgba` 的 1:1 `sy = sourceOriginY + y` 对齐；若后续引入 `MAGV` 缩放，必须在 `UnionShiftedFrom` 与 `ProjectDirtyPagesToRows` 同步换算源行与显示行比例，否则会出现脏行错位或半高截断。

### 未脏区域一致性与双缓冲 / 换槽兜底
- **未脏区域旧内容保证**：2 个持久槽各自持有独立 `rgba` 缓冲（`640×512×4` 字节）。每次 `Present` 均先把 `frameDirtyDelta` 合入**所有有效槽**（同布局按 `-dby` 精确标脏，异布局页级标脏），后台缓冲 B 的写入持续累加在 `slots_[B]` 中；翻转显示 B 时，仅重绘自上次呈现 B 以来变脏的行，未脏行保持上次呈现 B 时的完整一致像素。
- **双缓冲 FBP A/B 与 key 失配兜底**：A/B 交替分别常驻两槽零驱逐；一旦 `key` 任一字段变化导致未命中，LRU 驱逐旧槽后立刻 `rgba.assign(requiredBytes, 0u)` + `dirtyRows.SetFullFrame()`，强制首帧全量解码兜底，杜绝旧缓冲残留。

### 与 R6-D5 DX11 镜像增量的边界口径
- **共享语义契约**：共用同一套 4 MiB VRAM 页空间口径——**512 页 × 8 KB（`uint64_t[8]`）**、统一**块单位基址**（`FRAME/DISPFB` 左移 5 位，`BITBLTBUF` 直接取块值）、一致的 PSM 页尺寸表（CT32/24: 64×32、CT16/T8: 64×64、T4: 128×128）以及非页对齐 `(baseBlock & 31) != 0` 的 `+1` 页溢出规则。
- **解耦边界**：CPU 读侧维护**行级（2048-bit）+ 页级（512-bit）双层掩码**服务逐行 swizzle 解码；DX11 镜像仅按**页级（512-bit）或 2D 子矩形**同步 GPU 纹理并需覆盖 GPU 侧 RT 写入。两边保持独立运行期实例，不跨后端共享全局单态。

## ⑤ 开关、验收与风险

### 开关与配置定义
- **新读侧开关**：env `PS2X_CPU_DIRTY_PRESENT_READ`，默认 `0`（`false`）；后端字段 `bool m_dirtyPresentReadEnabled = false`（`gs_cpu_backend.h`），解析函数 `LoadCpuDirtyPresentReadEnabledFromEnv()`（`gs_cpu_dirty_present.h`），读取落点 `GSCpuBackend::ResetUnlocked()`。
- **与写侧簿记开关的关系**：既有 `PS2X_CPU_DIRTY_PRESENT`（默认 `0`，字段 `bool m_dirtyPresentEnabled = false`）为前置依赖——`m_dirtyPresentReadEnabled = reqBookkeeping && reqRead`。仅开 `READ=1` 而 `PRESENT=0` 时强制保持读侧关闭，防止空簿记导致画面冻结。
- **采样开关**：`PS2X_CPU_DIRTY_STATS`（默认 `0`），设为 `1` 每 5 秒打印 `[gsdirty]` 解码行数与毫秒耗时。

### 验收标准与 i3-4170 采样对照口径
- **故障判据**：
  - **脏行漏标 → 残影**：同一确定性命令流下对比 `READ=0` 与 `READ=1` 的每帧 `PresentationFrame::pixels`（`memcmp`），任意非 0 差异即判漏标或坐标错位。
  - **口径/隔行不一致 → 半高分辨率或错位**：检验 `dby != 0` 滚动场景与 `SMODE2` `INT=1/FFMD=0` 场景的 `result.height` 及底半屏像素，出现半高截断、梳状交错或纵向偏移即判失败。
- **i3-4170（2C4T，DDR3-1333）先存档基线再 A/B 采样口径**（覆盖静态菜单 / 局部 HUD / 全屏 3D）：
  1. **基线存档**：`PS2X_CPU_DIRTY_PRESENT=0 PS2X_CPU_DIRTY_PRESENT_READ=0 PS2X_CPU_DIRTY_STATS=1`，记录 5 秒稳态 `avg_decoded_rows`（应为 `100%`）与 `avg_present_decode_ms`。
  2. **纯簿记开销校验**：`PS2X_CPU_DIRTY_PRESENT=1 PS2X_CPU_DIRTY_PRESENT_READ=0 PS2X_CPU_DIRTY_STATS=1`，确认写侧簿记不引入明显帧时退化。
  3. **行级解码对照**：`PS2X_CPU_DIRTY_PRESENT=1 PS2X_CPU_DIRTY_PRESENT_READ=1 PS2X_CPU_DIRTY_STATS=1`，对比 `avg_decoded_rows` 降幅与 `avg_present_decode_ms` 净收益。
  4. **翻默认门禁**：同步与异步模式全场景 `pixel_match`（`memcmp == 0`）通过前，**不将** `PS2X_CPU_DIRTY_PRESENT` 或 `PS2X_CPU_DIRTY_PRESENT_READ` 默认值改为 `1`。

### 风险与回退到全帧解码的条件
- **主要风险**：跨帧脏行叠加漏清（已由 `CommitPresentSlot`/`AbortPresentSlot` 与双 delta 交接闭环）；三缓冲或 `FFMD=1` 交替 `dby` 引发槽驱逐（安全但退化为全帧，若 `[gsdirty]` 显示 `full/frames` 过高可将 `kCpuCacheSlotCount` 扩至 4）；外部绕过 `GSCpuBackend` 直接写 `m_vram` 裸指针无法被记脏（需调 `Reset()` 或关 `READ=0`）。
- **强制回退旧全帧解码路径的条件**：
  1. `PS2X_CPU_DIRTY_PRESENT=0` 或 `PS2X_CPU_DIRTY_PRESENT_READ=0`（默认态）。
  2. `SMODE2` 隔行场模式（`interlaceMode == 1u`）。
  3. 双 CRT 合成（`valid1 && valid2`）。
  4. 触发 `contextFrames` 黑屏候选缓冲兜底。
  5. 缓存未命中 / key 变更 / LRU 槽驱逐的首帧。
  6. `Reset` / `Initialize` 或传输矩形越界/未知 PSM 触发 `SetFullInvalidate()`。
  7. `CopyFrameToHostRgba` 返回 `false`（触发 `AbortPresentSlot`）。
WebChannel 会话已建立并关闭 (SID=TfnkAg...ST7A)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_106226de97045fc4 requestId=r_e76236447ac9f055 responseId=rc_29756ce9a34329f2
生成遥测: 出 15.6K tok · 解码 158.8 t/s (峰值 1030) · 端到端 125.8 t/s · 首字 19.4s · 总 124.1s
