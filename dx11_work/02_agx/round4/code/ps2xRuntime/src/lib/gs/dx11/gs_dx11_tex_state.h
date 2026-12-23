// [落点 A] 替换 kDx11ClutMaxEntries 并新增配置结构体与 env 加载函数
// PS2 1 KiB CLUT 缓存：CT32 占 256 项，CT16/CT16S 满容量占 512 项（CSA 0..31 * 16）
static constexpr uint32_t kDx11ClutMaxEntries = 512u;

// 纹理路径能力与回退开关（未验证路径默认 OFF，自动回退 CPU）
// 环境变量 kill-switch：
//   PS2X_DX11_TEX=0/1          -> enableTextures（默认 false）
//   PS2X_DX11_TEX_SWIZZLE=0/1  -> enableSwizzleAddressing（默认 true）
//   PS2X_DX11_TEX_PALETTED=0/1 -> enablePalettedTextures（默认 false）
//   PS2X_DX11_TEX_CSM2=0/1     -> enableCsm2Clut（默认 false）
//   PS2X_DX11_TEX_Z=0/1        -> enableDepthAsTexture（默认 false）
struct GSDx11TexConfig
{
    bool enableTextures = false;
    bool enableSwizzleAddressing = true;
    bool enablePalettedTextures = false;
    bool enableCsm2Clut = false;
    bool enableDepthAsTexture = false;
};

GSDx11TexConfig LoadDx11TexConfigFromEnv(const GSDx11TexConfig &base = GSDx11TexConfig{}) noexcept;

// [落点 B] 替换 GSDx11TexRejectCode ~ GSDx11ClutCache 声明块
enum class GSDx11TexRejectCode : uint8_t
{
    Accepted = 0,
    FeatureDisabled,
    PalettedDisabled,
    DepthAsTextureDisabled,
    UnsupportedTexPsm,
    UnsupportedClutPsm,
    UnsupportedClutStorageMode,
    UnsupportedClampMode,
    MipmapUnsupported,
    OverlapsFramebuffer,
    OverlapsDepthBuffer,
    OverlapsHwOwnedOrActiveBatch,
    ClutOverlapsWriteTarget,
    InvalidTexDimensions,
};

struct GSDx11TexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint8_t fst = 0u;
    uint8_t linearFilter = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint8_t useSwizzle = 1u;
    uint64_t clamp = 0ull;
    uint64_t clutGen = 0ull;

    bool operator==(const GSDx11TexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               tcc == o.tcc && tfx == o.tfx && fst == o.fst && linearFilter == o.linearFilter &&
               cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem && useSwizzle == o.useSwizzle &&
               clamp == o.clamp && clutGen == o.clutGen;
    }

    bool operator!=(const GSDx11TexKey &o) const noexcept
    {
        return !(*this == o);
    }
};

struct GSDx11TexEvalInput
{
    bool enableTextures = false; // 兼容旧调用点；与 config.enableTextures 取或
    GSDx11TexConfig config{};
    GSDrawState state{};
    GSTexClutReg texclut{};
    GSDx11PageMask targetPages{};
    GSDx11PageMask zPages{};
    GSDx11PageMask hwOwnedPages{};
    GSDx11PageMask batchColorPages{};
    GSDx11PageMask batchZPages{};
    uint64_t clutGen = 0ull;
};

struct GSDx11TexEvalResult
{
    bool accepted = false;
    GSDx11TexRejectCode rejectCode = GSDx11TexRejectCode::FeatureDisabled;
    bool isPaletted = false;
    GSDx11PageMask texPages{};
    GSDx11PageMask clutPages{};
    GSDx11TexKey key{};
};

struct alignas(16) GSDx11TexSampleConstants
{
    uint32_t tbp0Blocks = 0u;
    uint32_t tbwBlocks = 0u; // 原始 tex0.tbw，不做 max(1) 篡改
    uint32_t texPsm = 0u;
    // bit0:tme, bit1:tcc, bit2:fst, bit3:linear, bit4:aem, bit5:isPaletted, bit6:clutIs16Bit, bit7:useSwizzle
    uint32_t texFlags = 0u;

    uint32_t texWidth = 1u;
    uint32_t texHeight = 1u;
    uint32_t tfx = 0u;
    uint32_t clampMode = 0u;

    uint32_t csaOffset = 0u;
    uint32_t ta0 = 0u;
    uint32_t ta1 = 128u;
    uint32_t clutMask = 0xFFu; // CT32=0xFF, CT16/CT16S=0x1FF
};

bool IsDx11PalettedPsm(uint8_t psm) noexcept;
bool IsDx11DepthTexPsm(uint8_t psm) noexcept;
bool IsDx11SupportedTexPsm(uint8_t psm) noexcept;
bool IsDx11SupportedClutPsm(uint8_t cpsm) noexcept;

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept;
GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept;

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept;
GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state,
                                                     bool useSwizzle = true) noexcept;

class GSDx11ClutCache
{
public:
    void Reset() noexcept;
    void LoadFromHostVram(const uint8_t *hostVram,
                          uint32_t vramSize,
                          const GSTex0Reg &tex0,
                          const GSTexClutReg &texclut) noexcept;
    void InvalidateIfPagesOverlap(const GSDx11PageMask &writtenPages) noexcept;

    uint64_t Generation() const noexcept { return clutGen_; }
    const std::array<uint32_t, kDx11ClutMaxEntries> &EntriesRaw() const noexcept { return entriesRaw_; }
    bool IsGpuUploadDirty() const noexcept { return gpuDirty_; }
    void ClearGpuUploadDirty() noexcept { gpuDirty_ = false; }

private:
    std::array<uint32_t, kDx11ClutMaxEntries> entriesRaw_{};
    GSDx11PageMask lastClutPages_{};
    uint32_t cbp0_ = 0u;
    uint32_t cbp1_ = 0u;
    uint64_t clutGen_ = 1ull;
    bool hasLoaded_ = false;
    bool gpuDirty_ = true;
};

// [落点 C] 在 GSDx11TexReadMirror::MarkPagesDirty 下方插入以下 3 个失效入口声明：
// void OnHostVramWrite(const GSDx11PageMask &writtenPages) noexcept { sampleMirrorDirty_.UnionWith(writtenPages); }
// void OnRtPagesWritten(const GSDx11PageMask &writtenPages) noexcept { sampleMirrorDirty_.UnionWith(writtenPages); }
// void OnTextureFlush(const GSDx11PageMask &pendingWrittenPages) noexcept;
```

---

### 3. C++ 实现补丁（`gs_dx11_tex_state.cpp`）

- **落点**：
  1. 头部补充 `#include "runtime/gs/ps2_gs_memory.h"`；
  2. 匿名命名空间内替换旧线性 CLUT 辅助函数（`UnpackRgba16ToRgba8`、`ReadHostVramU32/U16`、`Csm1ClutEntryByteOffset32/16`）为下方 `GSMem` swizzle 读取辅助函数；
  3. 替换 `IsDx11SupportedTexPsm`、`ComputeDx11TexPages`、`ComputeDx11ClutPages`、`EvaluateDx11TextureSupport`、`BuildDx11TexSampleConstants`、`GSDx11ClutCache::Reset/LoadFromHostVram`、`GSDx11TexReadMirror::Initialize`（仅 CLUT 创建段改为 `DXGI_FORMAT_R32_UINT`）、`OnTextureFlush`、`SyncPagesFromWritableVram`、`UploadClutIfDirty`。