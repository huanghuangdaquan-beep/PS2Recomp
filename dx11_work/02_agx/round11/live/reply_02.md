生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 解决 GL 渲染尺寸偏差、双源混合量化以及 PBO 同步回读问题
[Agent 状态] 核对 B6 渲染目标高度与显示 stride 对齐
[Agent 状态] 实现双源混合路径下的定点数偏移量化修正
[Agent 状态] 完善 PBO 跨帧读回 Fence 同步处理
[Agent 状态] 更新 selfcheck 自测用例与断言阈值
[思考] 梳理代码库架构以生成对应的补丁方案
模型输出:
### 结论与定位裁决

1. **B6 FlatStrip4（`diff=98304`）**：
   - **`98304` 是像素数而非字节数**：`kTestW(256) × kTallH(384) = 98,304` 像素（对应 `393,216` 字节）。`CompareFrames` 仅在几何/缓冲不足时返回 `0xFFFFFFFFu`，返回 `98304` 说明两侧帧尺寸均为 `256×384`、行 stride 已对齐，但 **100% 像素（全部 98,304 像素）均存在差异**。
   - **直接根因（Alpha 归一化失配）**：`GSCpuBackend::Present`（`gs_cpu_backend.cpp:4669-4673`）在单 CRT 路径通过 `CopyFrameToHostRgba(..., preserveAlpha=false)` + `normalizePresentationAlpha` 将输出 `PresentationFrame` 的全部像素 Alpha 归一化为 `0xFF`。而 B6 中无 CPU 回退与绘制后 `WriteVram`，`GSGlHwBackend::Present`（`gs_gl_hw_backend.cpp:740-780`）走 **Path C（PBO 直读 FBO）**，`TryHarvestPresentReadback` 直接拷贝了 FBO 原始 `RGBA8`（背景 `A=0x00`，`strip`/`tall` 顶点 `A=0x80`），未做 `A=0xFF` 归一化，导致 `CompareFrames` 的 4 字节 `memcmp` 在全部 `256×384 = 98304` 像素上命中 Alpha 差异。
   - **连带 RT 高度/扩容隐患（同路径一并修齐）**：
     - `gs_gl_hw_backend.cpp:747-755`：Path C 调用 `AcquireRenderTarget(disp.source, disp.height)` 而非只读查找；若已有 RT 高度小于 `disp.height`，`AcquireRenderTarget` 会销毁旧 RT 并新建**未初始化**的 `colorTex`，绕过第 749 行 `rt->height < disp.height` 回退 Path B 的保护，导致 PBO 读到未初始化显存。
     - `gs_gl_vram.cpp:365-415`：`AcquireRenderTarget` 新建或扩容 `colorTex`（`TexImage2D(..., nullptr)`）时未将新 RT 覆盖页标入 `hostNewer_`，扩容后原非脏页区域不会被 `SyncHostDirtyToRenderTarget` 从 `hostVram_` 恢复。

2. **B5_B8（`diff=2500`, `fallback=1`）**：
   - **直接根因（双源混合枚举常量错位 1 位）**：`gs_gl_state.cpp:18` 将 `kGlOneMinusSrc1Alpha` 误写为 **`0x88FAu`**——在 OpenGL 规范（`GL_ARB_blend_func_extended` / GL 3.3 Core）中：
     - `0x88F9` = `GL_SRC1_COLOR`
     - **`0x88FA` = `GL_ONE_MINUS_SRC1_COLOR`**（误用！）
     - **`0x88FB` = `GL_ONE_MINUS_SRC1_ALPHA`**（正确值！）
     - `0x88FC` = `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS`
   - 同时 `gs_gl_shaders.cpp:256` 输出 `o_blendFactor = vec4(outCol.rgb, blendA)`，导致 `srcAlpha` 精灵（`50×50 = 2500` 像素，`Cs=(40,200,40), Cd=(80,80,80), As=0x40`）的实际混合因子变成了 `dstRgb = 1 - outCol.rgb`，算得 `(87, 117, 87)` 而非 PS2 整数精确值 `(60, 140, 60)`；而 `dstAlpha` 走 `GL_ONE / GL_ZERO` 保持 `0x40`、`fixBlend` 与 `fixOver` 均正确，因此恰好产生 `diff=2500`、`fallback=1`。
   - **安全与口径缺口（同路径一并修齐）**：
     - `gs_gl_shaders.cpp:324-350`：双源着色器若在特定驱动上编译/链接失败，当前会 `Shutdown()` 导致整个 GL 后端粘性丢失；应降级为单源 `kFragmentFboMain` 并置 `dualSourceActive_ = false`，由 `EvaluateGlBatch` 仅对 `SrcAlpha*` 写 Alpha 图元回退 CPU 并累加 `cpuFallbackPrims`。
     - `gs_gl_state.cpp:329-339`：`EvaluateGlBatch` 应依据运行时 `dualSourceActive`（`cfg_.enableDualSourceBlend && shaders_->IsDualSourceActive()`）而非仅看配置位；对无纹理 `SrcAlpha*` 图元若存在顶点 `a > 128`，因硬件 `GL_SRC1_ALPHA` 会夹紧至 `1.0`，应与 `FIX > 128` 同口径回退 CPU。
   - **保守默认裁决**：即使修复 `0x88FA -> 0x88FB` 后 B5_B8 的偶数差用例在理论上是精确整数（待真机复测确认），对于任意非 128 整除的负差 `(Cs - Cd) * As`（PS2 `>> 7` 向 $-\infty$ 截断 vs GL 硬件最近舍入/UNORM8 量化）及纹理 `As > 128`，GL 固定管线混合仍存在不可消除的 ±1 LSB 偏差，因此 **`PS2X_GL_DUAL_SRC_BLEND` 必须保持默认 `0`**。

---

### 1. B6 高度与 Present 口径逐项核对与最小增量补丁

#### 1.1 逐项核对（file:line）
| 检查项 | 代码落点 | 当前行为 | 一致性判定 |
| :--- | :--- | :--- | :--- |
| 输出帧尺寸解码 | `gs_gl_hw_backend.cpp:620-687` (`DecodeDisplayRegDims` / `ResolvePresentationRect`) | `display1` 解码得 `256×384`，`width = min(256, fbw*64)` | 与 CPU 一致 |
| 绘图 RT 分配高度 | `gs_gl_hw_backend.cpp:544` + `gs_gl_vram.cpp:359-415` | `minHeight = max(scissorY1+1, bbox.y1) = 384`，`AlignUp(384,32)=384` | 高度一致，但**新建/扩容 `colorTex` 未将 `rtPages` 标入 `hostNewer_`** |
| Viewport / Scissor | `gs_gl_hw_backend.cpp:640-646` | `Viewport(0,0,256,384)`、`Scissor(0,0,256,384)` | 与 FBO 一致 |
| PBO 行步长与像素数 | `gs_gl_vram.cpp:524-540` + `gl_b1_b8_selfcheck.cpp:75-85` | `PACK_ALIGNMENT=4`，紧矩形 `256×384×4 = 393216B`；`CompareFrames` 按 `strideA=640`（CPU `640×512` 宿主缓冲）、`strideB=256` 逐行比对 | 几何与 stride 一致 |
| Present Path C RT 获取 | `gs_gl_hw_backend.cpp:747-755` | 调用 `AcquireRenderTarget(disp.source, disp.height)` | **缺陷**：`existing.height < disp.height` 时会销毁旧 RT 并建未初始化 FBO，绕过 Path B 回退 |
| Present Alpha 归一化 | `gs_cpu_backend.cpp:4669-4673` vs `gs_gl_hw_backend.cpp:771-780` | CPU 将 `PresentationFrame` 全像素 `A` 置 `0xFF`；GL Path C 返回 FBO 原始 `A`（`0x00`/`0x80`） | **B6 `diff=98304` 直接根因** |

#### 1.2 补丁：`gs_gl_vram.h`（新增只读查找声明）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h` — `public:` 中 `AcquireRenderTarget` 下方插入。

```cpp
    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    // 只读查找已有渲染目标（Present Path C 专用，避免在显示高度大于现有 RT 时重建未初始化 FBO）
    GSGlRenderTarget *FindRenderTarget(const GSFrameReg &frame) noexcept;
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);
```

#### 1.3 补丁：`gs_gl_vram.cpp`（实现 `FindRenderTarget` + 修正 `AcquireRenderTarget` 新建/扩容脏页初始化）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` — 完整替换 `GSGlVram::AcquireRenderTarget` 并在其下方插入 `GSGlVram::FindRenderTarget`。

```cpp
GSGlRenderTarget *GSGlVram::AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return nullptr;
    }

    const uint32_t rtWidth = std::max(64u, std::max(1u, frame.fbw) * 64u);
    const uint32_t rtHeight = std::clamp(AlignUp(std::max(32u, minHeight), 32u), 32u, 1024u);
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
        // 高度扩容前先将已有脏页同步回 host，避免丢失此前 GPU 绘制内容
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

    // 新建/扩容的 colorTex 初始显存未定义，将整张 RT 覆盖页标入 hostNewer_，
    // 确保首次 BindRenderTargetForDraw 时由 SyncHostDirtyToRenderTarget 从 hostVram_ 完整初始化。
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    hostNewer_.UnionWith(rtPages);

    auto [insertedIt, ok] = rtCache_.emplace(key, rt);
    return ok ? &insertedIt->second : nullptr;
}

GSGlRenderTarget *GSGlVram::FindRenderTarget(const GSFrameReg &frame) noexcept
{
    const GSGlRtKey key{frame.fbp, std::max(1u, frame.fbw), frame.psm};
    auto it = rtCache_.find(key);
    if (it == rtCache_.end())
    {
        return nullptr;
    }
    it->second.lastUsedTick = ++useTick_;
    return &it->second;
}
```

#### 1.4 补丁：`gs_gl_hw_backend.cpp`（Path C 只读查 RT + Presentation Alpha 归一化对齐 CPU）
- **落点**：`ps2xRuntime/src/lib
WebChannel 会话已建立并关闭 (SID=gBKX5n...LbEA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_0fcb0fb906383387 requestId=r_7a9b73b1e8387552 responseId=rc_2c0c8248bed6f195
生成遥测: 出 2.8K tok · 解码 18.9 t/s (峰值 139) · 端到端 8.2 t/s · 首字 176.6s · 总 342.0s
