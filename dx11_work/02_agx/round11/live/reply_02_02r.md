生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善 GL 后端渲染管线与混合逻辑
[Agent 状态] 实现 Path C 渲染目标检查与回退
[Agent 状态] 配置 B5/B8 双源混合渲染逻辑
[Agent 状态] 同步 GL 状态与 Alpha 归一化处理
[Agent 状态] 执行增量 selfcheck 与性能验证
[思考] 从 `gs_gl_hw_backend.cpp` 继续为您详细展开后续分析
模型输出:
### 续接结论与 B6 `98304` 口径确认

- **B6 `98304` 换算与哨兵确认**：`98304` 是**像素数**而非字节数（`kTestW(256) × kTallH(384) = 98,304` 像素，对应 `393,216` 字节）。`CompareFrames` 仅在宽高为 0 或缓冲字节数不足 `h × stride × 4` 时返回哨兵 `0xFFFFFFFFu`；返回 `98304` 说明双端几何尺寸（`256×384`）与行 stride（CPU `640`，GL 紧矩形 `256`）均合法，但全部 `98,304` 像素均在 Alpha 通道失配（CPU `Present` 归一化为 `0xFF`，GL Path C PBO 直读 FBO 原始 `0x00`/`0x80`）。
- **B5/B8 `diff=2500` 根因**：`gs_gl_state.cpp:18` 将 `kGlOneMinusSrc1Alpha` 误写为 `0x88FAu`（`GL_ONE_MINUS_SRC1_COLOR`）而非 `0x88FBu`（`GL_ONE_MINUS_SRC1_ALPHA`），且 `gs_gl_shaders.cpp:256` 将 `outCol.rgb` 填入 `o_blendFactor.rgb`，导致 `srcAlpha` 精灵（`50×50 = 2500` 像素）的目标颜色被按 `1 - outCol.rgb` 混合成 `(87, 117, 87)` 而非 PS2 精确值 `(60, 140, 60)`。

---

### 1.4 补丁：`gs_gl_hw_backend.cpp`（完整替换 `GSGlHwBackend::Present`）

- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` — 完整替换 `GSGlHwBackend::Present`。
- **要点**：
  1. 双 CRT 叠加（`(request.pmode & 0x3ull) == 0x3ull`）直接走 Path B 由 `cpu_->Present` 按 `pmode.slbg`/`mmod`/`amod` 合成并归一化；
  2. Path C 改用只读 `vram_->FindRenderTarget(disp.source)`，若 RT 不存在或 `rt->width < disp.width || rt->height < disp.height`，不销毁重建未初始化 FBO，直接丢弃在途 PBO fence、拉回 `dispPages` 并回退 `cpu_->Present`；
  3. 单 CRT Path C 收割成功（`outW == disp.width && outH == disp.height`，紧矩形行步长 `outW * 4` 与 `CompareFrames` 的 `strideB = b.width` 对齐）后，对输出 `frame.pixels` 逐像素置 `A = 0xFF`，与 `gs_cpu_backend.cpp:4669-4673` 等价，且不改写 FBO/VRAM 内真实 PS2 Alpha。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlHwBackend::Present) ===
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);
    // 双 CRT 叠加（PMODE.EN1=1 且 EN2=1）涉及 SLBG/MMOD/AMOD 混合，统一交由 Path B 的 cpu_->Present 合成
    const bool dualCrtComposite = ((request.pmode & 0x3ull) == 0x3ull);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 双 CRT 叠加 / 关闭 PBO / 非 CT32|CT24 ->
    // 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_，由 cpu_ 产出完整画面
    if (hostDirtyInDisplay || dualCrtComposite || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：单 CRT 且显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        // B6：只读查找已有 RT；若不存在或 RT 宽高小于显示矩形，绝不调用 AcquireRenderTarget 销毁旧 RT
        // 并新建未初始化 FBO，而是直接退回 Path B 拉回显示区脏页并交由 cpu_->Present 产出。
        GSGlRenderTarget *rt = vram_->FindRenderTarget(disp.source);
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 阻塞模式（默认）：未收割时阻塞等待本帧槽；非阻塞 + 跨源切换按开关决定是否阻塞收割新源首帧
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height &&
            frame.pixels.size() == static_cast<size_t>(outW) * outH * 4u)
        {
            // B6：单 CRT 呈现路径对齐 GSCpuBackend::Present (gs_cpu_backend.cpp:4669-4673)：
            // CPU 侧 preserveAlpha=false + normalizePresentationAlpha 会将呈现帧全部像素 Alpha 置 0xFF。
            // 此处仅归一化 PresentationFrame 拷贝，FBO/VRAM 内真实 PS2 Alpha（供 ReadVram/后续混合）不受影响。
            for (size_t i = 3u; i < frame.pixels.size(); i += 4u)
            {
                frame.pixels[i] = 0xFFu;
            }
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp/usedPreferred，杜绝 B7 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }(); // 释放 mtx_ 后再触发录像/截图，且收敛全部出口

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

---

### 2. B5/B8 双源混合与 PS2 ABE 完整补丁

#### 2.1 PS2 ABE 公式与 GL 双源硬件语义对照
- PS2 整数混合公式：$C_{\text{out}} = ((A - B) \times C) \gg 7 + D$（有符号算术右移 7，饱和/回绕受 `COLCLAMP` 控制）；**目的 Alpha 不参与混合**，CT32 写回未缩放的 $A_s$（受 `fbmsk` 控制）。
- 双源硬件映射（`GL_ARB_blend_func_extended` / GL 3.3 Core）：
  - `layout(location = 0, index = 0) out vec4 o_color`：写未缩放 `(Cs.rgb, As / 255.0)`，配合 `glBlendFuncSeparate(..., GL_ONE, GL_ZERO)` 保留 CT32 目的 Alpha。
  - `layout(location = 0, index = 1) out vec4 o_blendFactor`：先将 `outCol.a` 还原为 8 位整数 `aByte = floor(outCol.a * 255.0 + 0.5)`，再按 `aByte * (1.0 / 128.0)` 定点缩放并广播到 `vec4(blendA)`，供 `GL_SRC1_ALPHA (0x8589)` 与 `GL_ONE_MINUS_SRC1_ALPHA (0x88FB)` 使用。
- **硬件 UNORM8 边界与保守回退规则**：
  - `FIX > 128`（`C == 2`）以及无纹理图元顶点 `As > 128`（`C == 0`）：倍率 `> 1.0`，`GL_CONSTANT_ALPHA` / `GL_SRC1_ALPHA` 会被硬件夹紧到 `1.0`，**强制回退 CPU 并计入 `cpuFallbackPrims`**。
  - 通用非 128 整除负差（如 `(-41 * 64) >> 7 = -21` vs GL 浮点就近舍入 `-20.5 -> -20`）及纹理内 `As > 128`：在 `GL_RGBA8` 固定管线混合单元上无法消除 ±1 LSB 差异，因此 **`PS2X_GL_DUAL_SRC_BLEND` 保持默认 `0`**（默认走 CPU 回退，opt-in 开启双源）。

#### 2.2 配置字段与环境变量落点（确认默认 `0`）
- **落点 1**：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`（`struct GSGlConfig` 内确认/保留）：
  ```cpp
  // [默认 OFF] env: PS2X_GL_DUAL_SRC_BLEND=1
  // 启用 GL 3.3 Core / GL_ARB_blend_func_extended 双源混合；默认 0 保持 CT32 写 Alpha 的 SrcAlpha* 回退 CPU。
  bool enableDualSourceBlend = false;
  ```
- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp`（`LoadGSGlConfigFromEnv()` 内确认/保留）：
  ```cpp
  if (const auto v = ReadEnvBool("PS2X_GL_DUAL_SRC_BLEND"); v.has_value())
  {
      cfg.enableDualSourceBlend = *v;
  }
  ```

#### 2.3 补丁：`gs_gl_shaders.h` & `gs_gl_shaders.cpp`（定点 `blendA` + 编译失败降级单源）
- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h` — `public:` 增加 `IsDualSourceActive()`，`private:` 增加 `bool dualSourceActive_ = false;`。
  ```cpp
  // public 区域新增：
  bool IsDualSourceActive() const noexcept { return dualSourceActive_; }
  // private 区域新增：
  bool dualSourceActive_ = false;
  ```
- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` — 完整替换 `kFragmentFboDualSrcMain`、`GSGlShaders::Initialize` 与 `GSGlShaders::Shutdown`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp (完整替换 kFragmentFboDualSrcMain) ===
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
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲（配合 GL_ONE / GL_ZERO 保留目的 Alpha）；
    // index=1 先还原 8 位整数 As 再乘 1/128，确保 As=0x40->0.5、As=0x80->1.0 精确无浮点漂移，
    // 四通道统一写入 blendA 供 GL_SRC1_ALPHA(0x8589) / GL_ONE_MINUS_SRC1_ALPHA(0x88FB) 消费。
    o_color = outCol;
    float aByte = clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0);
    float blendA = (u_miscFlags.w != 0u) ? clamp(aByte * (1.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(blendA, blendA, blendA, blendA);
}
)GLSL";
```

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp (完整替换 Initialize 与 Shutdown) ===
bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用或后续编译失败时保持 dualSourceActive_=false，由 EvaluateGlBatch 回退 CPU）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);
    dualSourceActive_ = false;
    std::fprintf(stderr, "[GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=%d dualSource=%d\n",
                 maxDualSrc, supportsDualSourceBlend_ ? 1 : 0);

    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    {
        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
        if (force330 != nullptr &&
            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
        {
            usesGlsl430_ = false;
        }
    }
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    bool usingOverride = false;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        usingOverride = true;
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    if (vs == 0u)
    {
        Shutdown();
        return false;
    }

    auto tryBuildFboProgram = [&](const std::string &fragSource, const char *fsLabel, const char *progLabel) -> GSGlUint
    {
        const GSGlUint fs = CompileShader(gs_gl_const::kFragmentShader, fragSource, fsLabel);
        if (fs == 0u)
        {
            return 0u;
        }
        const GSGlUint prog = LinkProgram(vs, fs, progLabel);
        gl.DeleteShader(fs);
        return prog;
    };

    if (usingOverride)
    {
        fboProgram_ = tryBuildFboProgram(fsFboSrc, "GSGlFboFS(Override)", "GSGlFboProgram(Override)");
        dualSourceActive_ = (fboProgram_ != 0u) && config.enableDualSourceBlend && supportsDualSourceBlend_;
    }
    else
    {
        const bool wantDualSrc = config.enableDualSourceBlend && supportsDualSourceBlend_;
        if (wantDualSrc)
        {
            const std::string dualFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboDualSrcMain;
            fboProgram_ = tryBuildFboProgram(dualFsSrc, "GSGlFboDualSrcFS", "GSGlFboDualSrcProgram");
            if (fboProgram_ != 0u)
            {
                dualSourceActive_ = true;
            }
            else if (device_->IsDebugEnabled())
            {
                std::fprintf(stderr,
                             "[GS-GL] Dual-source FS compile/link failed; falling back to single-source FBO shader.\n");
            }
        }
        // 双源未开启、不支持或编译失败：安全降级单源 FBO 着色器，不触发整后端 DeviceLost
        if (fboProgram_ == 0u)
        {
            const std::string singleFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
            fboProgram_ = tryBuildFboProgram(singleFsSrc, "GSGlFboFS", "GSGlFboProgram");
            dualSourceActive_ = false;
        }
    }

    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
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
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    dualSourceActive_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}
```

#### 2.4 补丁：`gs_gl_state.h`、`gs_gl_state.cpp` & `gs_gl_hw_backend.cpp`（修正 `0x88FB` + 完整 `EvaluateGlBatch` + `Submit` 透传）
- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` — 替换 `EvaluateGlBatch` 声明（增加默认参数 `bool dualSourceActive = false`）：
  ```cpp
  GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                                 const GSGlConfig &config,
                                 uint8_t activeClutSlot,
                                 uint64_t clutEpoch,
                                 uint64_t texCacheEpoch,
                                 bool dualSourceActive = false) noexcept;
  ```
- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` — 修正第 18 行常量并完整替换 `EvaluateGlBatch`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp (第 17-18 行常量修正) ===
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;         // GL_SRC1_ALPHA
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FBu; // GL_ONE_MINUS_SRC1_ALPHA（原 0x88FAu 误为 GL_ONE_MINUS_SRC1_COLOR）
```

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp (完整替换 EvaluateGlBatch) ===
GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch,
                               bool dualSourceActive) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    static const bool topoExpand = []() noexcept
    {
        const char *raw = std::getenv("PS2X_GL_TOPO_EXPAND");
        if (raw != nullptr && (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0))
            return false;
        return true;
    }();

    // 1) 图元类型与顶点数校验
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    const bool isStrip = (st.prim.type == GS_PRIM_TRISTRIP);
    const bool isFan = (st.prim.type == GS_PRIM_TRIFAN);
    if (!isTri && !(topoExpand && (isStrip || isFan || isSprite)))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (isSprite)
    {
        if (batch.vertexCount != 2u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (isStrip || isFan)
    {
        if (batch.vertexCount < 3u || batch.vertexCount > 4u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }

    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f);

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

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查（仓内 ZMSK 极性）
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
    if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查：严格以运行时实际就绪的 dualSourceActive 为准，防双源编译失败时误用 SRC1_ALPHA
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    const bool effectiveDualSrc = config.enableDualSourceBlend && dualSourceActive;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, effectiveDualSrc);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合仅在双源实际激活时走硬件，否则保序回退 CPU 保护目的 Alpha
    if (isSrcAlphaBlend && writesAlpha && !effectiveDualSrc)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    // 无纹理 SrcAlpha* 图元若任一顶点 As > 128（系数 > 1.0），与 FIX > 128 同口径回退 CPU
    if (isSrcAlphaBlend && !st.prim.tme)
    {
        for (uint32_t i = 0u; i < batch.vertexCount; ++i)
        {
            if (batch.vertices[i].a > 128u)
            {
                res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
                return res;
            }
        }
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

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = batch.vertexCount;
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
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

    // 9) 展开为三角形顶点
    uint32_t expIdx = 0u;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1;

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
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
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
    }
    res.expandedVertCount = expIdx;

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}
```

- **落点 3**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` — 完整替换 `GSGlHwBackend::Submit`（向 `EvaluateGlBatch` 透传 `shaders_->IsDualSourceActive()`）。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlHwBackend::Submit) ===
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_,
                                                shaders_->IsDualSourceActive());
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}
```

#### 2.5 `fallback=0` 与 B5/B8 精确回退计数判定口径
| 范围 | 预期路径 | `cpuFallbackPrims` 预期值 | 说明 |
| :--- | :--- | :---: | :--- |
| B6 `strip` + `tall` | 全硬件 FBO33 + Path C | **`0`** | 不允许任何 CPU 回退 |
| B5_B8 批 1 `bg` + 批 2 `fixBlend` | 全硬件 FBO33 | **`0`** | 不允许任何 CPU 回退 |
| B5_B8 批 3 `srcAlpha`（`As=0x40`） | `PS2X_GL_DUAL_SRC_BLEND=1` 且 `dualSourceActive=1` -> **硬件双源**；否则 -> **CPU 回退** | **`0`**（开双源） / **`+1`**（关双源或编译失败） | 仅硬件双源真正激活时走 GPU |
| B5_B8 批 4 `fixOver`（`FIX=0xC0 > 128`） | **强制 CPU 回退** | **`+1`** | 校验 `FIX > 128` 不得误走硬件 |
| **B5_B8 用例总计** | — | **`1`**（`PS2X_GL_DUAL_SRC_BLEND=1`） / **`2`**（默认 `0` 或降级） | 原断言 `diag.cpuFallbackPrims >= 1u` 两种模式均严格成立，不改弱 |

---

### 3. Selfcheck 最小增量、编译运行命令与预期日志

#### 3.1 `gl_b1_b8_selfcheck.cpp` 增量（仅修开关读取与同步卫生，不改断言/阈值）
- **落点**：`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` — 完整替换 `Test_B5_B8_BlendColorAndAlphaPreservation`。

```cpp
// === PATCH: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp (完整替换 Test_B5_B8_BlendColorAndAlphaPreservation) ===
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    // 尊重环境变量 PS2X_GL_DUAL_SRC_BLEND（默认 0 保守回退，设为 1 测硬件双源），不再硬编码覆写
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: SKIP (GL HW inactive)\n");
        return true;
    }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u);
    bg.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u);

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = MakeVertex(10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u);
    fixBlend.vertices[1] = MakeVertex(60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u);

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 而非翻倍为 0x7F/0x80
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = MakeVertex(70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u);
    srcAlpha.vertices[1] = MakeVertex(120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u);

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);

    gl.Sync(GSSyncReason::DebugReadback);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    // 保持原断言零修改：diff==0, alphaCheck==0x40, fixR==200, fallback>=1
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) && (diag.cpuFallbackPrims >= 1u);
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu dualSrc=%d -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu,
                 static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 cfg.enableDualSourceBlend ? 1 : 0,
                 ok ? "PASS" : "FAIL");
    return ok;
}
```

#### 3.2 编译运行命令（PowerShell）
```powershell
cmake --build build --config Release --target gl_b1_b8_selfcheck

# 组 1：默认保守口径（PS2X_GL_DUAL_SRC_BLEND=0）
$env:PS2X_GS_BACKEND = "gl"
$env:PS2X_GL_DUAL_SRC_BLEND = "0"
.\build\Release\gl_b1_b8_selfcheck.exe

# 组 2：双源混合 opt-in 实测（PS2X_GL_DUAL_SRC_BLEND=1）
$env:PS2X_GL_DUAL_SRC_BLEND = "1"
.\build\Release\gl_b1_b8_selfcheck.exe
```

#### 3.3 预期日志与真机待复测项（不预宣称 PASS）
- **组 1（`PS2X_GL_DUAL_SRC_BLEND=0`，待真机复测）**：
  ```text
  [GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1 dualSource=1
  [selfcheck_b1_b8] B6_FlatStrip4: diff=0 -> PASS
  [selfcheck_b1_b8] B5_B8_BlendAlpha: diff=0 dstAlpha=0x40 fixR=200 fallback=2 dualSrc=0 -> PASS
  ```
- **组 2（`PS2X_GL_DUAL_SRC_BLEND=1`，待真机复测）**：
  ```text
  [GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1 dualSource=1
  [selfcheck_b1_b8] B6_FlatStrip4: diff=0 -> PASS
  [selfcheck_b1_b8] B5_B8_BlendAlpha: diff=0 dstAlpha=0x40 fixR=200 fallback=1 dualSrc=1 -> PASS
  ```
- **待真机复测项**：
  1. B6：`diff` 是否从 `98304` 归 `0`（验证 Path C Alpha 归一化与 `FindRenderTarget` 只读查找生效）。
  2. B5_B8 组 1：`fallback=2`、`diff=0`、`dstAlpha=0x40`、`fixR=200`。
  3. B5_B8 组 2：确认修正 `0x88FB` 后 `FIRSTDIFF` 消失、`fallback=1`、`diff=0`；若仍出现 `FIRSTDIFF @(70,10) CPU=(3C,8C,3C,FF) GL=(3B,8C,3B,FF)`（仅 -1 LSB），即可归因为 HD4400 `GL_RGBA8` 固定管线截断并维持默认 `PS2X_GL_DUAL_SRC_BLEND=0`。
WebChannel 会话已建立并关闭 (SID=lokEaA...vSTQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_0fcb0fb906383387 requestId=r_13716eb404682db1 responseId=rc_6105067bc778dbe6
生成遥测: 出 11.6K tok · 解码 153.1 t/s (峰值 223) · 端到端 109.7 t/s · 首字 21.2s · 总 105.3s
