// [落点 1] 头部 include 增加：
#include "runtime/gs/ps2_gs_memory.h"

// [落点 2] 匿名命名空间内新增/替换辅助函数
namespace
{

inline bool ReadEnvBool(const char *name, bool fallback) noexcept
{
    char buf[16]{};
    const DWORD len = ::GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (len == 0u || len >= sizeof(buf))
        return fallback;
    if (buf[0] == '1' || buf[0] == 't' || buf[0] == 'T' || buf[0] == 'y' || buf[0] == 'Y')
        return true;
    if (buf[0] == '0' || buf[0] == 'f' || buf[0] == 'F' || buf[0] == 'n' || buf[0] == 'N')
        return false;
    return fallback;
}

template <typename T>
inline uint32_t ExtractTex0Cld(const T &tex0) noexcept
{
    // 若仓库 GSTex0Reg 包含 cld 字段则按 3-bit 硬件语义门控，否则默认 1=无条件加载
    if constexpr (requires { tex0.cld; })
        return static_cast<uint32_t>(tex0.cld) & 7u;
    else
        return 1u;
}

// 通过仓库 GSMem::PixelStorageTraits 读取 swizzled host VRAM（const-safe，依赖 InitLookupTables）
inline uint32_t ReadClutPixelSwizzled(const uint8_t *hostVram,
                                      uint8_t cpsm,
                                      uint32_t cbp,
                                      uint32_t cbw,
                                      uint32_t x,
                                      uint32_t y) noexcept
{
    switch (cpsm)
    {
    case GS_PSM_CT32:
        return GSMem::PixelStorageTraits<GSMem::C32>::Read(GSMem::PageTableC32, hostVram, cbp, cbw, x, y);
    case GS_PSM_CT16:
        return GSMem::PixelStorageTraits<GSMem::C16>::Read(GSMem::PageTableC16, hostVram, cbp, cbw, x, y);
    case GS_PSM_CT16S:
        return GSMem::PixelStorageTraits<GSMem::C16S>::Read(GSMem::PageTableC16S, hostVram, cbp, cbw, x, y);
    default:
        return 0u;
    }
}

// 精确计算 CLUT 像素在 4 MiB VRAM 中的字节偏移，供 ComputeDx11ClutPages 逐项标页
inline uint32_t ComputeClutPixelByteOffset(uint8_t cpsm,
                                           uint32_t cbp,
                                           uint32_t cbw,
                                           uint32_t x,
                                           uint32_t y) noexcept
{
    switch (cpsm)
    {
    case GS_PSM_CT32:
        return GSMem::TargetOffset<GSMem::C32>(cbp, cbw, x, y);
    case GS_PSM_CT16:
        return GSMem::TargetOffset<GSMem::C16>(cbp, cbw, x, y);
    case GS_PSM_CT16S:
        return GSMem::TargetOffset<GSMem::C16S>(cbp, cbw, x, y);
    default:
        return 0u;
    }
}

// PS2 CSM1 T8 (256 项) 块交换：每 32 项内交换 [8..15] 与 [16..23]
inline uint32_t SwizzleCsm1T8Index(uint32_t index) noexcept
{
    return (index & 0xE7u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
}

} // namespace

// [落点 3] 替换配置加载、PSM 判定、页计算、准入评估与常量构建
GSDx11TexConfig LoadDx11TexConfigFromEnv(const GSDx11TexConfig &base) noexcept
{
    GSDx11TexConfig cfg = base;
    cfg.enableTextures = ReadEnvBool("PS2X_DX11_TEX", cfg.enableTextures);
    cfg.enableSwizzleAddressing = ReadEnvBool("PS2X_DX11_TEX_SWIZZLE", cfg.enableSwizzleAddressing);
    cfg.enablePalettedTextures = ReadEnvBool("PS2X_DX11_TEX_PALETTED", cfg.enablePalettedTextures);
    cfg.enableCsm2Clut = ReadEnvBool("PS2X_DX11_TEX_CSM2", cfg.enableCsm2Clut);
    cfg.enableDepthAsTexture = ReadEnvBool("PS2X_DX11_TEX_Z", cfg.enableDepthAsTexture);
    return cfg;
}

bool IsDx11DepthTexPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsDx11SupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_T8:
    case GS_PSM_T4:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return true;
    default:
        return false; // T8H, T4HL, T4HH, Z16, Z16S 保守回退 CPU
    }
}

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept
{
    GSDx11PageMask mask{};
    const uint32_t w = (width > 0u) ? static_cast<uint32_t>(width) : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (height > 0u) ? static_cast<uint32_t>(height) : (1u << ClampU32(tex0.th, 0u, 10u));

    const uint32_t pageW = PageDimsW(tex0.psm);
    const uint32_t pageH = PageDimsH(tex0.psm);

    // 与 GSMem::PixelStorageTraits::PageId 的 (bw * 64) / pageW 严格对齐
    const uint32_t stridePages = (static_cast<uint32_t>(tex0.tbw) * 64u) / pageW;
    const uint32_t pagesX = std::max<uint32_t>(1u, (w + pageW - 1u) / pageW);
    const uint32_t pagesY = std::max<uint32_t>(1u, (h + pageH - 1u) / pageH);

    // 非页对齐块偏移：(tbp0 & 31) + BlockId(<=31) 最多进位 +1 页
    const uint32_t basePage = (tex0.tbp0 >> 5u) & (kDx11PageCount - 1u);
    const bool hasBlockCarry = (tex0.tbp0 & 31u) != 0u;

    for (uint32_t py = 0u; py < pagesY; ++py)
    {
        const uint32_t rowBase = basePage + py * stridePages;
        for (uint32_t px = 0u; px < pagesX; ++px)
        {
            const uint32_t p = (rowBase + px) & (kDx11PageCount - 1u);
            mask.Set(p);
            if (hasBlockCarry)
                mask.Set((p + 1u) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept
{
    GSDx11PageMask mask{};
    if (!IsDx11PalettedPsm(tex0.psm) || !IsDx11SupportedClutPsm(tex0.cpsm))
        return mask;

    const uint32_t count = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    if (tex0.csm == 0u) // CSM1（仓库与硬件口径：0=CSM1, 1=CSM2）
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t s = (tex0.psm == GS_PSM_T8) ? SwizzleCsm1T8Index(i) : i;
            const uint32_t x = (tex0.psm == GS_PSM_T8) ? (s & 15u) : (i & 7u);
            const uint32_t y = (tex0.psm == GS_PSM_T8) ? (s >> 4u) : (i >> 3u);
            const uint32_t byteAddr = ComputeClutPixelByteOffset(tex0.cpsm, tex0.cbp, 1u, x, y);
            mask.Set((byteAddr / kDx11PageSizeBytes) & (kDx11PageCount - 1u));
        }
    }
    else // CSM2：线性 (cou*16 + i, cov)，遍历全部项防止漏掉中间页
    {
        const uint32_t x0 = static_cast<uint32_t>(texclut.cou) * 16u;
        const uint32_t y0 = static_cast<uint32_t>(texclut.cov);
        const uint32_t cbw = static_cast<uint32_t>(texclut.cbw);
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t byteAddr = ComputeClutPixelByteOffset(tex0.cpsm, tex0.cbp, cbw, x0 + i, y0);
            mask.Set((byteAddr / kDx11PageSizeBytes) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept
{
    GSDx11TexEvalResult res{};
    if (!(in.enableTextures || in.config.enableTextures))
    {
        res.rejectCode = GSDx11TexRejectCode::FeatureDisabled;
        return res;
    }

    const GSTex0Reg &tex0 = in.state.context.tex0;
    if (!IsDx11SupportedTexPsm(tex0.psm))
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedTexPsm;
        return res;
    }
    if (IsDx11DepthTexPsm(tex0.psm) && !in.config.enableDepthAsTexture)
    {
        res.rejectCode = GSDx11TexRejectCode::DepthAsTextureDisabled;
        return res;
    }

    const uint32_t w = (in.state.textureWidth > 0u) ? in.state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (in.state.textureHeight > 0u) ? in.state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    if (w == 0u || h == 0u || w > 1024u || h > 1024u)
    {
        res.rejectCode = GSDx11TexRejectCode::InvalidTexDimensions;
        return res;
    }

    if (static_cast<uint32_t>((in.state.context.tex1 >> 2u) & 0x7ull) != 0u)
    {
        res.rejectCode = GSDx11TexRejectCode::MipmapUnsupported;
        return res;
    }

    const uint32_t wms = static_cast<uint32_t>(in.state.context.clamp & 0x3ull);
    const uint32_t wmt = static_cast<uint32_t>((in.state.context.clamp >> 2u) & 0x3ull);
    if (wms > 1u || wmt > 1u)
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedClampMode;
        return res;
    }

    res.isPaletted = IsDx11PalettedPsm(tex0.psm);
    if (res.isPaletted)
    {
        if (!in.config.enablePalettedTextures)
        {
            res.rejectCode = GSDx11TexRejectCode::PalettedDisabled;
            return res;
        }
        if (tex0.csm != 0u && !in.config.enableCsm2Clut)
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutStorageMode;
            return res;
        }
        if (!IsDx11SupportedClutPsm(tex0.cpsm))
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutPsm;
            return res;
        }
    }

    res.texPages = ComputeDx11TexPages(tex0, static_cast<uint16_t>(w), static_cast<uint16_t>(h));
    if (res.texPages.Intersects(in.targetPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsFramebuffer;
        return res;
    }
    if (res.texPages.Intersects(in.zPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsDepthBuffer;
        return res;
    }
    if (res.texPages.Intersects(in.hwOwnedPages) ||
        res.texPages.Intersects(in.batchColorPages) ||
        res.texPages.Intersects(in.batchZPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsHwOwnedOrActiveBatch;
        return res;
    }

    if (res.isPaletted)
    {
        res.clutPages = ComputeDx11ClutPages(tex0, in.texclut);
        if (res.clutPages.Intersects(in.targetPages) ||
            res.clutPages.Intersects(in.zPages) ||
            res.clutPages.Intersects(in.hwOwnedPages) ||
            res.clutPages.Intersects(in.batchColorPages) ||
            res.clutPages.Intersects(in.batchZPages))
        {
            res.rejectCode = GSDx11TexRejectCode::ClutOverlapsWriteTarget;
            return res;
        }
    }

    res.key.tbp0 = tex0.tbp0;
    res.key.tbw = tex0.tbw;
    res.key.psm = tex0.psm;
    res.key.tw = tex0.tw;
    res.key.th = tex0.th;
    res.key.tcc = tex0.tcc;
    res.key.tfx = tex0.tfx;
    res.key.fst = in.state.prim.fst ? 1u : 0u;
    res.key.linearFilter = in.state.linearFilter ? 1u : 0u;
    res.key.cbp = res.isPaletted ? tex0.cbp : 0u;
    res.key.cpsm = res.isPaletted ? tex0.cpsm : 0u;
    res.key.csm = res.isPaletted ? tex0.csm : 0u;
    res.key.csa = res.isPaletted ? tex0.csa : 0u;
    res.key.ta0 = in.state.texa.ta0;
    res.key.ta1 = in.state.texa.ta1;
    res.key.aem = in.state.texa.aem ? 1u : 0u;
    res.key.useSwizzle = in.config.enableSwizzleAddressing ? 1u : 0u;
    res.key.clamp = in.state.context.clamp & 0xFull;
    res.key.clutGen = res.isPaletted ? in.clutGen : 0ull;

    res.accepted = true;
    res.rejectCode = GSDx11TexRejectCode::Accepted;
    return res;
}

GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state, bool useSwizzle) noexcept
{
    const GSTex0Reg &tex0 = state.context.tex0;
    const bool isPaletted = IsDx11PalettedPsm(tex0.psm);
    const bool clutIs16Bit = isPaletted && (tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S);

    GSDx11TexSampleConstants cb{};
    cb.tbp0Blocks = tex0.tbp0;
    cb.tbwBlocks = static_cast<uint32_t>(tex0.tbw); // 去掉 max(1)，严格对齐 GSMem::PageId
    cb.texPsm = tex0.psm;
    cb.texFlags = (state.prim.tme ? 1u : 0u) |
                  ((tex0.tcc & 1u) << 1u) |
                  (state.prim.fst ? (1u << 2u) : 0u) |
                  (state.linearFilter ? (1u << 3u) : 0u) |
                  (state.texa.aem ? (1u << 4u) : 0u) |
                  (isPaletted ? (1u << 5u) : 0u) |
                  (clutIs16Bit ? (1u << 6u) : 0u) |
                  (useSwizzle ? (1u << 7u) : 0u);
    cb.texWidth = (state.textureWidth > 0u) ? state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    cb.texHeight = (state.textureHeight > 0u) ? state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    cb.tfx = tex0.tfx & 3u;
    cb.clampMode = static_cast<uint32_t>(state.context.clamp & 0xFull);

    if (isPaletted)
    {
        const uint32_t csaSlots = clutIs16Bit ? (static_cast<uint32_t>(tex0.csa) & 0x1Fu)
                                              : (static_cast<uint32_t>(tex0.csa) & 0x0Fu);
        cb.csaOffset = (tex0.psm == GS_PSM_T4 || clutIs16Bit) ? (csaSlots * 16u) : 0u;
        cb.clutMask = clutIs16Bit ? 0x1FFu : 0xFFu;
    }
    else
    {
        cb.csaOffset = 0u;
        cb.clutMask = 0xFFu;
    }

    cb.ta0 = state.texa.ta0;
    cb.ta1 = state.texa.ta1;
    return cb;
}

// [落点 4] 替换 GSDx11ClutCache::Reset 与 LoadFromHostVram
void GSDx11ClutCache::Reset() noexcept
{
    entriesRaw_.fill(0u);
    lastClutPages_.Clear();
    cbp0_ = 0u;
    cbp1_ = 0u;
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
    hasLoaded_ = false;
    gpuDirty_ = true;
}

void GSDx11ClutCache::LoadFromHostVram(const uint8_t *hostVram,
                                       uint32_t vramSize,
                                       const GSTex0Reg &tex0,
                                       const GSTexClutReg &texclut) noexcept
{
    if (!hostVram || vramSize < kDx11VramSizeBytes || !IsDx11PalettedPsm(tex0.psm) ||
        !IsDx11SupportedClutPsm(tex0.cpsm))
        return;

    switch (ExtractTex0Cld(tex0))
    {
    case 0u: return;
    case 1u: break;
    case 2u: cbp0_ = tex0.cbp; break;
    case 3u: cbp1_ = tex0.cbp; break;
    case 4u:
        if (hasLoaded_ && tex0.cbp == cbp0_) return;
        cbp0_ = tex0.cbp;
        break;
    case 5u:
        if (hasLoaded_ && tex0.cbp == cbp1_) return;
        cbp1_ = tex0.cbp;
        break;
    default: return;
    }

    const bool clutIs16Bit = (tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S);
    const uint32_t count = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    const uint32_t mask = clutIs16Bit ? 0x1FFu : 0xFFu;
    const uint32_t csaSlots = clutIs16Bit ? (static_cast<uint32_t>(tex0.csa) & 0x1Fu)
                                          : (static_cast<uint32_t>(tex0.csa) & 0x0Fu);
    const uint32_t dstOffset = (tex0.psm == GS_PSM_T4 || clutIs16Bit) ? (csaSlots * 16u) : 0u;

    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t x = 0u, y = 0u, cbw = 1u;
        if (tex0.csm == 0u) // CSM1
        {
            cbw = 1u;
            if (tex0.psm == GS_PSM_T8)
            {
                const uint32_t s = SwizzleCsm1T8Index(i);
                x = s & 15u;
                y = s >> 4u;
            }
            else
            {
                x = i & 7u;
                y = i >> 3u;
            }
        }
        else // CSM2
        {
            cbw = static_cast<uint32_t>(texclut.cbw);
            x = static_cast<uint32_t>(texclut.cou) * 16u + i;
            y = static_cast<uint32_t>(texclut.cov);
        }

        const uint32_t dstIdx = (dstOffset + i) & mask;
        // 存原始 32/16-bit 值，不硬编码 TEXA，由 HLSL 结合实时 ta0/ta1/aem 解包
        entriesRaw_[dstIdx] = ReadClutPixelSwizzled(hostVram, tex0.cpsm, tex0.cbp, cbw, x, y);
    }

    lastClutPages_ = ComputeDx11ClutPages(tex0, texclut);
    hasLoaded_ = true;
    gpuDirty_ = true;
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
}

// [落点 5] GSDx11TexReadMirror::Initialize 中将 CLUT 纹理与 SRV 格式改为 DXGI_FORMAT_R32_UINT（宽度 kDx11ClutMaxEntries=512）
//   ctd.Format  = DXGI_FORMAT_R32_UINT;
//   csrv.Format = DXGI_FORMAT_R32_UINT;

// [落点 6] 新增 OnTextureFlush 并替换 SyncPagesFromWritableVram / UploadClutIfDirty
void GSDx11TexReadMirror::OnTextureFlush(const GSDx11PageMask &pendingWrittenPages) noexcept
{
    // TextureFlush 绝不 no-op：并入自上次同步以来写入的 RT/VRAM 页并强制下一批重写常量
    if (pendingWrittenPages.Any())
        sampleMirrorDirty_.UnionWith(pendingWrittenPages);
    hasLastTexConstants_ = false;
}

uint32_t GSDx11TexReadMirror::SyncPagesFromWritableVram(ID3D11DeviceContext *ctx,
                                                        ID3D11Buffer *writableVramBuf,
                                                        const GSDx11PageMask &neededPages) noexcept
{
    if (!ctx || !writableVramBuf || !vramReadBuf_)
        return 0u;

    // 仅同步「脏页 ∩ 本批纹理需要页」，合并连续 8 KiB 页区间，避免整块 4 MiB CopyResource
    const GSDx11PageMask toCopy = sampleMirrorDirty_.Intersect(neededPages);
    if (!toCopy.Any())
        return 0u;

    uint32_t copyCalls = 0u;
    uint32_t p = 0u;
    while (p < kDx11PageCount)
    {
        if (!toCopy.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t runStart = p;
        while (p < kDx11PageCount && toCopy.Test(p))
            ++p;
        const uint32_t runEnd = p;

        const uint32_t byteStart = runStart * kDx11PageSizeBytes;
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, vramSizeBytes_);
        if (byteStart < byteEnd)
        {
            D3D11_BOX srcBox{byteStart, 0u, 0u, byteEnd, 1u, 1u};
            ctx->CopySubresourceRegion(vramReadBuf_.Get(), 0u, byteStart, 0u, 0u, writableVramBuf, 0u, &srcBox);
            ++copyCalls;
        }
    }

    // 仅清除本次实际拷贝的页，其余脏页保留待后续按需同步
    sampleMirrorDirty_.Subtract(toCopy);
    return copyCalls;
}

bool GSDx11TexReadMirror::UploadClutIfDirty(ID3D11DeviceContext *ctx, GSDx11ClutCache &clutCache) noexcept
{
    if (!ctx || !clutTex_)
        return false;
    if (!clutCache.IsGpuUploadDirty())
        return true;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(clutTex_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)))
        return false;

    std::memcpy(mapped.pData, clutCache.EntriesRaw().data(), kDx11ClutMaxEntries * sizeof(uint32_t));
    ctx->Unmap(clutTex_.Get(), 0u);
    clutCache.ClearGpuUploadDirty();
    return true;
}
```

**四类失效口径调用落点**：
- `UploadImage` / `WriteVram`：`texMirror_.OnHostVramWrite(writtenPages); clutCache_.InvalidateIfPagesOverlap(writtenPages);`
- RT 写回完成、后续复用为纹理：`texMirror_.OnRtPagesWritten(rtPages); clutCache_.InvalidateIfPagesOverlap(rtPages);`
- `TextureFlush()`：`texMirror_.OnTextureFlush(pendingWrittenPages);`
- `LoadClut()`：`clutCache_.LoadFromHostVram(hostVram_, vramSize_, tex0, texclut);`（仅置 `gpuDirty_` 并递增 `clutGen_`，不触发 VRAM 纹理重传）。

---

### 4. 逐像素自检边界清单（Host `GSMem` vs HLSL）

用确定性 LCG 填充 4 MiB `hostVram` 后，对以下全部维度组合逐像素比对 `GSMem::ReadTexture` 与 `FetchTexelRaw`（要求 RGBA 误差 = 0）：

| 检查维度 | 覆盖参数 / 坐标清单 | 验证目标 |
| :--- | :--- | :--- |
| **块内柱（Column）边界** | CT32/Z32: `(0,0),(1,0),(0,1),(7,7)`；CT16/16S: `(7,0),(8,0),(15,7)`；T8: `(3,2),(4,2),(7,4),(8,6),(15,15)`；T4: `(0,0),(1,0),(4,2),(5,2),(16,4),(31,15)` | 柱内交错、T8/T4 奇偶行 `x2^y1^y2` 翻转、T4 高低半字节偏移 |
| **跨块 / 跨页边界** | CT32/Z32: `(63,31),(64,0),(0,32),(64,32)`；CT16/16S: `(63,63),(64,0),(0,64),(64,64)`；T8: `(127,63),(128,0),(0,64),(128,64)`；T4: `(127,127),(128,0),(0,128),(128,128)` | `PageExtent` 与 `BlockTable` 跨页衔接 |
| **非页对齐进位与回绕** | `bp ∈ {0, 1, 17, 31, 32, 497, 16383}`；`tbw ∈ {0, 1, 2, 4, 8}` | `(bp & 31) + BlockId >= 32` 跨页进位、`tbw=0/1` 对齐 `PageId`、`4 MiB` 末尾回绕 |
| **CLUT 与 `TEXA` 边界** | CSM1 T8 索引 `{7,8,15,16,23,24,255}`；CSM1 T4 `csa ∈ {0,1,15,16,31}`；CSM2 `cbw=4, cou=3, cov=5`；同一 CT16 CLUT 切换 `(ta0,ta1,aem) = (0,128,0) → (255,64,1)` | CSM1 块交换、CT32(256) vs CT16(512) 槽位、`ComputeDx11ClutPages` 零漏页、`TEXA` 实时解包 |
WebChannel 会话已建立并关闭 (SID=JzY7A9...UuCA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_3ed0aeba61407775 requestId=r_aec36480539061c5 responseId=rc_1c460bc55d0dcc66
生成遥测: 出 8.8K tok · 解码 41.1 t/s (峰值 391) · 端到端 36.4 t/s · 首字 21.3s · 总 236.1s