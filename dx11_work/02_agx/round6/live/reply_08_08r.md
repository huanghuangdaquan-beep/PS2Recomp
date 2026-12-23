生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补齐 GS 后端混合映射与性能验收逻辑
[Agent 状态] 完成 ABE 混合映射补丁实现
[思考] 续写 GPU ABE 混合函数级补丁
模型输出:
### 结论与补齐要点（续段 e + 全局遗漏核对）
- **段 e 关键修正（除 13 组映射、`fix > 0x80` 严格回退与双源 `o_blendAlpha` 外）**：
  1. **防单/双源错配**：`EvaluateGlBatch` 增加默认参数 `bool dualSourceActive = false`，由 `GSGlHwBackend::Submit` 传入 `shaders_->IsDualSourceActive()`；若双源 Shader 编译/链接失败则自动降级单源并将 `dualSourceActive_` 置 `false`，杜绝 `GL_SRC1_ALPHA` 与单源 Shader 错配导致黑屏或 `GL_INVALID_OPERATION`。
  2. **tcc=0 / tcc=1 与 `0x80 == 1.0` 口径**：`tme==0 || tcc==0` 取顶点 Alpha `v_color.a`；`tme==1 && tcc==1` 按 `TFX`（`MODULATE` 2x、`DECAL`、`HIGHLIGHT`、`HIGHLIGHT2`）合成纹理 Alpha 与顶点 Alpha；随后以 `255.0 / 128.0` 映射 `0x80 → 1.0`（单源写入 `o_color.a`，双源写入 `o_blendAlpha.a` 保留 `o_color.a` 原始未放大值）。
  3. **GL 4.3 / HD 4400 双源可用性**：`GL_ARB_blend_func_extended` 为 GL 3.3 Core 标准特性，HD 4400（GL 4.3，驱动 `20.19.15.4531`）硬件支持，但须同时满足 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS >= 1`、`PS2X_GL_GPU_ABE=1`、`PS2X_GL_DUAL_SRC_BLEND=1` 且双源 Shader 链接成功，默认关闭（0）。

## 1. 续完段 e) GPU ABE 混合完整函数级补丁

**落点 e-2（完整补齐）**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h`（替换 `EvaluateGlBatch` 与 `MapGsAlphaBlend` 声明）
```h
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe = false,
                                 bool useDualSource = false) noexcept;

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch,
                               bool dualSourceActive = false) noexcept;
```

**落点 e-3（完整函数体）**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp`（完整替换 `MapGsAlphaBlend` 及 `EvaluateGlBatch` 第 5 节）
```cpp
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // 开关 PS2X_GL_GPU_ABE=0（默认）：严格保持旧路径 5 组单源映射，旧路径零改动
    if (!enableExpandedGpuAbe)
    {
        const float fixLegacy = std::min(1.0f, static_cast<float>(alpha.fix) * (1.0f / 128.0f));
        if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha;
            m.dstRgb = kGlOneMinusSrcAlpha;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha;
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
            m.constAlpha = fixLegacy;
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
            m.constAlpha = fixLegacy;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 开关 PS2X_GL_GPU_ABE=1：完整 13 组精确硬件化映射 + fix>0x80 / Ad / 双倍项严格回退 CPU
    // 1) A == B 退化为纯 D（与 C 无关，不引入 Ad 或 >1.0 增益误差）
    if (alpha.a == alpha.b)
    {
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        if (alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::CopySrc;
            m.srcRgb = kGlOne;
            m.dstRgb = kGlZero;
            return m;
        }
        if (alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::KeepDst;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlOne;
            return m;
        }
        if (alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::ZeroOut;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlZero;
            return m;
        }
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 2) C == 1 (Ad)：GL DST_ALPHA 无 2x 倍率，必须回退 CPU
    if (alpha.c == 1u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 3) C == 2 (FIX) 且 fix > 0x80：PS2 表示 >1.0 增益，GL BlendColor 会截断到 1.0 -> 必须回退 CPU
    if (alpha.c == 2u && alpha.fix > 0x80u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 双源混合时用 GL_SRC1_ALPHA 读取 o_blendAlpha.a，避免 o_color.a 被 2x 放大污染 FBO
    const GSGlEnum srcA = useDualSource ? gs_gl_const::kSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? gs_gl_const::kOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;
    const float fixNorm = static_cast<float>(alpha.fix) * (1.0f / 128.0f);

    // 4) As 系列 (C == 0)
    if (alpha.c == 0u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            // (Cs - Cd) * As + Cd
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = invSrcA;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            // Cs * As + Cd
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            // Cd - Cs * As
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            // (Cd - Cs) * As + Cs = Cs * (1 - As) + Cd * As
            m.kind = GSGlAlphaKind::InvSrcAlphaBlend;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = invSrcA;
            m.dstRgb = srcA;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            // Cs * As
            m.kind = GSGlAlphaKind::MulSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
    }

    // 5) FIX 系列 (C == 2, fix <= 0x80)
    if (alpha.c == 2u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            // (Cs - Cd) * FIX + Cd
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
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            // Cs * FIX + Cd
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
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            // Cd - Cs * FIX
            m.kind = GSGlAlphaKind::ReverseSubFixAlpha;
            m.eqRgb = kGlFuncReverseSubtract;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            // (Cd - Cs) * FIX + Cs = Cs * (1 - FIX) + Cd * FIX
            m.kind = GSGlAlphaKind::InvFixAlphaBlend;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlOneMinusConstantAlpha;
            m.dstRgb = kGlConstantAlpha;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            // Cs * FIX
            m.kind = GSGlAlphaKind::MulFixAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
    }

    // 其余组合（含 (0,1,*,0)、(1,2,*,1)、(0,2,*,0) 等双倍项）GL 单次混合无法精确表达 -> 回退 CPU
    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

// 落点：gs_gl_state.cpp EvaluateGlBatch 第 5 节完整替换（位于 PABE/FBA 拒绝检查之后）
    // 5) Alpha 混合与 PABE/FBA 检查
    if (st.prim.abe && (st.pabe != 0u || ctx.fba != 0u))
    {
        // PABE 逐像素条件混合与 FBA 写 Alpha 置顶位均必须回退 CPU
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    if (st.prim.abe && config.forceCpuAbe)
    {
        // A/B 排障 kill-switch：PS2X_GL_ABE_FORCE_CPU=1 强制全部透明图元回退 CPU
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    // 仅当 Shader 实际链接了双源程序时才启用 SRC1_ALPHA，防止状态与 Shader 错配
    const bool useDualSrc = config.enableGpuAbe && config.enableDualSourceBlend && dualSourceActive;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableGpuAbe, useDualSrc);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
```

**落点 e-4**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h`（`GSGlShaders` 新增双源状态查询与成员）
```h
// 在 GSGlShaders public 区新增：
    bool IsDualSourceActive() const noexcept { return dualSourceActive_; }

// 在 GSGlShaders private 区新增：
    bool dualSourceActive_ = false;
```

**落点 e-5**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp`（新增 `kFragmentFboDualSrcMain`，确认 `ApplyTextureFunction` 的 `tcc=0/1` 口径，以及 `GSGlShaders::Initialize` 双源降级回退逻辑）
```glsl
// 落点：gs_gl_shaders.cpp 匿名命名空间内新增 kFragmentFboDualSrcMain
// 说明：ShadeGsFragment 内部对 tcc 的处理口径：
//   - tme == 0 或 tcc == 0：Alpha 取顶点色 v_color.a（0x80 == 1.0）
//   - tme == 1 && tcc == 1：按 TFX 合成纹理 Alpha（CT32/TEXA/CLUT）与顶点 Alpha：
//       TFX_MODULATE(0): clamp(tex.a * v.a * (255.0/128.0), 0.0, 1.0)
//       TFX_DECAL(1):    tex.a
//       TFX_HIGHLIGHT(2):  clamp(v.a + tex.a, 0.0, 1.0)
//       TFX_HIGHLIGHT2(3): tex.a
//   双源模式下 u_miscFlags.w (alphaScale2x) 为 0，ShadeGsFragment 输出未放大原始 Alpha；
//   由本入口将 2x 混合系数单独写入 o_blendAlpha.a（location=0, index=1），不污染 FBO Alpha。
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendAlpha;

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
    // PS2 0x80 对应混合系数 1.0；截断保护仅用于 <=0x80 合法区间
    float scaledA = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    o_color = outCol;
    o_blendAlpha = vec4(0.0, 0.0, 0.0, scaledA);
}
)GLSL";
```

```cpp
// 落点：gs_gl_shaders.cpp GSGlShaders::Initialize 中编译链接 FBO 程序段完整替换
    dualSourceActive_ = false;
    const bool wantDualSrc =
        config.enableGpuAbe && config.enableDualSourceBlend && device.Caps().hasDualSourceBlend;

    if (wantDualSrc)
    {
        const std::string fsDualSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboDualSrcMain;
        fboProgram_ = CompileAndLinkProgram(gl, vsSrc, fsDualSrc, "FBO-DualSrc", config.enableDiagnostics);
        if (fboProgram_ != 0u)
        {
            dualSourceActive_ = true;
        }
        else if (config.enableDiagnostics)
        {
            std::fprintf(stderr,
                         "[GS-GL] Dual-source blend shader failed to link; falling back to single-source FBO shader.\n");
        }
    }

    if (fboProgram_ == 0u)
    {
        const std::string fsSingleSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        fboProgram_ = CompileAndLinkProgram(gl, vsSrc, fsSingleSrc, "FBO-SingleSrc", config.enableDiagnostics);
        if (fboProgram_ == 0u)
        {
            Shutdown();
            return false;
        }
    }
```

**落点 e-6**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（`Submit` 传入 `shaders_->IsDualSourceActive()`，`FlushPendingLocked` 更新 `u.alphaScale2x`）
```cpp
// 1) GSGlHwBackend::Submit 中替换 EvaluateGlBatch 调用：
    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_,
                                                shaders_->IsDualSourceActive());

// 2) GSGlHwBackend::FlushPendingLocked 中替换 u.alphaScale2x 赋值：
    const bool usesSrcAlphaFactor =
        (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::InvSrcAlphaBlend ||
         pending_->blend.kind == GSGlAlphaKind::MulSrcAlpha);
    // 仅单源混合且使用 As 因子时需在 ShadeGsFragment 中 2x 放大 Alpha；
    // 双源混合由 o_blendAlpha.a 独立承载 2x，避免污染 CT32 FBO Alpha 通道
    u.alphaScale2x = (usesSrcAlphaFactor && !shaders_->IsDualSourceActive()) ? 1u : 0u;
```

## 2. 段 e) 验收、回退、风险与五段依赖收尾

### 最小验收用例（逐像素对比 `GSCpuBackend` 与 `GSGlHwBackend`）
1. **扩展映射正确性（`PS2X_GL_GPU_ABE=1`）**：在 `CT32` 离屏目标上分别提交 `(1,0,0,0)` 反向插值、`(2,0,2,1)` 固定减法、`(0,2,0,2)` 预乘与 `A==B`（`D=0/1/2`）图元，通过 `ReadVram` 逐像素比对 CPU 后端，RGB 误差 $\le 1$ LSB。
2. **`fix > 0x80` 严格回退**：提交 `(0,2,2,1)` 且 `FIX=0xFF`，断言 `diag_.rejectCounts[UnsupportedAlphaBlend]` 递增且走 CPU 回退产出精确 2x 过曝饱和值；提交 `C=1 (Ad)`、双倍项 `(0,1,0,0)`、`PABE=1`、`FBA=1` 同样断言递增并回退 CPU。
3. **`tcc=0` vs `tcc=1` 与边界 `0x00 / 0x80`**：
   - `tme=0` 或 `tcc=0`：顶点 `As=0x00` 产出严格等于底色 `Cd`；`As=0x80` 产出严格等于源色 `Cs`。
   - `tme=1, tcc=1, tfx=DECAL`：纹理 `As=0x40` 与底色 `(200,0,0)` 混合 `(0,1,0,1)` 产出 `(100,100,0)`（$\pm 1$ LSB）。
4. **双源混合 Alpha 零污染（`PS2X_GL_GPU_ABE=1 PS2X_GL_DUAL_SRC_BLEND=1`）**：提交 `As=0x40` 的半透图元，验证 RGB 按 `0.5` 混合的同时，`ReadVram` 读回的 FBO Alpha 仍为 `0x40`（单源模式会变为 `0x80`）。
5. **Kill-switch 对照**：`PS2X_GL_GPU_ABE=0` 时保持原 5 组旧路径零变化；`PS2X_GL_ABE_FORCE_CPU=1` 时全部 `abe=1` 走 CPU，`ReadVram` 差异为 0。

### GL 4.6 vs GL 4.3（HD 4400 驱动 `20.19.15.4531`）驱动观察点
- **GL 4.6 驱动**：`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS >= 1`，`layout(location = 0, index = 1)` 在 GLSL 430/460 下直接链接通过，`glBlendFuncSeparate(GL_SRC1_ALPHA, ...)` 无 GL 错误。
- **GL 4.3 / HD 4400 驱动（`20.19.15.4531`）**：核心支持 `GL_ARB_blend_func_extended`；若因降级到 `PS2X_GL_FORCE_GL33=1`（GLSL 330）或特定驱动分支导致双源着色器编译失败，`GSGlShaders::Initialize` 必须打印诊断日志并自动退回 `kFragmentFboMain`（单源），不触发整卡降级 CPU。

### 回退判据与风险
- **回退判据**：`PS2X_GL_GPU_ABE=0`（默认旧路径）；`PS2X_GL_ABE_FORCE_CPU=1`（全透明回退 CPU）；任意 `C==1`、`fix>0x80`、双倍项、`PABE/FBA`、`UnsupportedAlphaBlend` 均先排空前序批、拉回重叠目标页再走 `cpu_->Submit`。
- **风险**：
  1. **纹理内部 `As > 0x80` 截断色偏**：当 `tme=1 && tcc=1` 时 CPU 准入阶段无法预扫纹理像素，硬件 `clamp(a * 255/128, 0, 1)` 会把 `0x81..0xFF` 截断到 `1.0`；可用 `PS2X_GL_ABE_FORCE_CPU=1` 快速定位。
  2. **单源模式下游 `Ad` 读取偏差**：关闭双源时单源 2x 放大后的 Alpha 写回 FBO，若后续同帧出现 `C=1 (Ad)` 回退 CPU 读回 FBO Alpha，会出现 Alpha 偏大 2 倍的色偏，开启 `PS2X_GL_DUAL_SRC_BLEND=1` 可根治。
  3. **透明图元与深度写入交互**：半透图元在 `PS2X_GL_FBO_DEPTH=1` 且 `zmask=1, ztst=ALWAYS` 下会改写深度槽，若紧接 CPU 回退深度测试图元，必须依赖段 a 的 `PullGpuPagesToHost` 在回退前将 Z 拉回，否则会产生遮挡错误。

### 五段依赖关系收尾

| 补丁段 | 依赖前置 | 共享状态边界 | 推荐上线次序 |
| :--- | :--- | :--- | :---: |
| **d) 隐藏窗口 HGLRC + 互斥** | 无 | `GSGlHwBackend::mtx_` → `GSGlDevice::contextMtx_` 单向锁序 | 1 |
| **c) 非阻塞 PBO 双槽流水** | d | `presentPbos_` fence 与 `lastValidPresentFrame` 缓存 | 2 |
| **b) 纹理增量上传** | d | `pageWriteEpoch_[512]` 与独立 `texFlushEpoch_`（不清 `hostNewer_`） | 3 |
| **e) GPU ABE 混合** | d | `dualSourceActive_` 贯通 `Shaders → EvaluateGlBatch → State` | 4 |
| **a) FBO 深度附件 / host Z** | d（弱关联 b/c） | `gpuDepthNewer_` 与颜色 `gpuNewer_` 分离；回读 Z 同步推进 `pageWriteEpoch_` | 5 |

## 3. 公共配置项与段 a–d 遗漏核对补齐

经逐项核对，公共配置项（`gs_gl_config.h` / `gs_gl_config.cpp`）中五段开关（`PS2X_GL_FBO_DEPTH`、`PS2X_GL_TEX_INCREMENTAL`、`PS2X_GL_PBO_NONBLOCKING`、`PS2X_GL_HIDDEN_RC`、`PS2X_GL_GPU_ABE`）及辅助开关均已定义、默认 `false`、读取落点完整；仅以下 3 处跨段衔接点需确保同步落地：

1. **段 a + 段 b 衔接（`gs_gl_vram.cpp` `ResolveRenderTargetToHost`）**：在 `++hostWriteEpoch_;` 之后、`rt.rtDirtyPages.Clear();` **之前**，补充推进 `pageWriteEpoch_`，确保颜色 RT 回写 host 后纹理增量缓存能感知变化：
```cpp
// 落点：gs_gl_vram.cpp ResolveRenderTargetToHost 中 `++hostWriteEpoch_;` 之后、`rt.rtDirtyPages.Clear();` 之前
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (rt.rtDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
```
2. **段 a 在 `DestroyRenderTarget` / `AcquireRenderTarget` / `EvictOldestRenderTargetIfNeeded` 的收尾**：在 `AcquireRenderTarget` 扩容销毁旧 RT 与 `EvictOldestRenderTargetIfNeeded` 淘汰最旧 RT 前，调用 `ResolveAllDirtyDepthSlotsForRt(rt);`；在 `DestroyRenderTarget` 删除 `depthTex` 前，若 `device_ && device_->IsReady()` 先 `gl.BindFramebuffer(kFramebuffer, 0u)`，设备丢失时仅清主机句柄不发 GL 调用。
3. **段 c + 段 d 在 `GSGlHwBackend::Reset()` / `~GSGlHwBackend()` 的收尾**：`clut_->Reset()` 清空 `lastValidPresentFrame` 防止跨 Reset 复用旧帧；`GSGlDevice::Shutdown()` 进入 `CleanupPlatformHandles()` 时已通过 `contextMtx_` 与 `windowCreatorOsTid_` 去重释放并解除当前线程绑定，且全程不持锁 `join()` 任何外部线程。
WebChannel 会话已建立并关闭 (SID=6Ml1ib...OmUg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_4f7c233525e5dde1 requestId=r_831b6a57b13d3e92 responseId=rc_2cd361345da6aafe
生成遥测: 出 5.9K tok · 解码 138.1 t/s (峰值 176) · 端到端 91.7 t/s · 首字 16.7s · 总 64.8s
