生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写 OpenGL 后端渲染逻辑与异步同步机制
[Agent 状态] 完成视口裁切与 GL 环境配置
[思考] 更新文件名以匹配目标文件
模型输出:
### a) 续完：`GSGlHwBackend::ApplyBatchTransformAndScissorLocked` 完整补丁与配置项

补充落点修正为 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` / `GSGlHwBackend`；新增 `GSGlConfig::xyOffsetTruncateInt = false`（env `PS2X_GL_XYOFFSET_TRUNC=0|1`，`0` 为精确 12.4 除 16，`1` 为整像素截断 `>> 4` 对齐 CPU）。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
// 落点：GSGlHwBackend::FlushPendingLocked() 内替换写死 u.xyOffsetX/Y = 0.0f 的变换与裁剪配置
bool GSGlHwBackend::ApplyBatchTransformAndScissorLocked(const GSGlBatchKey &key,
                                                        const GSGlRenderTarget &rt,
                                                        GSGlBatchUniformParams &outUniforms,
                                                        bool &outScissorEmpty) noexcept
{
    const GSGlProcs &gl = device_.Procs();

    // 1) 保守越界守卫：12.4 无符号 16 位超出或 RT 尺寸非法时通知调用方回退 CPU
    if (key.xyOffX > 0xFFFFu || key.xyOffY > 0xFFFFu || rt.width == 0u || rt.height == 0u)
    {
        outScissorEmpty = false;
        return false;
    }

    // 2) 从批次键恢复 12.4 定点 xyoffset（与 EvaluateGlBatch 保持同一口径），在 VS NDC 换算前扣减
    const float ofxPx = config_.xyOffsetTruncateInt
                            ? static_cast<float>(key.xyOffX >> 4u)
                            : (static_cast<float>(key.xyOffX) * (1.0f / 16.0f));
    const float ofyPx = config_.xyOffsetTruncateInt
                            ? static_cast<float>(key.xyOffY >> 4u)
                            : (static_cast<float>(key.xyOffY) * (1.0f / 16.0f));

    outUniforms.rtWidth = static_cast<float>(rt.width);
    outUniforms.rtHeight = static_cast<float>(rt.height);
    outUniforms.xyOffsetX = ofxPx;
    outUniforms.xyOffsetY = ofyPx;

    // 3) 视口映射整个 RT（FBO 不翻转 Y，行 0 即 PS2 顶行）
    stateTracker_.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height));

    // 4) PS2 SCISSOR 为闭区间 [x0, x1] x [y0, y1]，转 GL 半开区间 [x0, x1+1) x [y0, y1+1) 并夹紧到 RT 边界
    if (key.scissorX1 < key.scissorX0 || key.scissorY1 < key.scissorY0)
    {
        outScissorEmpty = true;
        return true;
    }
    const uint32_t x0 = std::min<uint32_t>(key.scissorX0, rt.width);
    const uint32_t y0 = std::min<uint32_t>(key.scissorY0, rt.height);
    const uint32_t x1 = std::min<uint32_t>(key.scissorX1 + 1u, rt.width);
    const uint32_t y1 = std::min<uint32_t>(key.scissorY1 + 1u, rt.height);
    if (x1 <= x0 || y1 <= y0)
    {
        outScissorEmpty = true;
        return true;
    }

    outScissorEmpty = false;
    stateTracker_.SetScissor(gl,
                             true,
                             static_cast<GSGlInt>(x0),
                             static_cast<GSGlInt>(y0),
                             static_cast<GSGlSizei>(x1 - x0),
                             static_cast<GSGlSizei>(y1 - y0));
    return true;
}
```

---

### b) `TRIANGLESTRIP` / `TRIANGLEFAN` / `SPRITE` 展开为三角形的落点

**裁决：待真机验证（需补齐展开实现并由默认 OFF 开关控制）。** 现状准入仅放行单一 `GS_PRIM_TRIANGLE`（3 顶点）；新增 `config.enableExpandedPrims = false`（env `PS2X_GL_ENABLE_EXPANDED_PRIMS=0|1`），开启后在 `GSGlBatchQueue::Append()` 直接展开为 `GL_TRIANGLES` 顶点流并送入 `glDrawArrays(GL_TRIANGLES, first, count)`。

- **展开与 Provoking Vertex 规则**：
  - `TRIANGLESTRIP`（`vertexCount >= 3`）：第 `i` 个三角形取 `odd ? (i+1, i, i+2) : (i, i+1, i+2)` 维持一致绕向，Flat 颜色取末顶点 `v[i+2]`，2D 叉积为 0 的退化三角形跳过。
  - `TRIANGLEFAN`（`vertexCount >= 3`）：第 `i` 个三角形取 `(0, i+1, i+2)`，Flat 颜色取 `v[i+2]`，零面积退化跳过。
  - `SPRITE`（`vertexCount >= 2 && (vertexCount & 1) == 0`）：每对 `(v0, v1)` 展开为 `(tl, tr, br)` 与 `(tl, br, bl)`（6 顶点）；RGBA、Z、Fog 一律取末顶点 `v1`，仅 `(x, y)` 与 `(u, v)` 插值；零宽高退化跳过。
- **强制回退 CPU**：`POINT`/`LINE`/`LINESTRIP`；`SPRITE` 且 `FST == 0`（STQ 语义保守回退）；最坏展开顶点数 `> config.maxBatchVertices`；`xyoffset` 越界或扣减后顶点超出 `[-4096, 4096]`。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 匿名 namespace 新增辅助 + 替换 EvaluateGlBatch / GSGlBatchQueue::Append
namespace
{
inline bool IsDegenerateTri2D(const GSVertex &a, const GSVertex &b, const GSVertex &c) noexcept
{
    const float cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    return std::fabs(cross) <= 1.0e-6f;
}

inline uint32_t CountExpandedVertices(const GSPrimitiveBatch &batch) noexcept
{
    switch (batch.state.prim.type)
    {
    case GS_PRIM_TRIANGLE:
        return (batch.vertexCount == 3u) ? 3u : 0u;
    case GS_PRIM_TRIANGLESTRIP:
    case GS_PRIM_TRIANGLEFAN:
        return (batch.vertexCount >= 3u) ? ((batch.vertexCount - 2u) * 3u) : 0u;
    case GS_PRIM_SPRITE:
        return (batch.vertexCount >= 2u && (batch.vertexCount & 1u) == 0u)
                   ? ((batch.vertexCount / 2u) * 6u)
                   : 0u;
    default:
        return 0u;
    }
}
} // namespace

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const uint8_t primType = st.prim.type;

    // 1) 图元类型准入（默认 OFF 维持仅单一 TRIANGLE 3 顶点保守口径）
    const bool isTri = (primType == GS_PRIM_TRIANGLE);
    const bool isExpandedAllowed = config.enableExpandedPrims &&
                                   (primType == GS_PRIM_TRIANGLESTRIP ||
                                    primType == GS_PRIM_TRIANGLEFAN ||
                                    primType == GS_PRIM_SPRITE);
    if (!isTri && !isExpandedAllowed)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    // SPRITE 在 FST=0 (STQ) 下保守回退 CPU
    if (primType == GS_PRIM_SPRITE && !st.prim.fst)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }

    const uint32_t worstCaseVerts = CountExpandedVertices(batch);
    if (worstCaseVerts == 0u || worstCaseVerts > config.maxBatchVertices)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }

    if (ctx.xyoffset.ofx > 0xFFFFu || ctx.xyoffset.ofy > 0xFFFFu)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedXyOffset;
        return res;
    }
    const float ofxPx = config.xyOffsetTruncateInt
                            ? static_cast<float>(ctx.xyoffset.ofx >> 4u)
                            : (static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f));
    const float ofyPx = config.xyOffsetTruncateInt
                            ? static_cast<float>(ctx.xyoffset.ofy >> 4u)
                            : (static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f));

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器校验：ZMSK 极性以仓库 DX11 eval 为准（zmask==true 禁止深度写），
    //    反深度归一化完成前禁放 GEQUAL(2) / GREATER(3)
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    if (!config.enableDepthTest)
    {
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
    else if (test.zte && test.ztst >= 2u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 扣减 xyoffset 后计算 bbox 与 4096 边界安全检查
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = minX;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = minY;
    for (uint32_t i = 0u; i < batch.vertexCount; ++i)
    {
        const float px = batch.vertices[i].x - ofxPx;
        const float py = batch.vertices[i].y - ofyPx;
        if (!std::isfinite(px) || !std::isfinite(py) ||
            std::fabs(px) > 4096.0f || std::fabs(py) > 4096.0f)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedXyOffset;
            return res;
        }
        minX = std::min(minX, px);
        maxX = std::max(maxX, px);
        minY = std::min(minY, py);
        maxY = std::max(maxY, py);
    }

    if (ctx.scissor.x1 < ctx.scissor.x0 || ctx.scissor.y1 < ctx.scissor.y0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;

    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 记录最坏展开顶点数供 CanAppend 容量检查；实际展开直写队列避免堆分配
    res.expandedVertCount = worstCaseVerts;
    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

void GSGlBatchQueue::Append(const GSPrimitiveBatch &batch, const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    const GSDrawState &st = batch.state;
    const uint8_t primType = st.prim.type;

    if (primType == GS_PRIM_TRIANGLE)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &v2 = batch.vertices[2];
        if (!IsDegenerateTri2D(v0, v1, v2))
        {
            vertices.push_back(BuildVertex(v0, st, v2));
            vertices.push_back(BuildVertex(v1, st, v2));
            vertices.push_back(BuildVertex(v2, st, v2));
            ++primCount;
        }
        return;
    }

    if (primType == GS_PRIM_TRIANGLESTRIP)
    {
        for (uint32_t i = 0u; i + 2u < batch.vertexCount; ++i)
        {
            const bool odd = (i & 1u) != 0u;
            const GSVertex &a = batch.vertices[odd ? (i + 1u) : i];
            const GSVertex &b = batch.vertices[odd ? i : (i + 1u)];
            const GSVertex &c = batch.vertices[i + 2u];
            const GSVertex &prov = batch.vertices[i + 2u]; // Strip 末顶点为 provoking vertex
            if (IsDegenerateTri2D(a, b, c))
            {
                continue;
            }
            vertices.push_back(BuildVertex(a, st, prov));
            vertices.push_back(BuildVertex(b, st, prov));
            vertices.push_back(BuildVertex(c, st, prov));
            ++primCount;
        }
        return;
    }

    if (primType == GS_PRIM_TRIANGLEFAN)
    {
        const GSVertex &hub = batch.vertices[0];
        for (uint32_t i = 0u; i + 2u < batch.vertexCount; ++i)
        {
            const GSVertex &b = batch.vertices[i + 1u];
            const GSVertex &c = batch.vertices[i + 2u];
            if (IsDegenerateTri2D(hub, b, c))
            {
                continue;
            }
            vertices.push_back(BuildVertex(hub, st, c));
            vertices.push_back(BuildVertex(b, st, c));
            vertices.push_back(BuildVertex(c, st, c));
            ++primCount;
        }
        return;
    }

    if (primType == GS_PRIM_SPRITE)
    {
        for (uint32_t i = 0u; i + 1u < batch.vertexCount; i += 2u)
        {
            const GSVertex &v0 = batch.vertices[i];
            const GSVertex &v1 = batch.vertices[i + 1u];
            if (v0.x == v1.x || v0.y == v1.y)
            {
                continue;
            }
            // PS2 Sprite：颜色 RGBA、Z、Fog 全部取末顶点 v1，不受 IIP 影响
            GSGlVertex tl = BuildVertex(v0, st, v1);
            GSGlVertex br = BuildVertex(v1, st, v1);
            tl.z = br.z;
            tl.rgba = br.rgba;
            tl.fogAndFlags = br.fogAndFlags;

            GSGlVertex tr = tl;
            tr.x = br.x;
            tr.s = br.s;

            GSGlVertex bl = tl;
            bl.y = br.y;
            bl.t = br.t;

            vertices.push_back(tl);
            vertices.push_back(tr);
            vertices.push_back(br);
            vertices.push_back(tl);
            vertices.push_back(br);
            vertices.push_back(bl);
            primCount += 2u;
        }
    }
}
```

---

### c) GLSL 330 vs 430 能力分级探测与选择

**裁决：需修正。** 现状缺少 Core/Compat 双路径扩展探测、`GL_MAX_TEXTURE_IMAGE_UNITS` / `GL_MAX_FRAGMENT_IMAGE_UNIFORMS` 限额检查、430 编译失败自动降级 330，以及 `PS2X_GL_FORCE_GLSL330` 降级开关。

| 档位 | 触发前提 | 可用特性 | 缺失/失败降级目标 | HD4400 默认状态 |
| :--- | :--- | :--- | :--- | :--- |
| **430-ImageStore** | `requestedPath==Image43` + GL≥4.3 + `!forceGlsl330` + `ARB_shader_image_load_store` + `maxFragmentImageUnits>=1` + `maxTbo>=1M` | `r32ui` TBO `imageStore` | 任一项不满足 → **430-FBO / 330-FBO** | **OFF**（未验证路径，不假设可用） |
| **430-FBO** | GL≥4.3 + `!forceGlsl330` + `maxTexImageUnits>=2` + `maxTexSize>=1024` | GLSL 430 core + FBO+PBO | `forceGlsl330=1` 或 430 编译失败 → **330-FBO** | 自动探测，失败无痛降 330 |
| **330-FBO（基线）** | 硬件渲染器 + GL≥3.3 + `FenceSync` + `maxTexImageUnits>=2` + `maxTexSize>=1024` | GLSL 330 core + FBO+PBO + R8/CLUT | 软光栅或低于 3.3 → **CpuFallback** | **基线保底** |

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp 替换 ProbeCapabilities()
namespace
{
constexpr GSGlEnum kGlMaxTextureImageUnits = 0x8872u;
constexpr GSGlEnum kGlMaxImageUnits = 0x8F38u;
constexpr GSGlEnum kGlMaxFragmentImageUniforms = 0x90CEu;
constexpr uint32_t kMinVramTboTexels = 1048576u; // 4 MiB / 4 B (R32UI)

bool ContainsCaseInsensitive(const std::string &haystack, const char *needle) noexcept
{
    if (needle == nullptr || *needle == '\0')
    {
        return false;
    }
    const size_t nLen = std::strlen(needle);
    if (haystack.size() < nLen)
    {
        return false;
    }
    for (size_t i = 0u; i + nLen <= haystack.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0u; j < nLen; ++j)
        {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j])))
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            return true;
        }
    }
    return false;
}

bool HasExtension(const GSGlProcs &gl, uint32_t majorVer, const char *extName) noexcept
{
    if (extName == nullptr || *extName == '\0')
    {
        return false;
    }
    // GL 3.0+ Core Profile 下 glGetString(GL_EXTENSIONS) 返回 NULL 并报 GL_INVALID_ENUM，必须走 glGetStringi
    if (majorVer >= 3u && gl.GetStringi != nullptr)
    {
        GSGlInt numExt = 0;
        gl.GetIntegerv(gs_gl_const::kNumExtensions, &numExt);
        for (GSGlInt i = 0; i < numExt; ++i)
        {
            const char *e = reinterpret_cast<const char *>(
                gl.GetStringi(gs_gl_const::kExtensions, static_cast<GSGlUint>(i)));
            if (e != nullptr && std::strcmp(e, extName) == 0)
            {
                return true;
            }
        }
        return false;
    }
    // 兼容 Profile 回退：空格分隔精确 token 匹配
    const char *allExt = reinterpret_cast<const char *>(gl.GetString(gs_gl_const::kExtensions));
    if (allExt == nullptr)
    {
        return false;
    }
    const size_t targetLen = std::strlen(extName);
    const char *p = allExt;
    while (*p != '\0')
    {
        while (*p == ' ') ++p;
        const char *start = p;
        while (*p != '\0' && *p != ' ') ++p;
        if (static_cast<size_t>(p - start) == targetLen && std::memcmp(start, extName, targetLen) == 0)
        {
            return true;
        }
    }
    return false;
}
} // namespace

bool GSGlDevice::ProbeCapabilities() noexcept
{
    caps_ = GSGlCaps{};
    if (procs_.GetString == nullptr || procs_.GetIntegerv == nullptr || procs_.GetError == nullptr)
    {
        return false;
    }

    auto readStr = [&](GSGlEnum e) -> std::string {
        const char *s = reinterpret_cast<const char *>(procs_.GetString(e));
        return (s != nullptr) ? std::string(s) : std::string();
    };

    caps_.vendor = readStr(gs_gl_const::kVendor);
    caps_.renderer = readStr(gs_gl_const::kRenderer);
    caps_.versionString = readStr(gs_gl_const::kVersion);
    caps_.glslVersionString = readStr(gs_gl_const::kShadingLanguageVersion);

    // 1) 过滤软件光栅器（命中即判不可用，回退 CPU）
    const bool isSoftware =
        caps_.renderer.empty() ||
        ContainsCaseInsensitive(caps_.renderer, "GDI Generic") ||
        ContainsCaseInsensitive(caps_.renderer, "Microsoft Basic") ||
        ContainsCaseInsensitive(caps_.renderer, "llvmpipe") ||
        ContainsCaseInsensitive(caps_.renderer, "softpipe") ||
        ContainsCaseInsensitive(caps_.renderer, "SwiftShader");
    caps_.isHardwareRenderer = !isSoftware;

    // 2) 解析主/次版本号（glGetIntegerv 优先，失败回退 GL_VERSION 字符串）
    GSGlInt maj = 0;
    GSGlInt min = 0;
    procs_.GetIntegerv(gs_gl_const::kMajorVersion, &maj);
    procs_.GetIntegerv(gs_gl_const::kMinorVersion, &min);
    while (procs_.GetError() != gs_gl_const::kNoError) {}
    if (maj <= 0 && !caps_.versionString.empty())
    {
        std::sscanf(caps_.versionString.c_str(), "%d.%d", &maj, &min);
    }
    caps_.majorVersion = (maj > 0) ? static_cast<uint32_t>(maj) : 0u;
    caps_.minorVersion = (min >= 0) ? static_cast<uint32_t>(min) : 0u;

    // 3) 必需限额探测（至少 2 个片元采样器用于 t0+CLUT，纹理尺寸 >= 1024）
    GSGlInt maxTex = 0;
    GSGlInt maxTbo = 0;
    GSGlInt maxTexUnits = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxTextureSize, &maxTex);
    procs_.GetIntegerv(gs_gl_const::kMaxTextureBufferSize, &maxTbo);
    procs_.GetIntegerv(kGlMaxTextureImageUnits, &maxTexUnits);
    caps_.maxTextureSize = (maxTex > 0) ? static_cast<uint32_t>(maxTex) : 0u;
    caps_.maxTextureBufferSize = (maxTbo > 0) ? static_cast<uint32_t>(maxTbo) : 0u;
    caps_.maxTextureImageUnits = (maxTexUnits > 0) ? static_cast<uint32_t>(maxTexUnits) : 0u;

    caps_.hasSync = (procs_.FenceSync != nullptr &&
                     procs_.ClientWaitSync != nullptr &&
                     procs_.DeleteSync != nullptr);

    if (!caps_.SupportsGl33Baseline() || caps_.maxTextureImageUnits < 2u || caps_.maxTextureSize < 1024u)
    {
        return false;
    }

    // 4) 可选高版本能力（严禁假设 HD4400 具备 430 扩展，必须扩展+指针+限额三者同时满足）
    const uint32_t ver = caps_.PackedVersion();
    const bool imgExt = (ver >= 420u) || HasExtension(procs_, caps_.majorVersion, "GL_ARB_shader_image_load_store");
    if (imgExt && procs_.BindImageTexture != nullptr && procs_.MemoryBarrier != nullptr)
    {
        GSGlInt maxImg = 0;
        GSGlInt maxFragImg = 0;
        procs_.GetIntegerv(kGlMaxImageUnits, &maxImg);
        procs_.GetIntegerv(kGlMaxFragmentImageUniforms, &maxFragImg);
        while (procs_.GetError() != gs_gl_const::kNoError) {}
        caps_.maxImageUnits = (maxImg > 0) ? static_cast<uint32_t>(maxImg) : 0u;
        caps_.maxFragmentImageUnits = (maxFragImg > 0) ? static_cast<uint32_t>(maxFragImg) : 0u;
        caps_.hasImageLoadStore = (caps_.maxImageUnits >= 1u &&
                                   caps_.maxFragmentImageUnits >= 1u &&
                                   caps_.maxTextureBufferSize >= kMinVramTboTexels);
    }

    const bool bufStorageExt = (ver >= 440u) || HasExtension(procs_, caps_.majorVersion, "GL_ARB_buffer_storage");
    caps_.hasPersistentCoherentMap = bufStorageExt && (procs_.BufferStorage != nullptr);

    const bool texBarrierExt = (ver >= 450u) ||
                               HasExtension(procs_, caps_.majorVersion, "GL_ARB_texture_barrier") ||
                               HasExtension(procs_, caps_.majorVersion, "GL_NV_texture_barrier");
    caps_.hasTextureBarrier = texBarrierExt && (procs_.TextureBarrier != nullptr);

    const bool robustExt = (ver >= 450u) ||
                           HasExtension(procs_, caps_.majorVersion, "GL_ARB_robustness") ||
                           HasExtension(procs_, caps_.majorVersion, "GL_KHR_robustness");
    caps_.hasGraphicsResetStatus = robustExt && (procs_.GetGraphicsResetStatus != nullptr);
    return true;
}
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp ===
```cpp
// 落点：GSGlShaders::Initialize() 替换编译/链接段（支持 forceGlsl330 与 430 失败自动降级 330）
    const bool tryGlsl430 = !config.forceGlsl330 && device_->Caps().SupportsGlsl430();

    auto compileAndLink = [&](bool use430) -> bool {
        const std::string versionHeader = use430 ? "#version 430 core\n" : "#version 330 core\n";
        std::string vsSrc;
        std::string fsFboSrc;
        if (!config.shaderOverrideDir.empty() &&
            LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
            LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
        {
            if (device_->IsDebugEnabled())
            {
                std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                             config.shaderOverrideDir.c_str());
            }
        }
        else
        {
            vsSrc = versionHeader + kVertexShaderBody;
            fsFboSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        }

        const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, use430 ? "GSGlVS430" : "GSGlVS330");
        const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, use430 ? "GSGlFboFS430" : "GSGlFboFS330");
        if (vs == 0u || fsFbo == 0u)
        {
            if (vs != 0u) gl.DeleteShader(vs);
            if (fsFbo != 0u) gl.DeleteShader(fsFbo);
            return false;
        }

        fboProgram_ = LinkProgram(vs, fsFbo, use430 ? "GSGlFboProgram430" : "GSGlFboProgram330");
        gl.DeleteShader(fsFbo);
        if (fboProgram_ == 0u)
        {
            gl.DeleteShader(vs);
            return false;
        }

        usesGlsl430_ = use430;
        QueryUniformLocs(fboProgram_, fboLocs_);
        gl.UseProgram(fboProgram_);
        if (fboLocs_.uTex0 >= 0) gl.Uniform1i(fboLocs_.uTex0, 0);
        if (fboLocs_.uClutTex >= 0) gl.Uniform1i(fboLocs_.uClutTex, 1);

        // 仅显式请求 Image43 且 430 成功且完整探测到 imageLoadStore 时才编译 Image43 程序
        if (use430 && config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
        {
            std::string fsImgSrc;
            if (config.shaderOverrideDir.empty() ||
                !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
            {
                fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
            }
            const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
            if (fsImg != 0u)
            {
                imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
                gl.DeleteShader(fsImg);
                if (imageProgram_ != 0u)
                {
                    QueryUniformLocs(imageProgram_, imageLocs_);
                    gl.UseProgram(imageProgram_);
                    if (imageLocs_.uTex0 >= 0) gl.Uniform1i(imageLocs_.uTex0, 0);
                    if (imageLocs_.uClutTex >= 0) gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }

        gl.UseProgram(0u);
        gl.DeleteShader(vs);
        return true;
    };

    bool ok = false;
    if (tryGlsl430)
    {
        ok = compileAndLink(true);
        if (!ok && device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] GLSL 430 failed; downgrading to GLSL 330 core.\n");
        }
    }
    if (!ok)
    {
        ok = compileAndLink(false);
    }
    if (!ok)
    {
        Shutdown();
        return false;
    }
```

---

### d) FBO 深度附件与 host Z 同步时机

**裁决：需修正（RT/ZBP 4 槽框架与 `enableDepthTest=false` 默认值已正确；缺深度脏页追踪、槽复用前回写及 `enableDepthTest=false` 显式解绑）。**

- **已正确**：RT 按 `(fbp, fbw, psm)` 缓存；每 RT 最多保留 4 个 `GSGlDepthSlot`；`enableDepthTest` 默认 `false`；ZMSK 极性对齐 DX11 eval（`zmask == true` 为禁止写）。
- **同步时机**：`PullGpuPagesToHost`（CPU 回退绘制命中深度页 / `ReadVram` / `BeginTransfer(LocalToHost)` / 纹理重解释采样 Z 页）和 `PullAllGpuDirtyToHost`（`Sync` / `SnapshotVram` / 回放比对）必须先拉回脏深度槽；`Present()` 只读颜色附件，不拉回深度。`enableDepthTest == false` 时传 `optionalZbuf = nullptr`，解绑 `GL_DEPTH_ATTACHMENT` 并强制 `glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE);`。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 GSGlDepthSlot 结构体
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
    // 追踪 GPU 写入该深度槽的脏页与脏矩形，用于槽淘汰或 host 读回前按需回写
    GSGlPageSet zDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
};
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 BindRenderTargetForDraw / AttachDepthForZbp 并新增 ResolveDepthSlotToHost
namespace
{
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlNearest = 0x2600u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
} // namespace

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    SyncHostDirtyToRenderTarget(rt);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);

    // enableDepthTest==false 时传 nullptr：显式解绑深度附件，避免无效带宽消耗
    if (optionalZbuf == nullptr)
    {
        if (rt.activeDepthSlot != 0xFFFFFFFFu)
        {
            gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
            rt.activeDepthSlot = 0xFFFFFFFFu;
        }
        return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
    }

    if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
    {
        return false;
    }
    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();
    ++useTick_;

    // 1) 命中相同 (zbp, zpsm) 槽：仅重绑，零分配
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm)
        {
            slot.lastUsedTick = useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 找空槽或 LRU 淘汰槽
    uint32_t targetIdx = 0u;
    bool foundEmpty = false;
    uint64_t oldestTick = UINT64_MAX;
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetIdx = i;
            foundEmpty = true;
            break;
        }
        if (rt.depthSlots[i].lastUsedTick < oldestTick)
        {
            oldestTick = rt.depthSlots[i].lastUsedTick;
            targetIdx = i;
        }
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetIdx];
    if (!foundEmpty)
    {
        // 旧槽复用前，若有未回写深度脏页必须先同步回 host VRAM
        if (!slot.zDirtyPages.Empty())
        {
            ResolveDepthSlotToHost(rt, slot);
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, static_cast<GSGlInt>(kGlNearest));
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, static_cast<GSGlInt>(kGlNearest));
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = useTick_;
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetIdx;
    return true;
}

void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (slot.zDirtyPages.Empty() || slot.depthTex == 0u || hostVram_ == nullptr)
    {
        return;
    }
    if (slot.dirtyMaxX <= slot.dirtyMinX || slot.dirtyMaxY <= slot.dirtyMinY)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = slot.dirtyMinX;
    const uint32_t y0 = slot.dirtyMinY;
    const uint32_t w = std::min(rt.width, slot.dirtyMaxX) - x0;
    const uint32_t h = std::min(rt.height, slot.dirtyMaxY) - y0;
    if (w == 0u || h == 0u)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.PixelStorei(0x0D05u /* GL_PACK_ALIGNMENT */, 4);

    std::vector<float> depthBuf(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  kGlDepthComponent, gs_gl_const::kFloat, depthBuf.data());
    stats_.gpuToHostBytes += static_cast<uint64_t>(depthBuf.size() * sizeof(float));

    const double zMax = (slot.zpsm == GS_PSM_Z16 || slot.zpsm == GS_PSM_Z16S)
                            ? 65535.0
                            : ((slot.zpsm == GS_PSM_Z24) ? 16777215.0 : 4294967295.0);
    const uint32_t zBaseBlocks = slot.zbp * 32u;
    const uint32_t zBw = std::max<uint32_t>(1u, rt.key.fbw);
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const float zf = std::clamp(depthBuf[static_cast<size_t>(row) * w + col], 0.0f, 1.0f);
            const uint32_t zInt = static_cast<uint32_t>(std::llround(static_cast<double>(zf) * zMax));
            WriteGsVramPixel(hostVram_, vramSize_, slot.zpsm, zBaseBlocks, zBw, x0 + col, y0 + row, zInt);
        }
    }

    gpuNewer_.ClearBits(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
}
```

---

### e) PBO + Fence 双缓冲异步收割（只限显示路径，回放比对模式关闭）

**裁决：需修正。** 需补齐双槽轮换、0ns 非阻塞探测 + 首帧/默认阻塞兜底、`replayCompareMode` 强制同步隔离及设备丢失安全回退顺序（解绑 PBO/FBO → 删 `GLsync` → `MarkDeviceLost` → 粘性回退 `GSCpuBackend`）。

- **允许异步**：仅 `Present()` 显示矩形且 `config.enablePboReadback && !config.replayCompareMode`。
- **必须同步**：`Sync`、`ReadVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`PullGpuPagesToHost` 及回放比对模式（`PS2X_GL_REPLAY_COMPARE=1`）。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 实现 SubmitAsyncPresentReadback / TryHarvestPresentReadback
bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || !enablePboReadback_ || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t readW = std::min(width, rt.width);
    const uint32_t readH = std::min(height, rt.height);
    const uint32_t neededBytes = readW * readH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    if (slot.fence != nullptr)
    {
        // 避免覆写 GPU 正在 DMA 的 PBO：等待旧围栏并释放
        gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, 50000000ull);
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    if (slot.pbo == 0u)
    {
        gl.GenBuffers(1, &slot.pbo);
    }
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    if (slot.capacityBytes < neededBytes)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(0x0D05u /* GL_PACK_ALIGNMENT */, 4);
    gl.PixelStorei(0x0D02u /* GL_PACK_ROW_LENGTH */, 0);

    // data==nullptr 触发异步 DMA 写入当前 PIXEL_PACK_BUFFER
    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(readW), static_cast<GSGlSizei>(readH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

    slot.width = readW;
    slot.height = readH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    if (!slot.inFlight || device_->CheckAndHandleContextLoss())
    {
        if (slot.fence != nullptr)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        slot.inFlight = false;
        return false;
    }

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return true;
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
    // 优先收割较早提交的另一槽；首帧仅当前槽 inFlight 时退回读该槽
    uint32_t readIdx = presentWriteSlot_;
    if (!presentPbos_[readIdx].inFlight)
    {
        readIdx = presentWriteSlot_ ^ 1u;
        if (!presentPbos_[readIdx].inFlight)
        {
            return false;
        }
    }

    PresentPboSlot &slot = presentPbos_[readIdx];
    if (slot.fence == nullptr)
    {
        slot.inFlight = false;
        return false;
    }

    // 1) 先 0ns 非阻塞查询围栏；未就绪时按 allowBlockingWait 决定是否复用旧帧或限时阻塞 50ms
    GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
    if (waitRes == gs_gl_const::kTimeoutExpired)
    {
        if (!allowBlockingWait)
        {
            return false;
        }
        ++stats_.pboSyncWaits;
        waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, 50000000ull);
    }

    if (waitRes == gs_gl_const::kWaitFailed)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;
        device_->MarkDeviceLost("Present PBO ClientWaitSync failed");
        return false;
    }
    if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
    {
        return false;
    }

    // 2) 围栏已就绪：映射读回并释放围栏
    const uint32_t byteSize = slot.width * slot.height * 4u;
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteSize), gs_gl_const::kMapReadBit);
    if (mapped == nullptr)
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;
        device_->MarkDeviceLost("Present PBO MapBufferRange failed");
        return false;
    }

    outRgbaPixels.resize(byteSize);
    std::memcpy(outRgbaPixels.data(), mapped, byteSize);
    gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.DeleteSync(slot.fence);
    slot.fence = nullptr;
    slot.inFlight = false;

    outWidth = slot.width;
    outHeight = slot.height;
    stats_.gpuToHostBytes += byteSize;
    return true;
}
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
// 落点：GSGlHwBackend::Present() 显示读回分支（回放比对模式强制关闭 PBO 异步）
    const bool useAsyncPbo = config_.enablePboReadback && !config_.replayCompareMode;
    if (!useAsyncPbo)
    {
        // 回放比对模式或显式关闭 PBO：强制同步拉回全部 GPU 脏页到 host VRAM
        vram_.PullAllGpuDirtyToHost();
        return cpuFallback_.Present(request);
    }

    if (displayRt != nullptr)
    {
        vram_.SubmitAsyncPresentReadback(*displayRt, dispW, dispH);
        const bool mustBlock = !config_.pboNonBlocking || !hasLastPresentedFrame_;
        if (vram_.TryHarvestPresentReadback(mustBlock, lastPresentW_, lastPresentH_, lastPresentRgba_))
        {
            hasLastPresentedFrame_ = true;
        }
        if (device_.IsDeviceLost())
        {
            return cpuFallback_.Present(request);
        }
    }
```

---

### f) 纹理镜像增量脏页拷贝（避免每批整块 4MiB 拷贝）

**裁决：需修正。** 补齐：(1) TBO 8KiB 连续脏页合并 `glBufferSubData`；(2) 2D 纹理按 PSM 页高对齐的脏行带增量上传（默认 ON，env `PS2X_GL_INCREMENTAL_TEX_UPLOAD=0` 退回整张重传）；(3) Render-to-Texture 写后读屏障 / 隔离副本；(4) `TextureFlush()` 递增 `texFlushEpoch_`（严禁 no-op），`UpdateClut()` 仅刷 1KiB CLUT 槽与 `clutEpoch_`（不重解码 R8 索引纹理）。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 实现 OnTextureFlush / PushHostDirtyPagesToTbo / 增量行带与 RT 冲突解析
namespace
{
constexpr uint32_t kGsPageBytes = 8192u; // PS2 GS 每页 8 KiB，共 512 页 = 4 MiB
constexpr uint32_t kGsTotalPages = 512u;

inline uint32_t GsPageHeightForPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 32u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_T8:
        return 64u;
    case GS_PSM_T4:
        return 128u;
    default:
        return 32u;
    }
}
} // namespace

void GSGlVram::OnTextureFlush() noexcept
{
    // 红线：TEXFLUSH 绝不可当 no-op；递增纪元迫使后续绑定重新核对脏页与 RT 重叠
    ++texFlushEpoch_;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || vramBuf_ == 0u || hostVram_ == nullptr)
    {
        return;
    }

    const GSGlPageSet dirty = hostNewer_.Intersect(neededPages);
    if (dirty.Empty())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    uint32_t page = 0u;
    while (page < kGsTotalPages)
    {
        if (!dirty.Test(page))
        {
            ++page;
            continue;
        }
        // 合并连续 8KiB GSMem 脏页为单次 BufferSubData，避免每批 4MiB 整块拷贝
        const uint32_t runStart = page;
        while (page < kGsTotalPages && dirty.Test(page))
        {
            ++page;
        }
        const uint32_t byteOffset = runStart * kGsPageBytes;
        const uint32_t byteSize = (page - runStart) * kGsPageBytes;
        if (byteOffset + byteSize <= vramSize_)
        {
            gl.BufferSubData(gs_gl_const::kTextureBuffer,
                             static_cast<GSGlIntptr>(byteOffset),
                             static_cast<GSGlSizeiptr>(byteSize),
                             hostVram_ + byteOffset);
            stats_.hostToGpuBytes += byteSize;
        }
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
    hostNewer_.ClearBits(dirty);
}

bool GSGlVram::ComputeDirtyTextureRowBand(const GSTex0Reg &tex0,
                                          uint32_t texW,
                                          uint32_t texH,
                                          const GSGlPageSet &dirtyPages,
                                          uint32_t &outY0,
                                          uint32_t &outY1) const noexcept
{
    const uint32_t pageH = GsPageHeightForPsm(tex0.psm);
    bool anyDirty = false;
    uint32_t minY = texH;
    uint32_t maxY = 0u;

    for (uint32_t y = 0u; y < texH; y += pageH)
    {
        const uint32_t bandEnd = std::min(texH, y + pageH);
        const GSGlPageSet bandPages = ComputeGsPagesForRect(tex0.tbp0,
                                                            std::max<uint32_t>(1u, tex0.tbw),
                                                            tex0.psm,
                                                            0u, y, texW, bandEnd);
        if (bandPages.Intersects(dirtyPages))
        {
            anyDirty = true;
            minY = std::min(minY, y);
            maxY = std::max(maxY, bandEnd);
        }
    }
    if (!anyDirty)
    {
        return false;
    }
    outY0 = minY;
    outY1 = maxY;
    return true;
}

bool GSGlVram::SyncTextureHazardAndUploadDirect(const GSTex0Reg &tex0,
                                                const GSTexaReg &texa,
                                                uint32_t texW,
                                                uint32_t texH,
                                                const GSGlPageSet &texPages,
                                                const GSGlRenderTarget *currentlyBoundDrawRt,
                                                DirectTexEntry &entry,
                                                GSGlResolvedTexture &outResolved)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) Render-to-Texture 写后读检查
    for (auto &kv : rtCache_)
    {
        GSGlRenderTarget &rt = kv.second;
        if (!rt.rtDirtyPages.Intersects(texPages))
        {
            continue;
        }
        const bool exactRtMatch = (tex0.tbp0 == rt.key.fbp * 32u) &&
                                  (std::max<uint32_t>(1u, static_cast<uint32_t>(tex0.tbw)) == rt.key.fbw) &&
                                  (tex0.psm == rt.key.psm) &&
                                  (texW <= rt.width) && (texH <= rt.height);
        if (exactRtMatch)
        {
            outResolved.pathKind = GSGlTexPathKind::RenderTargetSample;
            outResolved.width = rt.width;
            outResolved.height = rt.height;
            if (&rt == currentlyBoundDrawRt)
            {
                // 严禁同一纹理同时绑读写：支持 TextureBarrier 则插屏障，否则拷贝到隔离副本
                if (device_->Caps().hasTextureBarrier)
                {
                    outResolved.unit0Tex = rt.colorTex;
                    outResolved.needsTextureBarrier = true;
                }
                else
                {
                    EnsureSelfSampleCopy(rt);
                    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
                    gl.BindTexture(gs_gl_const::kTexture2D, rt.selfSampleCopyTex);
                    gl.CopyTexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 0, 0,
                                         static_cast<GSGlSizei>(rt.width),
                                         static_cast<GSGlSizei>(rt.height));
                    outResolved.unit0Tex = rt.selfSampleCopyTex;
                }
            }
            else
            {
                outResolved.unit0Tex = rt.colorTex;
            }
            ++stats_.rtSampleBinds;
            return true;
        }
        // 跨 PSM 重解释或部分页重叠：仅拉回重叠页到 host VRAM
        PullGpuPagesToHost(texPages);
        ++stats_.reinterpretResolves;
        break;
    }

    // 2) 按脏页交集决定是否上传（仅脏页非空时上传对应行带；未脏且纪元最新则零上传）
    const GSGlPageSet dirtyPages = hostNewer_.Intersect(texPages);
    const bool firstCreate = (entry.tex == 0u || entry.width != texW || entry.height != texH);
    const bool needUpdate = firstCreate || !dirtyPages.Empty() || (entry.uploadedEpoch < texFlushEpoch_);

    if (needUpdate)
    {
        if (firstCreate)
        {
            if (entry.tex == 0u)
            {
                gl.GenTextures(1, &entry.tex);
            }
            DecodeDirectRectToRgba8(tex0, texa, texW, texH, scratchRgba_);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
            stats_.hostToGpuBytes += static_cast<uint64_t>(texW) * texH * 4u;
            ++stats_.directTexUploads;
        }
        else if (!dirtyPages.Empty())
        {
            uint32_t y0 = 0u;
            uint32_t y1 = texH;
            const bool useBand = enableIncrementalTexUpload_ &&
                                 ComputeDirtyTextureRowBand(tex0, texW, texH, dirtyPages, y0, y1) &&
                                 ((y1 - y0) * 4u <= texH * 3u);
            const uint32_t bandY0 = useBand ? y0 : 0u;
            const uint32_t bandH = useBand ? (y1 - y0) : texH;

            DecodeDirectSubRectToRgba8(tex0, texa, texW, bandY0, bandH, scratchRgba_);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(bandY0),
                             static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bandH),
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
            stats_.hostToGpuBytes += static_cast<uint64_t>(texW) * bandH * 4u;
            ++stats_.directTexUploads;
        }
        entry.uploadedEpoch = std::max(hostWriteEpoch_, texFlushEpoch_);
    }

    outResolved.pathKind = GSGlTexPathKind::DirectColor;
    outResolved.unit0Tex = entry.tex;
    outResolved.width = entry.width;
    outResolved.height = entry.height;
    return true;
}
```

---

### g) GL 上下文线程安全：独立隐藏窗口 HGLRC + 互斥 / 固定线程

**裁决：需修正（在 i3-4170 2C4T + HD4400 + raylib 5.5 下推荐“独立隐藏窗口 HGLRC + `mtx_` 互斥 + 离开作用域必释放”，而非专属工作线程；需补齐跨线程竞争检测与 `wglMakeCurrent` 失败粘性降级）。**

- **取舍理由**：i3-4170 仅 2C4T，专属 GL 线程会在高频 `Sync`/`ReadVram`/CPU 回退边界引入唤醒延迟与 UMA 缓存行抖动；隐藏窗口 HGLRC 在 EE 线程仅于 `FlushPendingLocked` 短暂绑定并在析构时解绑为 `NULL`，raylib 主线程仅每帧 `Present` 短暂绑定并恢复 raylib 自身上下文，每帧跨线程切换仅约 2 次。
- **锁序硬约束**：`mtx_` 必须在 `GSGlScopedMakeCurrent` 之前加锁、在其析构之后解锁；严禁持锁 `join` 外部线程。

=== FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h ===
```cpp
// 落点：ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h 在 GSGlConfig 末尾追加新增开关（均保持保守默认）
    // a) xyoffset 整像素截断开关（PS2X_GL_XYOFFSET_TRUNC=0|1），默认 false（精确 12.4 除 16）
    bool xyOffsetTruncateInt = false;

    // b) [待实测 / 默认 OFF] 允许 TRIANGLESTRIP / TRIANGLEFAN / SPRITE 展开为三角形
    //    env: PS2X_GL_ENABLE_EXPANDED_PRIMS=0|1
    bool enableExpandedPrims = false;

    // c) 强制走 GLSL 330 core 基线（PS2X_GL_FORCE_GLSL330=0|1），默认 false
    bool forceGlsl330 = false;

    // e) 回放逐像素比对模式（PS2X_GL_REPLAY_COMPARE=0|1），默认 false；开启时强制关闭 PBO 异步
    bool replayCompareMode = false;

    // f) 纹理脏页行带增量上传（PS2X_GL_INCREMENTAL_TEX_UPLOAD=0|1），默认 true；置 0 退回整张重传
    bool enableIncrementalTexUpload = true;

    // g) 允许持 mtx_ 下跨线程临时绑定独立隐藏窗口 HGLRC（PS2X_GL_ALLOW_CROSS_THREAD=0|1），默认 true
    bool allowCrossThreadContext = true;
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp 替换 MakeCurrentInternal / RestoreCurrentInternal
bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

    if (!IsReady() || hdc_ == nullptr || hglrc_ == nullptr)
    {
        return false;
    }

    const std::thread::id tid = std::this_thread::get_id();
    // 禁止跨线程或复用外部上下文时，强制校验归属线程
    if ((!allowCrossThreadContext_ || !ownsContext_) && tid != ownerThreadId_)
    {
        return false;
    }

    // 竞争保护：若另一线程仍持有本 HGLRC，说明违反锁序或泄漏，立即粘性标记设备丢失退回 CPU
    const uint32_t depth = currentBindDepth_.load(std::memory_order_acquire);
    if (depth > 0u && currentBoundThread_ != tid)
    {
        MarkDeviceLost("Cross-thread HGLRC contention detected");
        return false;
    }

#ifdef _WIN32
    HDC prevDc = ::wglGetCurrentDC();
    HGLRC prevRc = ::wglGetCurrentContext();
    outPrevDc = prevDc;
    outPrevRc = prevRc;

    if (prevRc == static_cast<HGLRC>(hglrc_) && prevDc == static_cast<HDC>(hdc_))
    {
        // 同线程重入（recursive_mutex 嵌套）：仅增深度，退出时不解绑
        currentBoundThread_ = tid;
        currentBindDepth_.fetch_add(1u, std::memory_order_acq_rel);
        outChanged = false;
        return true;
    }

    if (!::wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)))
    {
        MarkDeviceLost("wglMakeCurrent failed during scoped bind");
        return false;
    }

    currentBoundThread_ = tid;
    currentBindDepth_.fetch_add(1u, std::memory_order_acq_rel);
    outChanged = true;
    return true;
#else
    return false;
#endif
}

void GSGlDevice::RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept
{
    const uint32_t prevDepth = currentBindDepth_.fetch_sub(1u, std::memory_order_acq_rel);
    if (!changed)
    {
        return;
    }
    if (prevDepth <= 1u)
    {
        currentBoundThread_ = std::thread::id{};
    }

#ifdef _WIN32
    // EE 线程恢复为 NULL 释放 HGLRC；raylib 线程恢复 raylib 自身上下文
    if (!::wglMakeCurrent(static_cast<HDC>(prevDc), static_cast<HGLRC>(prevRc)))
    {
        ::wglMakeCurrent(nullptr, nullptr);
        MarkDeviceLost("wglMakeCurrent failed during scoped restore");
    }
#endif
}
```

#### 新增配置与 Env Kill-Switch 汇总

| `GSGlConfig` 字段 | 默认值 | 环境变量 | 作用 |
| :--- | :--- | :--- | :--- |
| `xyOffsetTruncateInt` | `false` | `PS2X_GL_XYOFFSET_TRUNC` | `1` 时按 `ofx >> 4` 整像素截断对齐 CPU |
| `enableExpandedPrims` | `false` | `PS2X_GL_ENABLE_EXPANDED_PRIMS` | 开启 strip / fan / sprite 三角形展开 |
| `forceGlsl330` | `false` | `PS2X_GL_FORCE_GLSL330` | 强制走 GLSL 330 core 基线，跳过 430 |
| `replayCompareMode` | `false` | `PS2X_GL_REPLAY_COMPARE` | 回放比对时强制关闭 PBO 异步、同步拉回 |
| `enableIncrementalTexUpload` | `true` | `PS2X_GL_INCREMENTAL_TEX_UPLOAD` | `0` 时关闭行带增量上传，退回整张重传 |
| `allowCrossThreadContext` | `true` | `PS2X_GL_ALLOW_CROSS_THREAD` | `0` 时禁止跨线程绑定，非创建线程回退 CPU |
WebChannel 会话已建立并关闭 (SID=2iW1nN...cFHQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_381e115ad69f1ca0 requestId=r_dba591216e827469 responseId=rc_96b513065132d3df
生成遥测: 出 15.6K tok · 解码 101.1 t/s (峰值 433) · 端到端 89.0 t/s · 首字 14.9s · 总 175.7s
