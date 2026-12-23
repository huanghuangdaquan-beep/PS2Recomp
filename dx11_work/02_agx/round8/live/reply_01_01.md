生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 修复 OpenGL 硬件渲染后端的同步与状态逻辑
[Agent 状态] 排查 PBO 围栏同步与双槽轮转生命周期
[思考] 审阅您提供的 OpenGL 后端源代码修复方案
模型输出:
### 一、总览结论与定位裁决

对 `ps2xRuntime/src/lib/gs/glhw/` 全部 12 份源码与 4 份自检日志逐行核查，共定位 **8 类、15 处可严格验证的正确性 Bug**（其中 **6 处 P0 数据损坏/崩溃级**，**9 处 P1 边界/同步/状态失真级**）。现有自检全部 PASS 的根本原因在于：用例均为 `fbp=0`、均匀单色纹理、`IIP=1`、无跨帧切 FBP/尺寸、未触发 `OnDeviceLostLocked` 栈上恢复、且 `C_ABE` 走了 CPU 回退，恰好绕过了所有高危路径。

| 序号 | 排查面 | 级别 | 落点（file:line） | 失败点 / 裁决 |
|---|---|---|---|---|
| **B1** | 纹理/CLUT swizzle | **P0** | `gs_gl_vram.cpp:526-600`, `gs_gl_vram.cpp:612-691`, `gs_gl_hw_backend.cpp:40-90` | 纹理 Direct/Paletted 解码与 CLUT 解码仍走线性偏移未走 `GSMem` swizzle；`Encode/DecodeHostVramRect` 向 `GSMem` 传了页单位 `fbp` 缺 `×32u`（非零 FBP 必写错地址）；CSM1 CLUT 误用 `texclut.cbw` 且缺 8-entry 块交换。 |
| **B2** | 纹理缓存失效与路径 | **P0** | `gs_gl_vram.cpp:328-460`, `gs_gl_vram.cpp:519-595`, `gs_gl_shaders.cpp:108-145` | `SyncHostDirtyToRenderTarget` / `PushHostDirtyPagesToTbo` 清除了 `hostNewer_` 且 `ResolveRenderTargetToHost` 不设 `hostNewer_`，导致缓存纹理永久陈旧；Path 4 Reinterpret 命中 Paletted 未设 `pathKind=Paletted`（输出纯红）；Path 3 `exactRtMatch` 未校验纹理尺寸；T4 `csa!=0` 未加偏移。 |
| **B3** | FBO/脏页覆盖与前置 Pull | **P0** | `gs_gl_vram.cpp:239-256`, `gs_gl_vram.cpp:519-534`, `gs_gl_hw_backend.cpp:225-248,315-355` | `SyncHostDirtyToRenderTarget` 只要 RT 有 1 页 host 脏就整张 `TexSubImage2D` 覆写 RT，抹掉尚未回拷的 GPU 脏像素；`MarkHostDirtyPages` 未从 `rt.rtDirtyPages` 减页导致后续 Resolve 用旧 RT 覆写新 Host 数据；`UploadImage` 未先 Pull 冲突 GPU 页；`Submit` 回退 CPU 未 Pull 采样纹理 GPU 脏页。 |
| **B4** | 线程/上下文 UAF | **P0** | `gs_gl_device.h:227-244`, `gs_gl_device.cpp:262-277`, `gs_gl_hw_backend.cpp:404-495` 等 12 处 | `GSGlScopedMakeCurrent guard(*ctx_)` 存活期间调用 `OnDeviceLostLocked()` 执行 `ctx_.reset()` 释放 `GSGlDevice`，退出作用域时析构函数解引用已释放的 `device_->RestoreCurrentInternal(...)` 造成堆 UAF。 |
| **B5** | 混合/ABE Alpha 失真 | **P0** | `gs_gl_shaders.cpp:208-212`, `gs_gl_state.cpp:130-191` | `alphaScale2x` 将 `shaded.a` 乘 `255/128` 后经 `srcAlpha=GL_ONE` 写入 FBO，CT32 目的 Alpha 被翻倍破坏；`alpha.fix > 128` 静默 clamp 到 `1.0` 未回退 CPU；`C_ABE`（`alpha=0x88`, `As=200>128`）在 RGBA8 固定点 FBO 无法表达 `>1.0` 混合因子，应维持回退。 |
| **B6** | 裁剪/拓扑/xyoffset | **P1** | `gs_gl_state.cpp:320-450`, `gs_gl_hw_backend.cpp:401,599-620` | 4 顶点 Strip/Fan `IIP=0` 首片三角形 Provoking Vertex 错用 `v3`（应为 `v2`）；Sprite `FST=0` 的 `tr/bl` 混用 `v0.q` 与 `v1.s/t`；`scissorY1` 哨兵值（如 2047）强撑 RT 至 1024px；绘制超 `fbw*64` 或 `1024` 未拒；`Present` 忽略 `dispfb` 的 `DBX/DBY`。 |
| **B7** | PBO/fence 生命周期 | **P1** | `gs_gl_vram.cpp:462-515`, `gs_gl_hw_backend.cpp:640-750` | `SubmitAsyncPresentReadback` 复用仍在途槽时直接 `DeleteSync` 覆写未等待；`TryHarvestPresentReadback` 失败/超时泄漏 `fence` 且不清 `inFlight`；`PresentPboSlot` 未记录 `sourceFbp`，跨 FBP 或切 Path A/B 后收割错帧；设备丢失后 `GetDiagnosticsSnapshot` 丢零。 |
| **B8** | GL 状态缓存失效 | **P1** | `gs_gl_state.cpp:496-575`, `gs_gl_hw_backend.cpp:495-525` | `SetBlend` / `SetScissor` 首次以禁用态调用后即置 `blendValid_=true` / `scissorValid_=true`，随后首次启用 `FixAlphaBlend(constAlpha=1.0)` 会跳过 `glBlendColor`（GL 默认 `0.0`）；`enableDepthTest=1` 时缺显式状态设置；`adoptedExistingContext` 切回时未失效状态/uniform 缓存。 |

### 二、逐排查面详细分析（8 面全覆盖）

#### 1. PBO/fence 同步与双槽生命周期
- **落点**：`gs_gl_vram.h:229-238`、`gs_gl_vram.cpp:462-560`、`gs_gl_hw_backend.cpp:640-755,955-967`
- **触发条件**：
  1. 开启 `PS2X_GL_PBO_NONBLOCK=1` 连续提交多帧，或 GPU 繁忙导致 2 帧前槽位仍在途；
  2. `ClientWaitSync` 超时 / `MapBufferRange` 返回空；
  3. 双缓冲游戏在 `fbp=0` 与 `fbp=0x70` 间切换，或某帧走了 Path A/B（CPU Present）后下一帧回到 Path C；
  4. 运行期设备丢失后查询 `GetDiagnosticsSnapshot()`。
- **错误机理**：
  - `SubmitAsyncPresentReadback` 对 `presentPbos_[presentWriteSlot_]` 若 `slot.inFlight` 为真，未等待旧 DMA 完成也未 orphan buffer，直接 `DeleteSync` 后发新 `glReadPixels`，形成 GPU 写写数据竞争。
  - `TryHarvestPresentReadback` 内 `harvestSlot` 超时或映射失败直接 `return false`，未删 `slot.fence`、未清 `slot.inFlight`，且 `kWaitFailed` 未触发 `MarkDeviceLost`。
  - `PresentPboSlot` 不保存 `sourceFbp`；当 Path A/B 执行后旧 PBO 仍在 `inFlight`，后续回到 Path C 会把旧帧当当前帧收割并贴上新 `disp.source.fbp`。
  - `OnDeviceLostLocked` 执行 `vram_.reset()` 后，`GetDiagnosticsSnapshot()` 读不到 `vram_->Stats()`，PBO/传输计数归零。
- **验证用例**：`Test_Gl_PboLifecycleAndFbpSwitch`（连跑 4 帧含 FBP 切换 `0 -> 0x20 -> 0`、中间插入一帧 `WriteVram` 触发 Path B、再切回 Path C，对比阻塞/非阻塞两种模式像素与 `sourceFbp` 一致性）。

#### 2. 纹理/CLUT 上传与格式/swizzle
- **落点**：`gs_gl_vram.cpp:63-91,328-460,526-691`、`gs_gl_hw_backend.cpp:40-90`、`gs_gl_shaders.cpp:108-145`
- **触发条件**：
  1. 任意非均匀纹理经 `UploadImage`/`WriteVram` 上传后采样（CT32/CT24/CT16/CT16S/T8/T4/T8H/T4HL/T4HH）；
  2. `fbp != 0` 的 RT 执行 `ResolveRenderTargetToHost` 或 `SyncHostDirtyToRenderTarget`；
  3. T8/T4 调色板纹理（尤其 CSM1 256 项或 T4 `csa != 0`）；
  4. 纹理页先被 RT 同步或 GPU 渲染后重新采样（缓存命中跳过重传），或 Reinterpret 命中 Paletted 纹理，或 RT 采样时 `texW != rt->width`。
- **错误机理**：
  - `DecodeDirectRectToRgba8` / `DecodePalettedRectToR8` / `DecodeFromHostVram` 均用线性地址计算，未走 `GSMem` 8×8 块 swizzle LUT；
  - `EncodeRgba8RectToHostVram` / `DecodeHostVramRectToRgba8` 将页单位 `rt.key.fbp` 直传块单位接口 `GSMem::WriteCT32/ReadCT32`，`fbp=1` 写到字节 256 而非 8192；
  - `ResolveAndBindTexture` 以 `hostNewer_.Intersects(texPages)` 判定重传，但 `hostNewer_` 会在 RT 同步时被 `Subtract`，且 `ResolveRenderTargetToHost` 不设 `hostNewer_`，导致纹理缓存永久陈旧；
  - Path 4 Reinterpret 命中 Paletted 时 `outResolved.pathKind` 保持 `Reinterpret(3)`，着色器 `u_texFlags.z == 1u` 为假跳过 CLUT 查找；
  - Path 3 `exactRtMatch` 未校验 `texW == rt->width && texH == rt->height`，FST=1 归一化尺寸与 `textureSize(u_tex0,0)` 错配；
  - T4 `csa != 0` 时 CLUT 存在 `csa*16`，着色器从 0 采样。
- **验证用例**：`Test_Gl_SwizzleTexClutAndNonZeroFbp`（棋盘格 CT32/CT16/T8-CSM1/T4-CSA=2 经 `UploadImage` 上传 + `fbp=32` 非零基址绘制 + RTT 后改写同址纹理重采样，逐像素比对 `GSCpuBackend`，要求 `diff=0`）。

#### 3. FBO/深度
- **落点**：`gs_gl_vram.cpp:250-325,519-534`、`gs_gl_hw_backend.cpp:401-416,506-515,798-835`
- **触发条件**：
  1. 同一 RT 先 GPU 绘制 A 区域，再 Host 写 B 区域，再 GPU 绘制 C 区域；
  2. `BindRenderTargetForDraw` 中 FBO 完整性失败；
  3. 开启 `PS2X_GL_ENABLE_DEPTH=1` 且经过 `ClearFramebuffer` 后绘制。
- **错误机理**：
  - `SyncHostDirtyToRenderTarget` 对整张 RT 执行 `TexSubImage2D`，覆盖尚未回拷的 A 区域 GPU 脏像素；
  - `BindRenderTargetForDraw` 完整性检查失败未解绑 FBO；
  - `enableDepthTest=1` 时，`EvaluateGlBatch` 按仓库 ZMSK 极性（`zmask==true` 表示写禁用、`zte==0 || ztst==1`）仅放行无深度写且 ALWAYS 的图元，但 `FlushPendingLocked` 未对 `enableDepthTest=1 && zte==1` 调用 `SetDepthDisabled`，会沿用 `ClearFramebuffer` 遗留的 `glDepthMask(1)`，且 `u.enableDepth=1` 白白写 `gl_FragDepth` 破坏 Early-Z。
- **验证用例**：`Test_Gl_MixedRtPartialHostSync`（GPU 画右半屏红三角 -> `WriteVram` 写左半屏蓝点 -> GPU 再画右下角绿三角 -> `Present` + `ReadVram` 验证三者全部保留，红三角未被覆盖）。

#### 4. 裁剪 / xyoffset / 缩放
- **落点**：`gs_gl_state.cpp:320-450`、`gs_gl_hw_backend.cpp:401,599-620`
- **触发条件**：
  1. 4 顶点 `TRISTRIP` / `TRIFAN` 且 `IIP=0`（平直着色），`v2.rgba != v3.rgba`；
  2. `SPRITE` 且 `FST=0`（STQ），`v0.q != v1.q`；
  3. `scissor = (0,0)-(2047,2047)` 或图元坐标超出 `fbw*64` / `1024`；
  4. `DISPFB` 的 `DBX`/`DBY` 非零。
- **错误机理**：
  - 4 顶点 Strip/Fan 两片三角形共用 `prov = batch.vertices[3]`，首片三角形丢了 `v2` 颜色；
  - Sprite `tr`/`bl` 复制 `tl.q`（`v0.q`）却取了 `br.s`/`br.t`（对应 `v1.q`），VS 透视除法错配；
  - `FlushPendingLocked` 用 `scissorY1+1` 算 `minHeight` 强迫 RT 分配 1024px 高度，而绘制超过 `fbw*64` 或 `1024` 未拒给 CPU 会静默裁剪丢失；
  - `ResolvePresentationRect` 未解码 `DBX`/`DBY`，非零偏移时 Path C 从 `(0,0)` 读错区域。
- **验证用例**：`Test_Gl_FlatStrip4AndSpriteStq`（4 顶点 `IIP=0` Strip 两片异色对比 CPU `diff=0`；`FST=0` `q0=0.5, q1=1.0` Sprite 对比 CPU `diff=0`）。

#### 5. 混合 / ABE 双源回退
- **落点**：`gs_gl_state.cpp:130-191`、`gs_gl_shaders.cpp:208-226`、`gs_gl_hw_backend.cpp:469-473`
- **触发条件**：
  1. CT32 帧缓冲启用 `ABE=1` 且 `alpha` 为 `SrcAlphaInvSrcAlpha` / `AdditiveSrcAlpha` / `ReverseSubSrcAlpha`；
  2. `ABE=1` 且 `alpha.c == 2 (FIX)` 且 `alpha.fix > 128`；
  3. `C_ABE`（`alpha=0x88`: `(Cs-0)*As+0`, `As=200>128`）。
- **错误机理**：
  - 片元着色器将 `shaded.a *= 255/128` 后直接输出给 `o_color`，搭配 `srcAlpha=GL_ONE, dstAlpha=GL_ZERO`，把 FBO 目的 Alpha 翻倍写坏；
  - `alpha.fix > 128` 时 `std::clamp(fix/128.0f, 0, 1)` 静默截断过曝倍率；
  - **GL 3.3 双源混合边界**：GL 3.3 Core 支持 `layout(location=0, index=1)` 输出 `GL_SRC1_ALPHA` 作 RGB 混合因子、`index=0` 保留未缩放 Alpha 写入 FBO，但固定点 `RGBA8` FBO 的 `SRC1_ALPHA` 仍被硬件钳位在 `[0,1]`，因此当源 Alpha 超过 `0x80`（如 `C_ABE` 的 `200`）或 `alpha.c==1(Ad)`（需 2× `Ad`）或 `DATE=1` 时，必须显式拒绝回退 CPU。
- **验证用例**：`Test_Gl_AbeAlphaPreservationAndFixOver128`（CT32 上以 `As=0x40` 做 `SrcAlphaInvSrcAlpha` 混合，验证 RGB 混合值与写入 FBO 的 Alpha 均等于 `0x40`；`FIX=0xC0` 必走 CPU 回退且 `diff=0`）。

#### 6. dirty-page / 在途页
- **落点**：`gs_gl_vram.cpp:239-256,519-595`、`gs_gl_hw_backend.cpp:225-248,315-355`
- **触发条件**：`UploadImage` 局部写与 GPU 脏 RT 共享 8KB 页；CPU 回退绘制采样 GPU 刚渲染的纹理。
- **错误机理**：`UploadImage` 未先 `PullGpuPagesToHost`；`MarkHostDirtyPages` 未同步从 `rt.rtDirtyPages` 减页；`Submit` 回退 CPU 仅 Pull 目标页未 Pull 纹理源页。
- **验证用例**：`Test_Gl_UploadPartialPageAndCpuFallbackSampleRtt`（GPU 画 RT 后向同页局部 `UploadImage` + 触发 CPU 回退绘制采样该 RT，对比纯 CPU `diff=0`）。

#### 7. GL 状态缓存失效
- **落点**：`gs_gl_state.h:220-265`、`gs_gl_state.cpp:496-575`、`gs_gl_hw_backend.cpp:400-515`
- **触发条件**：首批绘制 `ABE=0`，第二批绘制 `ABE=1` 且 `FixAlphaBlend`（`FIX=0x80`，`constAlpha=1.0f`）；或开启 `PS2X_GL_REUSE_CURRENT_CTX=1` 与 raylib 共用上下文。
- **错误机理**：`SetBlend` 在 `wantEnable=false` 后将 `blendValid_` 置 `true`，而 `constAlpha_` 初始值恰好为 `1.0f`，导致第二批跳过了 `glBlendColor(0,0,0,1.0f)`，实际沿用了 OpenGL 默认 `(0,0,0,0)`；`SetScissor` 同理；复用外部上下文时未失效状态/uniform 缓存。
- **验证用例**：`Test_Gl_StateTrackerBlendColorAfterDisabled`（先画不透明三角形，再画 `FIX=0x80` 混合三角形，验证第二批颜色完全可见而非被 0.0 混合因子吞噬）。

#### 8. 线程 / 上下文约束
- **落点**：`gs_gl_device.h:227-244`、`gs_gl_device.cpp:262-277,448-490`、`gs_gl_hw_backend.cpp:404-495` 等
- **触发条件**：持 `GSGlScopedMakeCurrent guard(*ctx_)` 期间任意 GL 失败（含 `PS2X_GL_FAIL_TEST=runtime_loss` 或 FBO/Ring 失败）触发 `OnDeviceLostLocked()`。
- **错误机理**：`OnDeviceLostLocked()` 调用 `ctx_.reset()` 释放 `GSGlDevice`，随后函数返回执行 `~GSGlScopedMakeCurrent()` 访问已释放 `device_->RestoreCurrentInternal(...)` 导致 UAF；此外 Win32 `DestroyWindow` 若跨线程调用会静默失败泄漏隐藏窗口。
- **验证用例**：`Test_Gl_RuntimeLossNoUaf`（开启 `PS2X_GL_FAIL_TEST=runtime_loss` 或注入 `AcquireRenderTarget` 失败后继续提交 10 帧并 `Present`，验证零崩溃、自动无缝切回 `GSCpuBackend` 且像素一致）。

---

### 三、配置项新增定义（所有新路径默认 OFF）

| 配置字段（`GSGlConfig`） | 环境变量 | 默认值 | 读取落点 | 用途与回退口径 |
|---|---|---|---|---|
| `enableDualSourceBlend` | `PS2X_GL_DUAL_SRC_BLEND` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认关（保守回退：CT32 写 Alpha 的 `SrcAlpha*` 混合若无双源则回退 CPU，绝不破坏 Alpha）；开启且驱动支持 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS>=1` 时走双源混合。 |
| `enableFullRtHostSync` | `PS2X_GL_FULL_RT_SYNC` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 旧整张 RT 上传路径 kill-switch（默认关，走精确脏页 tile 局部上传，不抹除 GPU 脏像素）。 |
| `maxCachedTextures` | `PS2X_GL_MAX_TEX_CACHE` | `0u`（不限制，保持原行为） | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 可选 LRU 纹理缓存上限（如设 `256` 防止 12GB UMA 长时运行纹理表膨胀，需设 `>= 64` 生效）。 |

---

### 四、修复补丁（完整函数体 / 完整替换片段，零省略）

#### 补丁 1：配置头与环境变量解析（新增 3 个默认关开关）

落点：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`（完整文件）

=== FILE: include/runtime/gs/glhw/gs_gl_config.h ===
```h
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    // 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;

    // 环形 VBO 总容量（MiB），解析时 clamp 到 [2, 16] 且向上取 2 的幂
    uint32_t ringBufferMiB = 4u;

    // 单批最大顶点数，解析时 clamp 到 [300, 65532] 且向下取 3 的倍数
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；置 0 退回同步读回用于排障对照）
    bool enablePboReadback = true;

    // [待实测 / 未验证路径，默认 OFF] 上一帧 PBO 围栏未就绪时直接复用旧帧避免等待
    bool pboNonBlocking = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage；实测未证明正收益前不翻默认
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 需核实仓库内 GSCpuBackend 的 GSZbufReg::zmask 位极性后方可开启
    bool enableDepthTest = false;

    // [默认 OFF] GL 3.3 Core 双源混合（index=0 写未缩放 Alpha，index=1 供 GL_SRC1_ALPHA 2x 混合）；
    // 关闭时 CT32 写 Alpha 的 SrcAlpha* 混合保序回退 CPU，确保目的 Alpha 不被翻倍破坏。
    bool enableDualSourceBlend = false;

    // [默认 OFF] 排障回退开关：置 1 时 RT host 脏页同步退回整张 RT 上传（仅在 RT 无 GPU 脏页时安全）
    bool enableFullRtHostSync = false;

    // [默认 0=不淘汰] 可选纹理缓存 LRU 上限（directTexCache_ / paletteTexCache_ 各自上限，设 >=64 启用）
    uint32_t maxCachedTextures = 0u;

    // 诊断开关默认 OFF；关闭时热路径仅做单次 bool 读 + 预测分支，不做字符串扫描
    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;

    // 故障注入探测钩子（PS2X_GL_FAIL_TEST=none|context|shaders|runtime_loss），默认关闭
    GSGlFailTest failTest = GSGlFailTest::None;

    // 可选外部 GLSL 覆盖目录（PS2X_GL_SHADER_DIR）；为空时使用内嵌着色器源码
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
```

落点：`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp`（替换 `LoadGSGlConfigFromEnv` 完整函数体）

```cpp
GSGlConfig LoadGSGlConfigFromEnv()
{
    GSGlConfig cfg{};

    std::string pathStr;
    if (GetEnvStr("PS2X_GL_PATH", pathStr))
    {
        const std::string lower = ToLowerAscii(pathStr);
        if (lower == "auto")
        {
            cfg.requestedPath = GSGlPathMode::Auto;
        }
        else if (lower == "image43")
        {
            cfg.requestedPath = GSGlPathMode::Image43;
        }
        else
        {
            cfg.requestedPath = GSGlPathMode::Fbo33;
        }
    }

    const uint32_t ringMiB = GetEnvU32("PS2X_GL_RING_MB", 4u, 2u, 16u);
    cfg.ringBufferMiB = std::min(16u, RoundUpPow2(ringMiB));

    const uint32_t maxVerts = GetEnvU32("PS2X_GL_MAX_BATCH_VERTS", 12288u, 300u, 65532u);
    cfg.maxBatchVertices = (maxVerts / 3u) * 3u;

    cfg.enablePboReadback = GetEnvBool("PS2X_GL_PBO_READBACK", true);
    cfg.pboNonBlocking = GetEnvBool("PS2X_GL_PBO_NONBLOCK", false);
    cfg.enablePersistentRing = GetEnvBool("PS2X_GL_PERSISTENT_RING", false);
    cfg.enableDepthTest = GetEnvBool("PS2X_GL_ENABLE_DEPTH", false);

    // 新增开关默认全部 OFF，保持保守回退口径
    cfg.enableDualSourceBlend = GetEnvBool("PS2X_GL_DUAL_SRC_BLEND", false);
    cfg.enableFullRtHostSync = GetEnvBool("PS2X_GL_FULL_RT_SYNC", false);
    const uint32_t maxTex = GetEnvU32("PS2X_GL_MAX_TEX_CACHE", 0u, 0u, 4096u);
    cfg.maxCachedTextures = (maxTex >= 64u) ? maxTex : 0u;

    cfg.enableDiagnostics = GetEnvBool("PS2X_GL_DIAG", false) || GetEnvBool("PS2X_GL_DEBUG", false);
    cfg.diagnosticsIntervalFrames = GetEnvU32("PS2X_GL_DIAG_INTERVAL", 120u, 10u, 3600u);

    std::string failStr;
    if (GetEnvStr("PS2X_GL_FAIL_TEST", failStr))
    {
        const std::string lower = ToLowerAscii(failStr);
        if (lower == "context")
        {
            cfg.failTest = GSGlFailTest::Context;
        }
        else if (lower == "shaders")
        {
            cfg.failTest = GSGlFailTest::Shaders;
        }
        else if (lower == "runtime_loss")
        {
            cfg.failTest = GSGlFailTest::RuntimeLoss;
        }
    }

    GetEnvStr("PS2X_GL_SHADER_DIR", cfg.shaderOverrideDir);
    return cfg;
}
```

---

#### 补丁 2：根治 `GSGlScopedMakeCurrent` 析构 UAF 与跨线程 `DestroyWindow` 保护（修复 B4）

落点：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（替换 `GSGlScopedMakeCurrent` 类定义与 `GSGlDevice` 私有辅助声明）

```h
// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：在持锁前提下临时绑定本设备 HGLRC，离开作用域恢复先前的 DC
WebChannel 会话已建立并关闭 (SID=pSTgXe...GFjg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_7abe1fb317c3a2f3 requestId=r_bf08e8923c0e4878 responseId=rc_679ea3ea2a71c19e
生成遥测: 出 5.8K tok · 解码 41.8 t/s (峰值 138) · 端到端 19.2 t/s · 首字 152.4s · 总 300.8s
