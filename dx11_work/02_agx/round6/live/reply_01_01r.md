生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 接续前文内容输出剩余部分以避免截断
模型输出:
从断点继续，直接补齐次因裁决、完整函数级补丁、验证口径与风险防护。

---

### 1. 次因裁决（与主因的边界及必现条件）

- **次因具体内容（`A_Solid` 贡献 0 像素，但一般三角形必现）**：
  1. **边判定缺少内扩容差**：`GSCpuBackend::DrawTriangle`（`gs_cpu_backend.cpp`）以 `kEdgeEpsilon = 1.0e-4f` 判定 `w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f` 才剔除（四边均允许微小负容差进入）；而 `gs_uav_ps.hlsl` 第 151 行为零容差 `w0 < 0.0f || w1 < 0.0f || w2 < 0.0f`。在 `A_Solid` 上，所有像素中心的最小正权重为 $+0.00625$、最大负权重为 $-0.00625$（均远离 $\pm 10^{-4}$），因此该项在 `A_Solid` 上贡献 **0 像素**。
  2. **重心代数基准与舍入顺序不同**：CPU 以 `v2` 为基准顶点先算 `w0, w1` 再 `w2 = 1 - w0 - w1`（且用 `winding * invAbsDenom` 乘法）；HLSL 以 `v0` 为基准顶点先算 `w1, w2` 再 `w0 = 1 - w1 - w2`（且用 `/ (-area)`、`/ area` 除法），在边界 $w \approx -10^{-4}$ 处易产生 1 ULP 覆盖分歧。
  3. **微面积退化阈值不同**：CPU 为 `std::fabs(denom) < 0.001f` 即跳过绘制；HLSL 仅判 `area == 0.0f`（`computePrimBbox` 也仅判 `area2 == 0.0f`）。
  4. **bbox 口径核对结论**：`gs_dx11_eval.cpp` 中 `computePrimBbox` 为 `floor(min)` 到 `ceil(max)` 并 clamp 到 `scissor`，与 `GSCpuBackend::DrawTriangle`（`gs_cpu_backend.cpp` 3474–3482 行）完全一致，**无 bbox 偏差，无需修改 `computePrimBbox`**。
- **在什么形状的三角形上必现**：
  - 任意像素中心 `(x+0.5, y+0.5)` 恰好压在边上或距离边 $< 10^{-4}$ 权重带内的三角形（例如含 45° 斜边、水平/垂直半像素对齐边、或由两个共边三角形拼成的 2D UI 四边形接缝处），零容差会漏掉接缝像素（`cpuOnly > 0`）。
  - 面积极小（$0 < |\text{denom}| < 0.001$）的狭长退化三角形，CPU 不画而 GPU 会产出杂散像素（`dxOnly > 0`）。
- **与主因的边界**：
  - **主因**发生在硬件光栅输入阶段（`TRIANGLELIST` + `Draw(3,0)` 截断 `gs_uav_vs.hlsl` 的 4 顶点 bbox 四边形），决定**候选片元能否进入 PS**，导致右下半盒整片丢失（`A_Solid` 全部 253/253 像素）。
  - **次因**发生在片元进入 PS 之后，决定**逐像素边覆盖裁决是否与 CPU 100% 同构**（决定 1px 贴边/接缝 `cpuOnly` 与微面积 `dxOnly`）。两者必须同时修复。
- **采样点与 Centroid 说明**：CPU（`x+0.5, y+0.5`）与 PS（`uint(pin.position.x) + 0.5f`）采样点已一致；本场景无 MSAA（`SampleDesc.Count = 1`），且 M1 UAV 路径下 PS 不依赖硬件插值器而是用 `GsDrawCB` 手算重心，无 MSAA 时 D3D11 `centroid` 与默认中心采样等价，**不需要也不适用 `centroid` 插值**。

---

### 2. 完整函数级补丁（门控 `PS2X_DX11_EDGE_COVERAGE`，默认 `0`）

#### 拓扑错配与合批修复方案结论
- **为何恢复 `TRIANGLESTRIP` + `Draw(4u, 0u)` 满 bbox 四边形（而不改 VS 用 `TRIANGLELIST` 直接画真实三角）**：若直接让硬件光栅真实三角，D3D11 硬件会先按 **top-left rule（零容差）** 剔除底边、右边及 `-1e-4f` 内扩带上的片元，这些像素根本不会进入 PS，无法与 CPU 对齐；而用 `TRIANGLESTRIP` + `Draw(4u, 0u)` 展开整数矩形 `[minX, maxX+1] × [minY, maxY+1]`，所有整数像素中心均严格落在矩形内部，完全绕开硬件边裁剪，把覆盖判定完整交由 PS 与 CPU 逐行对齐。
- **`gs_uav_vs.hlsl` 无需改动**：其 `vsMain` 已经按 `vid = 0:(minX,minY), 1:(maxX+1,minY), 2:(minX,maxY+1), 3:(maxX+1,maxY+1)` 展开，在 D3D11 `TRIANGLESTRIP` 下自动生成 `(0,1,2)` 与 `(2,1,3)` 两个正面（CW）三角形覆盖完整 bbox。
- **`BindAndDrawGroup` 合批缺陷修复**：开启 `PS2X_DX11_EDGE_COVERAGE=1` 时，保留同状态组外层一次性的管线/SRV/Sampler/Blend/Depth/UAV 绑定，组内循环 `i = 0 .. count-1` 逐图元写入各自 `cur.bbox` 与 `cur.batch` 的 CB，分配 4 顶点并执行 `ctx->Draw(4u, 0u)`，一并解决多图元合批时 CB 被 `first.batch` 锁死的问题。
- **CB 布局零破坏**：复用 `g_flags.x` 空闲 bit7（`FLAG_EDGE_COVERAGE = 1u << 7u`），保持 `sizeof(GsDrawCbCpu) == 416u` 与 16B 对齐。

#### 补丁 1：新增配置字段与环境变量读取

- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` — `struct GSDx11Config` 成员末尾插入。
```cpp
// R6-D1：边覆盖与重心口径对齐开关（env: PS2X_DX11_EDGE_COVERAGE，默认 false/0 保持旧路径零改动）
bool enableEdgeCoverage = false;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` — `LoadGSDx11ConfigFromEnv()` 内其他 env 解析之后插入。
```cpp
// R6-D1：读取 PS2X_DX11_EDGE_COVERAGE，默认 0(false)；仅显式置 1/true 时启用完整 bbox 四边形与 CPU 同口径重心容差
if (const char *edgeCovEnv = std::getenv("PS2X_DX11_EDGE_COVERAGE");
    edgeCovEnv != nullptr && edgeCovEnv[0] != '\0')
{
    cfg.enableEdgeCoverage = (edgeCovEnv[0] == '1' || edgeCovEnv[0] == 't' || edgeCovEnv[0] == 'T');
}
```

#### 补丁 2：HLSL 公共标志位定义

- **落点**：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl` — `FLAG_FST` 定义行后替换/补充该标志常量块。
```hlsl
static const uint FLAG_ABE           = 1u << 0u;
static const uint FLAG_IIP           = 1u << 1u;
static const uint FLAG_TME           = 1u << 2u;
static const uint FLAG_FGE           = 1u << 3u;
static const uint FLAG_AEM           = 1u << 4u;
static const uint FLAG_LINEAR        = 1u << 5u;
static const uint FLAG_FST           = 1u << 6u;
// R6-D1：边覆盖/重心对齐门控位（由 PS2X_DX11_EDGE_COVERAGE 控制，默认 0）
static const uint FLAG_EDGE_COVERAGE = 1u << 7u;
```

#### 补丁 3：PS 重心公式、退化阈值与容差对齐（完整函数体替换）

- **落点**：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl` — 完整替换 `void psMain(GsvIn pin)`。
```hlsl
void psMain(GsvIn pin)
{
    // 1. Scissor 裁剪
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    // 像素中心重心坐标（与 GSCpuBackend::DrawTriangle 的 px=x+0.5, py=y+0.5 对齐）
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        // R6-D1：逐行对齐 gs_cpu_backend.cpp DrawTriangle（3487-3606 行）——
        // 1) 以 v2 为基准顶点求 denom，退化阈值 abs(denom) < 0.001f；
        // 2) 使用 winding * invAbsDenom 乘法顺序求 w0/w1，w2 = 1 - w0 - w1；
        // 3) 采用 kEdgeEpsilon = 1.0e-4f 内扩容差，消除贴边/接缝漏像素。
        float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
        if (abs(denom) < 0.001f) discard;

        float winding = (denom < 0.0f) ? -1.0f : 1.0f;
        float invAbsDenom = 1.0f / abs(denom);
        w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w2 = 1.0f - w0 - w1;
        if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (area == 0.0f) discard;

        w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
        w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
        w0 = 1.0f - w1 - w2;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;
    }

    // 双单精度 Z 重心插值 + 整数 Z 测试
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = AddrLinearBytes(g_zInfo.x, g_fbInfo.y, px, py, zBpp);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ((zWord >> ((zAddr & 2u) * 8u)) & 0xFFFFu)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2-3. 顶点颜色插值 + 纹理取样与合成
    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL（tfx>=2 HIGHLIGHT 已由 C++ 侧回退）
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 【待实测】FGE 雾化一期由 C++ 准入层回退；pin.fog 仅保留透传占位

    // 4. 混合（Cs/Cd/0/FIX；不支持组合已在准入层回退，此处保守默认）
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = (fbPsm == PSM_CT16 || fbPsm == PSM_CT16S)
                      ? AddrLinearBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbBpp)
                      : AddrC32Swizzle(g_fbInfo.x, g_fbInfo.y, px, py);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ((fbWord >> ((fbAddr & 2u) * 8u)) & 0xFFFFu) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    // 5. 写回 VRAM（FBMSK 已在准入层拦截；32-bit 单图元无竞争直写，16-bit 原子 RMW）
    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    // 写回深度（g_zInfo.w == 0 即 zmask==false 时写入）
    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}
```

#### 补丁 4：DX11 后端拓扑、顶点数与合批逐图元 CB 修复（完整函数体替换）

- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` — 完整替换 `FillCbFromBatch`、`BindAndDrawBatch`、`BindAndDrawGroup`。
```cpp
// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    // R6-D1：bit7 置入 FLAG_EDGE_COVERAGE，不改变 sizeof(GsDrawCbCpu)==416u
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}
```

```cpp
bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
    }
    vram_->UnbindUav();

    // R6-D1：开关开启时用 4 顶点 TRIANGLESTRIP 展开完整 g_bbox 四边形，
    // 消除 Draw(3) + TRIANGLELIST 导致的右下半盒截断；开关关闭时保持旧 Draw(3) 零改动。
    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);

    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, b, item.bbox, item.clutSlot, isIndexed, useFullBboxQuad);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad)
    {
        // 占位填充第 4 顶点，防止 IA 读取 vid=3 时触发 D3D11 调试层越界告警
        verts[3] = verts[2];
    }

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(useFullBboxQuad
                                    ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                    : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u);

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}
```

```cpp
bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];
    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }

    // 同状态组共享一次 RS/IA Layout/VS/PS/Samplers/SRVs/Blend/Depth/UAV 绑定
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {
        gClutSrv,
        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
        gIdxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
    {
        // R6-D1：M1 UAV 路径下 PS 从 GsDrawCB 读取单三角形顶点与 bbox，
        // 组内逐图元更新 CB 并以 TRIANGLESTRIP + Draw(4, 0) 展开完整 bbox，
        // 同步修复单图元半盒截断与多图元合批只写 first.batch 的缺陷。
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (size_t i = 0u; i < count; ++i)
        {
            const PendingBatch &cur = items[start + i];
            GSDx11RingSlice vSlice{}, cSlice{};
            if (!vertexRing_->Alloc(4u, vSlice)) { ok = false; break; }
            if (!constRing_->Alloc(1u, cSlice))
            {
                vertexRing_->UnmapSlice(vSlice);
                ok = false;
                break;
            }

            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, cur.batch, cur.bbox, cur.clutSlot, gIsIndexed, true);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            FillVertsFromBatch(verts, cur.batch);
            verts[3] = verts[2];

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(4u, 0u);
        }
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
        GSDx11RingSlice vSlice{}, cSlice{};
        if (!vertexRing_->Alloc(vertCount, vSlice))
        {
            ok = false;
        }
        else if (!constRing_->Alloc(1u, cSlice))
        {
            vertexRing_->UnmapSlice(vSlice);
            ok = false;
        }
        else
        {
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed, false);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            for (size_t i = 0u; i < count; ++i)
                FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(vertCount, 0u);
        }
    }

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}
```

#### 附带诊断打印修复（可选，仅修 `dx11_compare_selfcheck.cpp` 日志 `dx=` 覆盖假象）

- **落点**：`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` — `CompareCase` 第 171–173 行（替换 `PackedName` 复用同一 `static char buf[32]` 的打印语句）。
```cpp
    if (res.diff > 0u)
        std::printf(" firstDiff=(%u,%u) cpu=0x%08X dx=0x%08X", res.firstX, res.firstY,
                    res.firstCpu, res.firstDx);
```

---

### 3. `dx11_compare_selfcheck` 验证口径与两次运行预期

1. **开关关闭（验证旧行为零改动）**
   - 运行：`PS2X_DX11_EDGE_COVERAGE=0 ./dx11_compare_selfcheck.exe`（或不设置该环境变量）
   - 预期 `A_Solid` 日志：
     ```text
     [dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536 firstDiff=(138,102) cpu=0xFF3C3CFF dx=0xFF604020 | cpuOnly=253 dxOnly=0 bothDiffColor=0 bothSame=547 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
     ```
   - 判定：`diff=253`、`cpuOnly=253`、`dxOnly=0`、`bothSame=547`、`snapMismatch=0` 与基线一致。

2. **开关开启（验证残差归零）**
   - 运行：`PS2X_DX11_EDGE_COVERAGE=1 ./dx11_compare_selfcheck.exe`
   - 预期 `A_Solid` 日志：
     ```text
     [dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=0/65536 | cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 -> PASS
     ```
   - 硬判定标准：
     - **必须为 0**：`lost=0`、`fallback=0`、`diff=0`、`cpuOnly=0`、`dxOnly=0`、`bothDiffColor=0`、`snapMismatch=0`。
     - **必须严格相等**：`dxActive=1`、`accepted=1`、`bothSame=800`（对齐 CPU 总覆盖数 $547+253=800$）；`gpuAccepted >= 1`（退出码不为 `3`），且当 B–F 均无残差时进程退出码为 `0`。

---

### 4. 风险防护与红线约束

- **默认关与零侵入回退**：`PS2X_DX11_EDGE_COVERAGE` 默认为 `0`，关闭后 C++ 与 HLSL 均走原路径，零行为漂移；`GSCpuBackend` 完整保留作为逐像素对照 oracle 与设备丢失/异常回退路径。
- **防内点错绘与越界**：满 bbox 四边形仅扩大候选片元覆盖，不改动有效内点的重心权重公式（所有严格内点 $w_0, w_1, w_2 > 0$ 与原结果数学等价）；`abs(denom) < 0.001f` 拦截极小面积退化三角防杂散 `dxOnly`；`vertexRing_->Alloc(4u)` 并拷贝 `verts[3] = verts[2]` 防止 D3D11 调试层越界告警；`BindAndDrawGroup` 逐图元刷新 CB 消除多图元合批串扰。
- **零特化红线**：全部逻辑仅基于通用包围盒、图元拓扑与像素中心重心方程，无任何游戏名、特定 VRAM 地址、特定图元序列或特定纹理尺寸的特化捷径。
WebChannel 会话已建立并关闭 (SID=5ZO8D_...bGuw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_03fdde57a07b6b2a requestId=r_8a06e8c836c1f5cd responseId=rc_ea6c4e6e5fc1edbb
生成遥测: 出 9.0K tok · 解码 145.0 t/s (峰值 614) · 端到端 94.8 t/s · 首字 23.2s · 总 94.9s
