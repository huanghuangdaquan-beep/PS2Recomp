生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 修复 OpenGL 后端渲染逻辑与 ABI 适配 bug
[Agent 状态] 修正 gl_b1_b8_selfcheck 编译并验证各补丁
[思考] 读取项目文件以分析 OpenGL 渲染后端代码
模型输出:
### 总结论（HEAD 核对裁决）

- **已落，仅核对**：**B4**（`GSGlScopedMakeCurrent` 静态恢复 + `!ownsContext_` 线程校验 + 粘性 `deviceLost_`）、**G1**（`ResolveRenderTargetToHost` 写回后标 `hostNewer_` 并推进 `hostWriteEpoch_`）、**G2**（`GSGlDepthSlot` 记录 `width/height` 并在尺寸不一致时重建；注：未来开启 `enableDepthTest` 时同尺寸换 `zbp` 复用槽仍需补 `glClear(kDepthBufferBit)`）、**G3**（`PresentPboSlot::sourceFbp` 跨源拦截）。
- **HEAD 实锤剩余缺陷（B1/B2/B3/B5/B6/B7/B8）**：
  - **B1**：`gs_gl_vram.cpp` 中 `EncodeRgba8RectToHostVram` / `DecodeHostVramRectToRgba8` 把页单位 `rt.key.fbp` 直接传给按**块单位**寻址的 `GSMem::WriteCT*/ReadCT*`（漏乘 `32u`）；`DecodeDirectRectToRgba8` / `DecodePalettedRectToR8` 仍走 `LinearWordAddr*` 未走 `GSMem` swizzle。
  - **B2**：`gs_gl_shaders.cpp` 的 `FetchPalettedTexel` 未叠加 `csa * 16` 的 256 环绕偏移；`gs_gl_vram.cpp` 的纹理失效依赖 `hostNewer_.Intersects(texPages)`，一旦 `SyncHostDirtyToRenderTarget` 清掉 `hostNewer_` 就会漏刷纹理缓存，需改为按页写序号 `pageWriteEpoch_[512]` 判定。
  - **B3**：`SyncHostDirtyToRenderTarget` 无条件整张 RT 上传，直接覆盖同一 RT 上前一次 GPU 已画但尚未回拷的像素（且未接入 `cfg_.enableFullRtHostSync`）；`ResolveAndBindTexture` 命中 `exactRtMatch` 采样活跃 RT 前未先把该 RT 的 host 脏页拉到 GPU。
  - **B5**：`MapGsAlphaBlend` 对 `FIX > 128` 做了静默 `clamp(1.0f)` 未回退 CPU；`ShadeGsFragment` 就地把 `shaded.a` 乘 `255/128` 破坏 CT32 目的 Alpha，未分路输出 `index=0/1` 双源混合，且 `EvaluateGlBatch` 未按 `enableDualSourceBlend` 拦截 CT32 写 Alpha 的 `SrcAlpha*` 混合。
  - **B6**：`EvaluateGlBatch` 展开 4 顶点 Flat `TRISTRIP`/`TRIFAN` 时两片共用 `vertices[3]` 作 provoking vertex（片 0 应取 `vertices[2]`）；`SPRITE` 在 `FST=0` 下未按 `q` 归一化 `s/t`；`AcquireRenderTarget` 下限固定 `256u` 应允许按实际 bbox 高度按 32 行对齐申请。
  - **B7**：`TryHarvestPresentReadback` 命中 `slot.sourceFbp != sourceFbp` 时直接 `return false` 未释放 `slot.fence` 且保留 `inFlight=true`，在跨 `fbp` 切换与 Path B 交错时造成 fence 泄漏或旧帧回灌。
  - **B8**：`GSGlStateTracker::SetBlend` 在首次 `wantEnable=false` 时置 `blendValid_=true` 却跳过 `glBlendColor`，导致紧接着 `FIX=0x80`（`constAlpha=1.0f`）误判命中影子缓存而漏发 `glBlendColor`；adopted 外部上下文（`adoptedExistingContext`）切换重入时需全量失效状态缓存与 uniform 影子缓存。
- **Harness ABI 失配**：`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 中 `GSVertex` 聚合初始化仍按旧布局顺序填值（把 `u/v` 与 `r/g/b/a/q` 填错位；HEAD `gs_types.h` 的 `GSVertex` 为 13 字段：`x, y, z(double), r, g, b, a, q, s, t, u, v, fog`）。下文给出改用 C++20 指定初始化器、覆盖 B1–B8 独立用例的完整可编译修正版。

## ① 逐条局部最小补丁（B1–B8 + 已落项核对）

### 已落项核对（B4 / G1 / G2 / G3）
- **B4**：已落，仅核对（`gs_gl_device.h` `GSGlScopedMakeCurrent` 仅存 `prevDc_/prevRc_`，析构调 `RestoreCurrentStatic`；`gs_gl_device.cpp` `MakeCurrentInternal` 拦截 `!ownsContext_` 跨线程访问并置粘性 `deviceLost_`）。
- **G1**：已落，仅核对（`gs_gl_vram.cpp` `ResolveRenderTargetToHost` 写回后执行 `hostNewer_.UnionWith(writtenPages)` 与 `++hostWriteEpoch_`）。
- **G2**：已落，仅核对（`gs_gl_vram.cpp` `AttachDepthForZbp` 已按 `slot.width/height` 检测 `sizeMismatch` 重建；当前 `enableDepthTest` 默认 OFF，后续开放深度测试时需在同尺寸换 `zbp` 复用槽处补 `gl.Clear(kDepthBufferBit)`）。
- **G3**：已落，仅核对（`gs_gl_vram.cpp` `PresentPboSlot::sourceFbp` 记录与校验已落；其跨源时的 fence 释放与 Path B 失效见下方 **B7** 补齐）。

### B1：非零 FBP `fbp*32u` 寻址 + 纹理 Swizzle 解码

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`：`EncodeRgba8RectToHostVram`（`rt.key.fbp` 传参处）、`DecodeHostVramRectToRgba8`（`rt.key.fbp` 传参处）、`DecodeDirectRectToRgba8`、`DecodePalettedRectToR8`。
  - 调用侧核对：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `ReadVram`/`WriteVram`（确认传给 `ComputeGsPagesForRect` 的 `base` 已是块单位，即 `fbp * 32u`，不再重复乘 32）。
- **错误机理**：`GSFrameReg::fbp` 单位为 **8KB 页**，`GSMem::ReadCT*/WriteCT*` 与 `ReadVram`/`WriteVram` 的 `bp` 单位均为 **256B 块**（1 页 = 32 块）。`EncodeRgba8RectToHostVram` / `DecodeHostVramRectToRgba8` 直接传 `rt.key.fbp` 导致 `fbp != 0` 时偏移缩小 32 倍；同时 `DecodeDirectRectToRgba8` / `DecodePalettedRectToR8` 仍使用 `LinearWordAddr*` 线性偏移，与 CPU 后端写入的 `GSMem` 块内 swizzle 排列不一致。
- **是否需要开关**：不需要（严格正确性缺陷，直接修复；保留 `GSMem` 统一口径）。
- **局部补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` 中对应四个函数体）：

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// 替换 DecodeDirectRectToRgba8 / DecodePalettedRectToR8 / EncodeRgba8RectToHostVram / DecodeHostVramRectToRgba8

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 统一走 GSMem 块内 swizzle 解码，tbp0 单位为 256B 块，与 GSCpuBackend 完全同口径
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            switch (tex0.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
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
    using namespace GSMem;

    // 调色板索引全部走 GSMem swizzle 读取，避免 T8/T4/T8H/T4HL/T4HH 与 CPU 错位
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            switch (tex0.psm)
            {
            case GS_PSM_T8:
                idx = static_cast<uint8_t>(ReadT8(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4:
                idx = static_cast<uint8_t>(ReadT4(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T8H:
                idx = static_cast<uint8_t>(ReadT8H(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4HL:
                idx = static_cast<uint8_t>(ReadT4HL(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T4HH:
                idx = static_cast<uint8_t>(ReadT4HH(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            default:
                idx = 0u;
                break;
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
    // B1：rt.key.fbp 为页号（8KB），GSMem 接受块号（256B），必须乘 32u 对齐非零 FBP
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            const uint32_t r = src[0];
            const uint32_t g = src[1];
            const uint32_t b = src[2];
            const uint32_t a = src[3];
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
                WriteCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u) | (a << 24u));
                break;
            case GS_PSM_CT24:
                WriteCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u));
                break;
            case GS_PSM_CT16:
                WriteCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                          static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            case GS_PSM_CT16S:
                WriteCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                           PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                            static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            default:
                break;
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
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u; // B1：页号转块号
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = 0x80u;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}
```

### B2：CLUT `csa*16` 256 环绕 + 按页写序号 `pageWriteEpoch_` 失效

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`：私有成员 `hostWriteEpoch_` 旁新增 `pageWriteEpoch_`、`texFlushEpoch_` 与辅助函数声明。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`：`MarkHostDirtyPages`、`MarkHostDirtyAll`、`OnTextureFlush`、`ResolveRenderTargetToHost`、`ResolveAndBindTexture`（调色板与直接色 `needUpload` 判定）。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h` / `gs_gl_shaders.cpp`：`GSGlBatchUniformParams::clutCsaOffset`、`GSGlUniformLocs::uClutOffset`、`FetchPalettedTexel`。
- **错误机理**：
  1. `LoadClut` 按 `(csa * 16 + i) & 0xFF` 写入 256 项 CLUT 槽后，片元着色器 `FetchPalettedTexel` 直接用原始 4/8-bit 索引采样 `u_clutTex`，未叠加 `(csa * 16) & 0xFF`，导致 `T4/T4HL/T4HH` 或非零 `csa` 采样到错误段。
  2. `needUpload` 目前写为 `entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages)`。当 `SyncHostDirtyToRenderTarget` 或 `PushHostDirtyPagesToTbo` 清掉 `hostNewer_` 对应位后，纹理缓存即使过期也因 `hostNewer_` 已清而跳过重传。改为按每页单调写序号 `pageWriteEpoch_[page]` 比较，彻底与 `hostNewer_` 解耦。
- **是否需要开关**：不需要（严格正确性修复）。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h（在 class GSGlVram private 区域新增）
void StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept;
uint64_t MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept;

// 在 hostWriteEpoch_ 下方新增：
std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
uint64_t texFlushEpoch_ = 0u;
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// 新增辅助函数并在 Initialize/Reset 中 pageWriteEpoch_.fill(1u); texFlushEpoch_ = 0u;
void GSGlVram::StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept
{
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            pageWriteEpoch_[p] = epoch;
            bits &= (bits - 1ull);
        }
    }
}

uint64_t GSGlVram::MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept
{
    uint64_t maxEp = texFlushEpoch_;
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            if (pageWriteEpoch_[p] > maxEp)
            {
                maxEp = pageWriteEpoch_[p];
            }
            bits &= (bits - 1ull);
        }
    }
    return maxEp;
}

// 替换 MarkHostDirtyPages / MarkHostDirtyAll / OnTextureFlush：
void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    StampPageWriteEpochs(pages, hostWriteEpoch_); // 独立记录每页写序号，不受 hostNewer_ 清理影响
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 推进全局 texFlushEpoch_，强制下次采样核验最新 VRAM 内容
    ++hostWriteEpoch_;
    texFlushEpoch_ = hostWriteEpoch_;
}

// 在 ResolveRenderTargetToHost 结尾 ++hostWriteEpoch_; 之后补一句：
StampPageWriteEpochs(writtenPages, hostWriteEpoch_);

// 在 ResolveAndBindTexture 中，将调色板与直接色的 needUpload 统一改为：
const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
// 调色板分支：
const bool needUpload = (entry.indexTex == 0u) || (entry.uploadedEpoch < requiredEpoch);
// 上传成功后：entry.uploadedEpoch = requiredEpoch;
// 直接色分支：
const bool needUpload = (entry.tex == 0u) || (entry.uploadedEpoch < requiredEpoch);
// 上传成功后：entry.uploadedEpoch = requiredEpoch;
```

```cpp
// 落点 3：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h
// 在 GSGlBatchUniformParams 末尾新增字段：
uint32_t clutCsaOffset = 0u; // (tex0.csa & 0x1Fu) * 16u，供片元 CLUT 256 环绕寻址
// 在 GSGlUniformLocs 末尾新增：
GSGlInt uClutOffset = -1;
```

```cpp
// 落点 4：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
// (a) kFragmentCommonHelpers 中新增 uniform 并修改 FetchPalettedTexel：
// uniform uint u_clutOffset;
//
// vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
// {
//     ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
//     float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
//     int rawIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
//     // B2：按 (rawIdx + csa * 16) & 0xFF 环绕，兼容 T4/T8 多段 CLUT 与 CLD=0 仅切 CSA
//     int clutIdx = (rawIdx + int(u_clutOffset)) & 255;
//     return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
// }
//
// (b) QueryUniformLocs 中补充：
outLocs.uClutOffset = gl.GetUniformLocation(program, "u_clutOffset");
// (c) BindAndApplyUniforms 中补充参数级去重提交：
if (loc.uClutOffset >= 0 && (forceAll || s.clutCsaOffset != p.clutCsaOffset))
{
    gl.Uniform1ui(loc.uClutOffset, p.clutCsaOffset);
}
// (d) gs_gl_hw_backend.cpp 填 GSGlBatchUniformParams 时设置：
// params.clutCsaOffset = (static_cast<uint32_t>(key.csa) * 16u) & 0xFFu;
```

*(注：若 `gs_gl_vram.cpp` 使用 `_BitScanForward64`，文件顶部在 `#ifdef _MSC_VER` 下补 `#include <intrin.h>`。)*

### B3：目标页局部同步 + 采样源 RT 双 Pull

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`：新增 `bool enableFullRtHostSync_ = false;`。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`：`Initialize`（读取 `config.enableFullRtHostSync`）、`SyncHostDirtyToRenderTarget`、`ResolveAndBindTexture`（`exactRtMatch` 分支）。
  - 调用侧核对：`gs_gl_hw_backend.cpp` 中 `WriteVram`/`UploadImage` 在写入 host VRAM 前必须先对目标写入页调用 `vram_->PullGpuPagesToHost(writePages)`，确保同页混合 GPU+Host 写时 host 侧保留 GPU 已有像素。
- **错误机理**：
  1. `SyncHostDirtyToRenderTarget` 检测到 `dirty.Any()` 后直接解码并 `TexSubImage2D` 整张 RT，把 `rt.colorTex` 中未回拷到 host 的其他页 GPU 绘制结果用旧 host 内存覆盖掉。
  2. `ResolveAndBindTexture` 命中 `exactRtMatch`（直接采样活跃 RT 纹理）时未先同步 `overlappingRt` 上的 host 脏页，导致采样源页遗漏 host 局部写入。
- **是否需要开关**：沿用仓库已有排障回退开关 `GSGlConfig::enableFullRtHostSync`（env `PS2X_GL_FULL_RT_SYNC`，默认 `false`，已在 `gs_gl_config.{h,cpp}` 定义与读取）；默认走按页局部上传，仅在置 1 且 RT 无 GPU 脏页时回退整张上传。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h（GSGlVram private 字段）
bool enableFullRtHostSync_ = false;
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// (a) Initialize 中补充：
enableFullRtHostSync_ = config.enableFullRtHostSync;

// (b) 替换 SyncHostDirtyToRenderTarget：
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
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);

    // 排障开关：仅在显式开启且 RT 无 GPU 脏页时允许整张 RT 上传，避免覆盖前一次 GPU 像素
    if (enableFullRtHostSync_ && !rt.rtDirtyPages.Any())
    {
        DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
        gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                         static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                         gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else
    {
        // B3：仅按命中的 8KB 页子矩形上传，严格保护同 RT 上其他页的 GPU 绘制像素
        const GSGlPageGeom geom = GetGsPageGeom(rt.key.psm);
        const uint32_t stridePx = std::max(1u, rt.key.fbw) * 64u;
        const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);
        const uint32_t basePage = rt.key.fbp & (kGsTotalPages - 1u);
        const uint32_t numPx = (rt.width + geom.pageWidthPx - 1u) / geom.pageWidthPx;
        const uint32_t numPy = (rt.height + geom.pageHeightPx - 1u) / geom.pageHeightPx;

        for (uint32_t py = 0u; py < numPy; ++py)
        {
            const uint32_t y0 = py * geom.pageHeightPx;
            const uint32_t y1 = std::min(rt.height, y0 + geom.pageHeightPx);
            const uint32_t rowBase = basePage + py * pagesPerRow;
            for (uint32_t px = 0u; px < numPx; ++px)
            {
                const uint32_t pageIdx = (rowBase + px) & (kGsTotalPages - 1u);
                if (!dirty.Test(pageIdx))
                {
                    continue;
                }
                const uint32_t x0 = px * geom.pageWidthPx;
                const uint32_t x1 = std::min(rt.width, x0 + geom.pageWidthPx);
                const uint32_t pw = x1 - x0;
                const uint32_t ph = y1 - y0;
                DecodeHostVramRectToRgba8(rt, x0, y0, pw, ph, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0,
                                 static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                                 static_cast<GSGlSizei>(pw), static_cast<GSGlSizei>(ph),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
        }
    }

    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
}

// (c) ResolveAndBindTexture 的 if (exactRtMatch) 首行补充（采样源 RT 双 Pull）：
if (exactRtMatch)
{
    // B3：采样源 RT 若存在 host 局部写入脏页，先拉齐到 RT 纹理再采样/blit
    SyncHostDirtyToRenderTarget(*overlappingRt);
    ...
}
```

### B5：ABE 单/双源分路输出（不再就地翻倍）+ `FIX > 128` CPU 回退

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` / `gs_gl_state.cpp`：`MapGsAlphaBlend`、`EvaluateGlBatch`。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp`：`ShadeGsFragment`、`kFragmentFboMain`、`GSGlShaders::Initialize`。
- **错误机理**：
  1. `MapGsAlphaBlend` 对 `FIX > 128` 做了 `std::clamp(..., 0.0f, 1.0f)` 截断，未保序回退 CPU。
  2. `ShadeGsFragment` 在 `u_miscFlags.w != 0u` 时直接把 `shaded.a` 乘以 `255.0 / 128.0`，单源输出时写入 CT32 目的帧缓冲的 Alpha 被翻倍破坏。
  3. 需采用 GL 3.3 Core 双源混合（`location=0, index=0` 输出未缩放 `o_color` 写 RT，`location=0, index=1` 输出 2x 缩放 Alpha 供 `GL_SRC1_ALPHA` / `GL_ONE_MINUS_SRC1_ALPHA`）；关闭开关或驱动不支持双源混合时，CT32 写 Alpha 的 `SrcAlpha*` 混合保序回退 CPU。
- **是否需要开关**：沿用仓库已有默认关开关 `GSGlConfig::enableDualSourceBlend`（env `PS2X_GL_DUAL_SRC_BLEND`，默认 `false`，已在 `gs_gl_config.{h,cpp}` 定义与读取）；`FIX > 128` 回退为严格正确性修复，无需开关。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h
// 修改 MapGsAlphaBlend 声明（保留默认参数兼容旧调用）：
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool useDualSource = false) noexcept;
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp
// 在顶部匿名命名空间新增 GL 3.3 Core 双源混合因子常量：
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FAu;

// 替换 MapGsAlphaBlend：
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // B5：FIX > 128 在 PS2 上对应 >1.0 倍率，GL GL_CONSTANT_ALPHA 无法精确表达，必须回退 CPU
    if (alpha.c == 2u && alpha.fix > 128u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const float fixNorm = static_cast<float>(alpha.fix) / 128.0f;
    const GSGlEnum srcA = useDualSource ? kGlSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? kGlOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = invSrcA;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

// 替换 EvaluateGlBatch 中第 5 步「Alpha 混合检查」：
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableDualSourceBlend);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合在未开启双源混合时必须保序回退 CPU，防目的 Alpha 被翻倍破坏
    if (isSrcAlphaBlend && writesAlpha && !config.enableDualSourceBlend)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
```

```cpp
// 落点 3：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
// (a) 从 ShadeGsFragment 中删除「if (u_miscFlags.w != 0u) { shaded.a = ...; }」就地翻倍块，直接 return shaded;
// (b) 保留单源 kFragmentFboMain（用于未开双源/驱动不支持时，仅在 Alpha 被掩码的 CT24 等路径使用），
//     并新增双源片元主体 kFragmentFboDualSrcMain：
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendFactor;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 单独提供 2x 缩放 Alpha 给 GL_SRC1_ALPHA
    o_color = outCol;
    float blendA = (u_miscFlags.w != 0u) ? clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";

// (c) 在 GSGlShaders::Initialize 拼接 fsFboSrc 处改为：
const bool useDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
fsFboSrc = versionHeader + kFragmentCommonHelpers +
           (useDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
// 注：单源 kFragmentFboMain 中仅在 u_miscFlags.w != 0u 且上层确认 alpha 已屏蔽（!writesAlpha）时才对 o_color.a 乘 255/128；
// 若 !supportsDualSourceBlend_，gs_gl_hw_backend.cpp 在 Initialize 完成后将 cfg_.enableDualSourceBlend 置 false 退回安全 CPU 路径。
```

### B6：按实际 bbox 高度申请 RT + 4 顶点 Flat Strip/Fan Provoking Vertex & Sprite STQ

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`：`AcquireRenderTarget`（`rtHeight` 计算行）。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp`：`EvaluateGlBatch` 第 9 步（`isSprite` / `isStrip` / `isFan` 顶点展开）。
  - 调用侧核对：`gs_gl_hw_backend.cpp` 调用 `AcquireRenderTarget(frame, pending_->batchBbox.y1)` 时传入实际绘制 bbox 底边 `y1`（而非固定 512/1024）。
- **错误机理**：
  1. `AcquireRenderTarget` 把 `minHeight` 下限夹在 `256u`，小高度 RT 会多分配显存与带宽；按 `AlignUp(std::max(32u, minHeight), 32u)` 在 `[32u, 1024u]` 申请并在高度增长时先 `ResolveRenderTargetToHost` 再重建，既省带宽又保证大 bbox 扩容不丢像素。
  2. `EvaluateGlBatch` 展开 4 顶点 `TRISTRIP` / `TRIFAN` 时，片 0 `(0,1,2)` 误用了 `batch.vertices[3]` 作为 flat shading provoking vertex，导致片 0 颜色错误；`SPRITE` 在 `FST=0` 且 `v0.q != v1.q` 时，`tr`/`bl` 拷贝了 `tl.q` 却混用了 `br.s`/`br.t` 导致插值错位。
- **是否需要开关**：不需要（严格正确性修复 + 尺寸按需申请；`PS2X_GL_TOPO_EXPAND=0` 拓扑回退开关继续保留）。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp（AcquireRenderTarget 第 2 行）
// 替换原 rtHeight 计算：
const uint32_t rtHeight = std::clamp(AlignUp(std::max(32u, minHeight), 32u), 32u, 1024u);
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp（替换 EvaluateGlBatch 第 9 步 isSprite / isStrip / isFan）
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        // B6：FST=0 的 2D Sprite 先按各自 q 归一化到线性 UV，避免 v0.q != v1.q 时 tr/bl 透视错位
        if (!st.prim.fst)
        {
            if (std::abs(tl.q) > 1.0e-6f) { tl.s /= tl.q; tl.t /= tl.q; }
            if (std::abs(br.q) > 1.0e-6f) { br.s /= br.q; br.t /= br.q; }
            tl.q = 1.0f;
            br.q = 1.0f;
        }
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = tr;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = bl;
    }
    else if (isStrip)
    {
        // B6：每片独立取自身末顶点作 provoking vertex（片 0 取 v2，片 1 取 v3）
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else if (isFan)
    {
        // B6：片 0 取 v2，片 1 取 v3
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
```

### B7：双 PBO `fbp` 切换与 Path B 交错无 fence 泄漏 / 无旧帧混入

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`：新增 `void DiscardPendingPresentReadbacks() noexcept;`。
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`：`TryHarvestPresentReadback`（`sourceFbp` 不匹配分支）与 `DiscardPendingPresentReadbacks` 实现；`Reset` 补清 `slot.sourceFbp = 0xFFFFFFFFu`。
  - 调用侧落点：`gs_gl_hw_backend.cpp` 的 `Present()` 在进入 Path B（host 脏页 / CPU present 回退）前调用 `vram_->DiscardPendingPresentReadbacks()`，并在 `cfg_.pboNonBlocking == true` 首帧或切 `fbp` 无可收割槽时仅复用同 `sourceFbp` 旧帧或退回同步/CPU 读回。
- **错误机理**：`harvestSlot` 检测到 `slot.sourceFbp != sourceFbp` 直接返回 `false` 而不销毁 `slot.fence`、不清 `inFlight`，造成 fence 泄漏；当帧间穿插 Path B（CPU 写 VRAM 后直接 CPU Present）时，之前挂起的同 `fbp` PBO 槽未被作废，下一帧非阻塞收割会把 Path B 之前的旧像素当新帧返回。
- **是否需要开关**：沿用仓库已有开关 `GSGlConfig::pboNonBlocking`（env `PS2X_GL_PBO_NONBLOCK`，默认 `false`，首帧非阻塞旧帧策略保留，仍默认关）；fence 释放与 Path B 作废为严格正确性修复，无需新开关。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h（在 TryHarvestPresentReadback 下方新增声明）
void DiscardPendingPresentReadbacks() noexcept;
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// (a) 新增 DiscardPendingPresentReadbacks：
void GSGlVram::DiscardPendingPresentReadbacks() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        for (PresentPboSlot &slot : presentPbos_)
        {
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.sourceFbp = 0xFFFFFFFFu;
        }
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr && gl.DeleteSync != nullptr)
        {
            gl.DeleteSync(slot.fence);
        }
        slot.fence = nullptr;
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
        slot.sourceFbp = 0xFFFFFFFFu;
    }
}

// (b) 替换 TryHarvestPresentReadback 中 harvestSlot 的 sourceFbp 校验段：
        // B7 + G3：跨源（fbp 已切换）的旧帧读回槽立即销毁 fence 并清槽，防止 fence 泄漏与后续回灌
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.sourceFbp = 0xFFFFFFFFu;
            return false;
        }

// (c) 同步更新 TryHarvestPresentReadback 阻塞分支释放 staleSlot 时一并清 sourceFbp：
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
```

### B8：`StateTracker::SetBlend` 影子缓存错判 + 外部上下文全量失效

- **定位**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` / `gs_gl_state.cpp`：`GSGlStateTracker`（拆分 `blendEnableValid_` / `blendParamsValid_`）。
  - 调用侧落点：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `FlushPendingLocked`（`GSGlScopedMakeCurrent` 绑定成功后）。
- **错误机理**：
  1. `GSGlStateTracker::SetBlend` 用同一个 `blendValid_` 同时守卫开关状态与 `glBlendColor`/`glBlendFuncSeparate` 参数。当首批次 `ABE=0` 时跳过 `if (wantEnable)` 却置 `blendValid_=true`，导致下一批次 `FIX=0x80`（`constAlpha=1.0f`）与初始影子值 `constAlpha_=1.0f` 相等而漏发 `glBlendColor`，实际 GL 仍保持默认 `blendColor.a=0.0f`。
  2. 当启用 `PS2X_GL_REUSE_CURRENT_CTX=1` 复用外部上下文（`ctx_->Caps().adoptedExistingContext == true`）时，两次调用之间外部（如 raylib）会修改当前 GL 上下文的程序、VAO、VBO、Viewport、Scissor、Blend、ColorMask 与纹理绑定，若不失效本地影子缓存会导致全链路状态错乱。
- **是否需要开关**：`SetBlend` 为严格正确性修复，无需开关；外部上下文复用沿用已有 `PS2X_GL_REUSE_CURRENT_CTX`（默认 `0`）。
- **局部补丁**：

```cpp
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h（替换 GSGlStateTracker 中 blendValid_ 成员）
    bool blendEnableValid_ = false;
    bool blendParamsValid_ = false;
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = -1.0f;
```

```cpp
// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp（替换 InvalidateAll 与 SetBlend）
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    
WebChannel 会话已建立并关闭 (SID=0Tl6NE...rICQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_3467e28a303c5206 requestId=r_a47f4ef0ca6d03fb responseId=rc_d6ac0d5807de3dc0
生成遥测: 出 11.3K tok · 解码 17.8 t/s (峰值 200) · 端到端 14.1 t/s · 首字 120.5s · 总 796.1s
