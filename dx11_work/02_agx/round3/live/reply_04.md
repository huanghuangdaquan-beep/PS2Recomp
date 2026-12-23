生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写内存显存源码以实现底层渲染功能
模型输出:
=== FILE: src/lib/gs/gl/gs_gl_pages.h ===
```cpp
#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>

inline constexpr uint32_t kGsVramSizeBytes = 4u * 1024u * 1024u;
inline constexpr uint32_t kGsPageSizeBytes = 8192u;
inline constexpr uint32_t kGsTotalPages = kGsVramSizeBytes / kGsPageSizeBytes; // 512 页

// 8KB 页位集（512 bit = 8 x uint64_t），用于精确 bbox/页交集追踪（禁止整行/整帧宽标脏）
struct GSGlPageSet
{
    std::array<uint64_t, kGsTotalPages / 64u> words{};

    void Clear() noexcept
    {
        words.fill(0ull);
    }

    void SetAll() noexcept
    {
        words.fill(~0ull);
    }

    void Set(uint32_t pageIndex) noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        words[idx >> 6u] |= (1ull << (idx & 63u));
    }

    void Reset(uint32_t pageIndex) noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        words[idx >> 6u] &= ~(1ull << (idx & 63u));
    }

    bool Test(uint32_t pageIndex) const noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        return (words[idx >> 6u] & (1ull << (idx & 63u))) != 0ull;
    }

    bool Any() const noexcept
    {
        for (uint64_t w : words)
        {
            if (w != 0ull)
            {
                return true;
            }
        }
        return false;
    }

    bool Intersects(const GSGlPageSet &other) const noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            if ((words[i] & other.words[i]) != 0ull)
            {
                return true;
            }
        }
        return false;
    }

    GSGlPageSet Intersection(const GSGlPageSet &other) const noexcept
    {
        GSGlPageSet out;
        for (size_t i = 0; i < words.size(); ++i)
        {
            out.words[i] = words[i] & other.words[i];
        }
        return out;
    }

    void UnionWith(const GSGlPageSet &other) noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            words[i] |= other.words[i];
        }
    }

    void Subtract(const GSGlPageSet &other) noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            words[i] &= ~other.words[i];
        }
    }

    uint32_t Count() const noexcept
    {
        uint32_t total = 0u;
        for (uint64_t w : words)
        {
            while (w != 0ull)
            {
                w &= (w - 1ull);
                ++total;
            }
        }
        return total;
    }
};

struct GSGlPageGeom
{
    uint32_t pageWidthPx = 64u;
    uint32_t pageHeightPx = 32u;
};

inline GSGlPageGeom GetGsPageGeom(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return {64u, 64u};
    case GS_PSM_T8:
        return {128u, 64u};
    case GS_PSM_T4:
        return {128u, 128u};
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    default:
        return {64u, 32u};
    }
}

// 按真实屏幕/纹理矩形 [x0, x1) x [y0, y1) 计算与 8KB 页的精确交集
// baseBlocks 为 GS 块基址（fbp*32 / zbp*32 / tbp0），bwUnits 为 64 像素宽单位（fbw / tbw）
inline GSGlPageSet ComputeGsPagesForRect(uint32_t baseBlocks,
                                         uint32_t bwUnits,
                                         uint8_t psm,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t x1,
                                         uint32_t y1) noexcept
{
    GSGlPageSet set;
    if (x1 <= x0 || y1 <= y0)
    {
        return set;
    }

    const GSGlPageGeom geom = GetGsPageGeom(psm);
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);

    // 1 页 = 32 块（8192B / 256B）
    const uint32_t basePage = (baseBlocks >> 5u) & (kGsTotalPages - 1u);

    const uint32_t px0 = x0 / geom.pageWidthPx;
    const uint32_t px1 = (x1 - 1u) / geom.pageWidthPx;
    const uint32_t py0 = y0 / geom.pageHeightPx;
    const uint32_t py1 = (y1 - 1u) / geom.pageHeightPx;

    for (uint32_t py = py0; py <= py1; ++py)
    {
        const uint32_t rowBase = basePage + py * pagesPerRow;
        for (uint32_t px = px0; px <= px1; ++px)
        {
            set.Set(rowBase + px);
        }
    }
    return set;
}
```

=== FILE: src/lib/gs/gl/gs_gl_vram.h ===
```cpp
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels);

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
```

=== FILE: src/lib/gs/gl/gs_gl_vram.cpp ===
```cpp
#include "gs_gl_vram.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlRed = 0x1903u;
constexpr GSGlEnum kGlR8 = 0x8229u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
constexpr GSGlEnum kGlTextureWrapS = 0x2802u;
constexpr GSGlEnum kGlTextureWrapT = 0x2803u;
constexpr GSGlInt kGlNearest = 0x2600;
constexpr GSGlInt kGlLinear = 0x2601;
constexpr GSGlInt kGlClampToEdge = 0x812F;
constexpr GSGlEnum kGlUnpackAlignment = 0x0CF5u;
constexpr GSGlEnum kGlPackAlignment = 0x0D05u;
constexpr GSGlEnum kGlWriteOnly = 0x88B9u;
constexpr GSGlEnum kGlTexture1 = 0x84C1u;
constexpr GSGlEnum kGlTexture2 = 0x84C2u;
constexpr GSGlUint64 kSyncWaitTimeoutNs = 500000000ull; // 500ms 防永久挂死上限

bool IsPalettedPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

uint32_t ClampedTexDim(uint8_t shift) noexcept
{
    const uint32_t s = std::min<uint32_t>(shift, 10u);
    return 1u << s;
}

uint32_t AlignUp(uint32_t v, uint32_t align) noexcept
{
    return (v + align - 1u) & ~(align - 1u);
}

// 16-bit PS2 RGBA5551 -> RGBA8888（依据 GSTexaReg ta0/ta1/aem 计算 Alpha）
void ExpandCt16ToRgba8(uint16_t raw, const GSTexaReg &texa, uint8_t out[4]) noexcept
{
    const uint8_t r = static_cast<uint8_t>((raw & 0x1Fu) << 3u);
    const uint8_t g = static_cast<uint8_t>(((raw >> 5u) & 0x1Fu) << 3u);
    const uint8_t b = static_cast<uint8_t>(((raw >> 10u) & 0x1Fu) << 3u);
    const bool aBit = ((raw >> 15u) & 0x1u) != 0u;

    uint8_t a = aBit ? texa.ta1 : texa.ta0;
    if (texa.aem && r == 0u && g == 0u && b == 0u)
    {
        a = 0u;
    }

    out[0] = r;
    out[1] = g;
    out[2] = b;
    out[3] = a;
}

uint16_t PackRgba8ToCt16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    const uint16_t r5 = static_cast<uint16_t>((r >> 3u) & 0x1Fu);
    const uint16_t g5 = static_cast<uint16_t>((g >> 3u) & 0x1Fu);
    const uint16_t b5 = static_cast<uint16_t>((b >> 3u) & 0x1Fu);
    const uint16_t a1 = (a >= 0x80u) ? 1u : 0u;
    return static_cast<uint16_t>(r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u));
}

// 基础块线性字节偏移（注意：完整 PS2 块内列/像素 swizzle LUT 需与仓库 GSCpuBackend 逐位核对，见风险节）
uint32_t LinearWordAddr32(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearWordAddr16(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearByteAddr8(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    return (baseBytes + y * stridePx + x) & (kGsVramSizeBytes - 1u);
}
} // namespace

GSGlVram::~GSGlVram()
{
    Shutdown();
}

bool GSGlVram::Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize)
{
    Shutdown();

    if (!device.IsReady() || hostVram == nullptr || vramSize < kGsVramSizeBytes)
    {
        return false;
    }

    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = kGsVramSizeBytes;
    enablePboReadback_ = config.enablePboReadback;

    // 写回路径分级：ImageStore 仅在显式请求 Image43 且设备支持 GL 4.2+ imageLoadStore 时启用
    if (config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
    {
        writeMode_ = GSGlWriteMode::ImageStore;
    }
    else
    {
        writeMode_ = GSGlWriteMode::FboBlit;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 1) 创建 4 MiB VRAM GL_TEXTURE_BUFFER（GL_R32UI）
    gl.GenBuffers(1, &vramBuf_);
    gl.GenTextures(1, &vramTbo_);
    if (vramBuf_ == 0u || vramTbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);
    gl.BufferData(gs_gl_const::kTextureBuffer, static_cast<GSGlSizeiptr>(vramSize_), hostVram_, gs_gl_const::kDynamicDraw);
    gl.BindTexture(gs_gl_const::kTextureBuffer, vramTbo_);
    gl.TexBuffer(gs_gl_const::kTextureBuffer, gs_gl_const::kR32Ui, vramBuf_);
    gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);

    // 2) 创建 256x1 RGBA8 CLUT 纹理槽
    gl.GenTextures(1, &clutTex_);
    if (clutTex_ == 0u)
    {
        Shutdown();
        return false;
    }
    clutShadow_.fill(0u);
    gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  256, 1, 0, gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    // 3) 创建同步 staging PBO 与双 PBO 异步 Present 槽
    gl.GenBuffers(1, &stagingReadbackPbo_);
    for (PresentPboSlot &slot : presentPbos_)
    {
        gl.GenBuffers(1, &slot.pbo);
        slot.capacityBytes = 0u;
        slot.width = 0u;
        slot.height = 0u;
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    clutDirty_ = true;
    clutEpoch_ = 1u;
    hostWriteEpoch_ = 1u;
    presentWriteSlot_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlVram::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            UnbindTextureAndImageSlots();

            for (auto &kv : rtCache_)
            {
                DestroyRenderTarget(kv.second);
            }
            for (auto &kv : directTexCache_)
            {
                if (kv.second.tex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.tex);
                }
            }
            for (auto &kv : paletteTexCache_)
            {
                if (kv.second.indexTex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.indexTex);
                }
            }
            for (PresentPboSlot &slot : presentPbos_)
            {
                if (slot.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(slot.fence);
                    slot.fence = nullptr;
                }
                if (slot.pbo != 0u)
                {
                    gl.DeleteBuffers(1, &slot.pbo);
                    slot.pbo = 0u;
                }
                slot.inFlight = false;
                slot.capacityBytes = 0u;
            }
            if (stagingReadbackPbo_ != 0u)
            {
                gl.DeleteBuffers(1, &stagingReadbackPbo_);
                stagingReadbackPbo_ = 0u;
            }
            if (clutTex_ != 0u)
            {
                gl.DeleteTextures(1, &clutTex_);
                clutTex_ = 0u;
            }
            if (vramTbo_ != 0u)
            {
                gl.DeleteTextures(1, &vramTbo_);
                vramTbo_ = 0u;
            }
            if (vramBuf_ != 0u)
            {
                gl.DeleteBuffers(1, &vramBuf_);
                vramBuf_ = 0u;
            }
        }
    }

    rtCache_.clear();
    directTexCache_.clear();
    paletteTexCache_.clear();
    hostNewer_.Clear();
    gpuNewer_.Clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    stagingReadbackCapacity_ = 0u;
}

void GSGlVram::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();

    for (auto &kv : rtCache_)
    {
        DestroyRenderTarget(kv.second);
    }
    rtCache_.clear();

    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    ++clutEpoch_;
    clutDirty_ = true;
    presentWriteSlot_ = 0u;
}

void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
}

void GSGlVram::MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (x1 <= x0 || y1 <= y0)
    {
        return;
    }
    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    const GSGlPageSet rectPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm, cx0, cy0, cx1, cy1);
    if (!rt.rtDirtyPages.Any())
    {
        rt.dirtyMinX = cx0;
        rt.dirtyMinY = cy0;
        rt.dirtyMaxX = cx1;
        rt.dirtyMaxY = cy1;
    }
    else
    {
        rt.dirtyMinX = std::min(rt.dirtyMinX, cx0);
        rt.dirtyMinY = std::min(rt.dirtyMinY, cy0);
        rt.dirtyMaxX = std::max(rt.dirtyMaxX, cx1);
        rt.dirtyMaxY = std::max(rt.dirtyMaxY, cy1);
    }

    rt.rtDirtyPages.UnionWith(rectPages);
    gpuNewer_.UnionWith(rectPages);
    hostNewer_.Subtract(rectPages);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 epoch，强迫下次纹理采样重新检查 RT 写后读与直接/调色板缓存有效性
    ++hostWriteEpoch_;
}

void GSGlVram::UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256)
{
    (void)texclut;
    activeClutSlot_ = tex0.csa;
    if (rgba256 != nullptr)
    {
        std::memcpy(clutShadow_.data(), rgba256, clutShadow_.size() * sizeof(uint32_t));
    }
    clutDirty_ = true;
    ++clutEpoch_;
}

GSGlRenderTarget *GSGlVram::AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return nullptr;
    }

    const uint32_t rtWidth = std::max(64u, std::max(1u, frame.fbw) * 64u);
    const uint32_t rtHeight = std::clamp(AlignUp(std::max(256u, minHeight), 32u), 256u, 1024u);
    const GSGlRtKey key{frame.fbp, std::max(1u, frame.fbw), frame.psm};

    auto it = rtCache_.find(key);
    if (it != rtCache_.end())
    {
        GSGlRenderTarget &existing = it->second;
        existing.lastUsedTick = ++useTick_;
        if (existing.height >= rtHeight)
        {
            return &existing;
        }
        // 高度扩容前先将已有脏页同步回 host，避免丢失内容
        ResolveRenderTargetToHost(existing);
        DestroyRenderTarget(existing);
        rtCache_.erase(it);
    }

    EvictOldestRenderTargetIfNeeded();

    const GSGlProcs &gl = device_->Procs();
    GSGlRenderTarget rt{};
    rt.key = key;
    rt.width = rtWidth;
    rt.height = rtHeight;
    rt.lastUsedTick = ++useTick_;

    gl.GenFramebuffers(1, &rt.fbo);
    gl.GenTextures(1, &rt.colorTex);
    if (rt.fbo == 0u || rt.colorTex == 0u)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, gs_gl_const::kColorAttachment0,
                            gs_gl_const::kTexture2D, rt.colorTex, 0);
    const GSGlEnum status = gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);

    if (status != gs_gl_const::kFramebufferComplete)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    auto [insertedIt, ok] = rtCache_.emplace(key, rt);
    return ok ? &insertedIt->second : nullptr;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 ZBP：直接重新 FramebufferTexture2D，零新分配
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 空闲槽分配新深度纹理
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度纹理：复用最久未用槽并累加复用计数（对照 R2-17）
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    // 禁止同一资源同时绑 SRV 与 UAV/RTV：先解绑纹理与 image 槽
    UnbindTextureAndImageSlots();

    SyncHostDirtyToRenderTarget(rt);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    if (optionalZbuf != nullptr)
    {
        if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
        {
            return false;
        }
    }
    else if (rt.activeDepthSlot != 0xFFFFFFFFu)
    {
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
        rt.activeDepthSlot = 0xFFFFFFFFu;
    }

    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::ResolveAndBindTexture(const GSTex0Reg &tex0,
                                     const GSTexaReg &texa,
                                     bool linearFilter,
                                     const GSGlRenderTarget *currentlyBoundDrawRt,
                                     GSGlResolvedTexture &outResolved)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t texW = ClampedTexDim(tex0.tw);
    const uint32_t texH = ClampedTexDim(tex0.th);
    const GSGlPageSet texPages = ComputeGsPagesForRect(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw),
                                                       tex0.psm, 0u, 0u, texW, texH);

    outResolved = GSGlResolvedTexture{};
    outResolved.clutEpoch = clutEpoch_;
    outResolved.clutSlot = activeClutSlot_;
    outResolved.width = texW;
    outResolved.height = texH;

    // 路径 3 & 4：检查是否命中活跃 RT 的脏页（同格式为渲染目标采样，跨格式为重解释）
    GSGlRenderTarget *overlappingRt = nullptr;
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(texPages))
        {
            overlappingRt = &kv.second;
            break;
        }
    }

    if (overlappingRt != nullptr)
    {
        const bool exactRtMatch = (tex0.tbp0 == overlappingRt->key.fbp * 32u) &&
                                  (tex0.psm == overlappingRt->key.psm) &&
                                  (std::max<uint32_t>(1u, tex0.tbw) == overlappingRt->key.fbw);
        if (exactRtMatch)
        {
            // 路径 3：直接采样 RT 纹理；若正在写入同一 RT，有 TextureBarrier 则插屏障，否则 blit 到隔离副本
            GSGlUint sampleTex = overlappingRt->colorTex;
            if (overlappingRt == currentlyBoundDrawRt)
            {
                if (device_->Caps().hasTextureBarrier && gl.TextureBarrier != nullptr)
                {
                    gl.TextureBarrier();
                    outResolved.needsTextureBarrier = true;
                }
                else
                {
                    if (overlappingRt->selfSampleCopyTex == 0u)
                    {
                        gl.GenTextures(1, &overlappingRt->selfSampleCopyTex);
                        gl.BindTexture(gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
                        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                                      static_cast<GSGlSizei>(overlappingRt->width),
                                      static_cast<GSGlSizei>(overlappingRt->height), 0,
                                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
                    }
                    GSGlUint copyFbo = 0u;
                    gl.GenFramebuffers(1, &copyFbo);
                    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, overlappingRt->fbo);
                    gl.BindFramebuffer(gs_gl_const::kDrawFramebuffer, copyFbo);
                    gl.FramebufferTexture2D(gs_gl_const::kDrawFramebuffer, gs_gl_const::kColorAttachment0,
                                            gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex, 0);
                    gl.BlitFramebuffer(0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       gs_gl_const::kColorBufferBit, kGlNearest);
                    gl.BindFramebuffer(gs_gl_const::kFramebuffer, currentlyBoundDrawRt->fbo);
                    gl.DeleteFramebuffers(1, &copyFbo);
                    sampleTex = overlappingRt->selfSampleCopyTex;
                }
            }

            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, sampleTex);
            const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);

            outResolved.pathKind = GSGlTexPathKind::RenderTargetSample;
            outResolved.unit0Tex = sampleTex;
            ++stats_.rtSampleBinds;
            return true;
        }

        // 路径 4：重解释（地址映射 + 位重组）——先经 fence 将重叠 RT 脏页 resolve 回 hostVram_
        ResolveRenderTargetToHost(*overlappingRt);
        ++stats_.reinterpretResolves;
        outResolved.pathKind = GSGlTexPathKind::Reinterpret;
    }

    // 路径 2：调色板纹理（索引存 R8，CLUT 存 256x1 RGBA8 挂 t1；CLUT 变化不重解码 R8）
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const bool needUpload = (entry.indexTex == 0u) ||
                                (entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages));
        if (entry.indexTex == 0u)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
        }

        if (needUpload)
        {
            DecodePalettedRectToR8(tex0, texW, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = hostWriteEpoch_;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else
        {
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
        }

        // 同步 CLUT 纹理槽到 t1
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1：直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const bool needUpload = (entry.tex == 0u) ||
                            (entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages));
    if (entry.tex == 0u)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (needUpload)
    {
        DecodeDirectRectToRgba8(tex0, texa, texW, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlPageSet toUpload = hostNewer_.Intersection(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    // 按连续脏页区间合并上传，避免空转 512 页
    uint32_t page = 0u;
    while (page < kGsTotalPages)
    {
        if (!toUpload.Test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kGsTotalPages && toUpload.Test(page))
        {
            ++page;
        }
        const uint32_t byteOffset = runStart * kGsPageSizeBytes;
        const uint32_t byteCount = (page - runStart) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteCount),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteCount;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
    hostNewer_.Subtract(toUpload);
}

bool GSGlVram::BindVramForImageStore(GSGlUint imageUnit)
{
    if (device_ == nullptr || !device_->IsReady() || writeMode_ != GSGlWriteMode::ImageStore)
    {
        return false;
    }
    const GSGlProcs &gl = device_->Procs();
    if (gl.BindImageTexture == nullptr || gl.MemoryBarrier == nullptr)
    {
        return false;
    }
    // 严禁同时作为只读 TBO 采样器与可写 image 绑定
    UnbindTextureAndImageSlots();
    gl.BindImageTexture(imageUnit, vramTbo_, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
    vramImageBoundWrite_ = true;
    return true;
}

void GSGlVram::UnbindTextureAndImageSlots() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (vramImageBoundWrite_ && gl.BindImageTexture != nullptr)
    {
        gl.BindImageTexture(0u, 0u, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
        if (gl.MemoryBarrier != nullptr)
        {
            gl.MemoryBarrier(gs_gl_const::kShaderImageAccessBarrierBit | gs_gl_const::kTextureFetchBarrierBit);
        }
        vramImageBoundWrite_ = false;
    }
    if (vramTboBoundRead_)
    {
        gl.ActiveTexture(kGlTexture2);
        gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
        vramTboBoundRead_ = false;
    }
    gl.ActiveTexture(kGlTexture1);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
}

void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    if (slot.capacityBytes < neededBytes)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    // 优先尝试收割上一帧槽位；若无则仅在允许阻塞时收割当前槽位
    const uint32_t readSlotIdx = presentWriteSlot_;
    PresentPboSlot &slot = presentPbos_[readSlotIdx];
    if (!slot.inFlight || slot.fence == nullptr)
    {
        return false;
    }

    GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
    if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
    {
        if (!allowBlockingWait)
        {
            return false;
        }
        ++stats_.pboSyncWaits;
        waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            return false;
        }
    }

    const uint32_t byteCount = slot.width * slot.height * 4u;
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    if (mapped == nullptr)
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        device_->CheckAndHandleContextLoss();
        return false;
    }

    outRgbaPixels.resize(byteCount);
    std::memcpy(outRgbaPixels.data(), mapped, byteCount);
    gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

    gl.DeleteSync(slot.fence);
    slot.fence = nullptr;
    slot.inFlight = false;

    outWidth = slot.width;
    outHeight = slot.height;
    stats_.gpuToHostBytes += byteCount;
    return true;
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages);
}

bool GSGlVram::HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return hostNewer_.Intersects(pages);
}

void GSGlVram::SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt)
{
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    const GSGlPageSet dirty = hostNewer_.Intersection(rtPages);
    if (!dirty.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                     static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                     gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
    stats_.hostToGpuBytes += scratchRgba_.size();
}

void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuNewer_.Subtract(rt.rtDirtyPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
}

void GSGlVram::DestroyRenderTarget(GSGlRenderTarget &rt) noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (rt.lastWriteFence != nullptr && gl.DeleteSync != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.depthTex != 0u)
        {
            gl.DeleteTextures(1, &slot.depthTex);
            slot.depthTex = 0u;
        }
        slot.valid = false;
    }
    if (rt.selfSampleCopyTex != 0u)
    {
        gl.DeleteTextures(1, &rt.selfSampleCopyTex);
        rt.selfSampleCopyTex = 0u;
    }
    if (rt.colorTex != 0u)
    {
        gl.DeleteTextures(1, &rt.colorTex);
        rt.colorTex = 0u;
    }
    if (rt.fbo != 0u)
    {
        gl.DeleteFramebuffers(1, &rt.fbo);
        rt.fbo = 0u;
    }
}

void GSGlVram::EvictOldestRenderTargetIfNeeded()
{
    if (rtCache_.size() < kMaxCachedRts)
    {
        return;
    }
    auto oldestIt = rtCache_.begin();
    for (auto it = rtCache_.begin(); it != rtCache_.end(); ++it)
    {
        if (it->second.lastUsedTick < oldestIt->second.lastUsedTick)
        {
            oldestIt = it;
        }
    }
    ResolveRenderTargetToHost(oldestIt->second);
    DestroyRenderTarget(oldestIt->second);
    rtCache_.erase(oldestIt);
}

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            if (tex0.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (tex0.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(tex0.tbp0, bw, x, y);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, texa, dst);
            }
        }
    }
}

void GSGlVram::DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t height,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * height);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            if (tex0.psm == GS_PSM_T8)
            {
                idx = hostVram_[LinearByteAddr8(tex0.tbp0, bw, x, y)];
            }
            else if (tex0.psm == GS_PSM_T4)
            {
                const uint32_t byteOff = LinearByteAddr8(tex0.tbp0, bw, x >> 1u, y);
                const uint8_t b = hostVram_[byteOff];
                idx = (x & 1u) ? static_cast<uint8_t>((b >> 4u) & 0x0Fu) : static_cast<uint8_t>(b & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T8H)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = hostVram_[off + 3u];
            }
            else if (tex0.psm == GS_PSM_T4HL)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>(hostVram_[off + 3u] & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T4HH)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>((hostVram_[off + 3u] >> 4u) & 0x0Fu);
            }
            outIndices[static_cast<size_t>(y) * width + x] = idx;
        }
    }
}

void GSGlVram::EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         const uint8_t *rgbaPixels)
{
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            if (rt.key.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(baseBlocks, rt.key.fbw, gx, gy);
                std::memcpy(hostVram_ + off, src, 4u);
            }
            else if (rt.key.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(baseBlocks, rt.key.fbw, gx, gy);
                hostVram_[off + 0u] = src[0];
                hostVram_[off + 1u] = src[1];
                hostVram_[off + 2u] = src[2];
            }
            else if (rt.key.psm == GS_PSM_CT16 || rt.key.psm == GS_PSM_CT16S)
            {
                const uint32_t off = LinearWordAddr16(baseBlocks, rt.key.fbw, gx, gy);
                const uint16_t packed = PackRgba8ToCt16(src[0], src[1], src[2], src[3]);
                std::memcpy(hostVram_ + off, &packed, 2u);
            }
        }
    }
}

void GSGlVram::DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(w) * h * 4u);
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            if (rt.key.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(baseBlocks, rt.key.fbw, gx, gy);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (rt.key.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = 0x80u;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(baseBlocks, rt.key.fbw, gx, gy);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
            }
        }
    }
}
```

### 未验证 / 风险（待实测）

1. **PS2 VRAM 块/列/像素 Swizzle 寻址口径（资料中未见，需自行验证）**：
   - `gs_gl_vram.cpp` 中的 `LinearWordAddr32` / `LinearWordAddr16` / `LinearByteAddr8` 为基础块线性寻址实现（无外部未验证 LUT 臆造）；在真实游戏接入前，必须对照仓库 `GSCpuBackend` 实际的块/列/像素 swizzle 表逐位对齐（CT32/CT24/CT16/CT16S/T8/T4），否则纹理与回写像素会出现块交错错位。
2. **GL 4.2+ `ImageStore` 路径与 `glTextureBarrier`（默认 OFF，未实测）**：
   - `GSGlWriteMode::ImageStore` 仅在显式设置 `PS2X_GL_PATH=image43` 且驱动支持 `GL_ARB_shader_image_load_store` 时启用；在 HD4400 仅报 GL 3.3 的环境下自动走 `FboBlit` 路径。自采样无 `TextureBarrier` 时的临时 `copyFbo` blit 路径在真机下的延迟开销需实测（二期可将 `copyFbo` 缓存到 `GSGlRenderTarget` 内消除每帧 `GenFramebuffers`）。
3. **Host→RT 局部上传粒度**：
   - `SyncHostDirtyToRenderTarget()` 目前在命中 `hostNewer_` 时整张 RT 更新 `glTexSubImage2D`；若游戏每帧 CPU 回退穿插频繁，需在真机实测并收紧为仅上传脏页对应矩形，以免放大 UMA 带宽占用。
4. **`GL_DEPTH_COMPONENT32F` 在 HD4400 GL 3.3 Core 与 `GSZbufReg::zmask` 极性**：
   - 深度附着按 ZBP 最多缓存 4 份并记录复用计数；在核实仓库内 `GSCpuBackend` 对 `GSZbufReg::zmask` 的确切位极性前，上层 `GSGlConfig::enableDepthTest` 仍默认关闭。
WebChannel 会话已建立并关闭 (SID=9WOQnP...eDGQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_73d1f4587ca9902c responseId=rc_cde6670d09ec07aa
生成遥测: 出 16.8K tok · 解码 141.4 t/s (峰值 1096) · 端到端 109.9 t/s · 首字 32.4s · 总 152.8s
