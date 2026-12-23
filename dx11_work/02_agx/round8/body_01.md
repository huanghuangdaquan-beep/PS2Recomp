# Q1 · OpenGL 渲染全面查 bug 与修复补丁（glhw 后端）

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。所有新路径默认关，保留 CPU/手写回退；禁止游戏名/特定 VRAM 地址/特定图元/纹理尺寸特化。

GL 后端为独立手写 WGL 上下文 + 函数指针表（不链接 glad/GLEW），分层：`GSGlDevice`（上下文/能力分级/线程绑定）、`GSGlVram`（4MiB TBO、FBO 池、脏页簿记、双 PBO 异步读回、CLUT/RT 纹理槽）、`GSGlRingBuffer`（16B 对齐顶点环形 VBO + GLsync 围栏）、`GSGlShaders`（GLSL 330/430 与 uniform 去重）、`GSGlStateTracker`（参数级状态去重）、`GSGlHwBackend`（16 个 GSRasterBackend 虚方法 + CPU 回退包裹）。

现有 GL 自检日志（已跑过，多为 PASS；C_ABE 走 CPU 回退 accepted=0/fallback=1）：
- `dx11_work/03_impl/round7_selfcheck_gl3.txt`（case1–5 PBO/tri/nonzero-base/strip/sprite 全 PASS）
- `dx11_work/03_impl/round7_selfcheck_gl1.txt`（单图元解码日志）
- `dx11_work/03_impl/round7_selfcheck_hw.txt`（PBO/mixed-pull PASS）
- `dx11_work/03_impl/round7_selfcheck_compare.txt`（A_Solid/B_Textured/C_ABE/D_xyOffset；C_ABE fallback=1）

## 要回答的问题（先结论后完整代码；逐条给可严格验证的 bug 修复）

### A. 必须覆盖的排查面（每条 bug 给：file:line、触发条件、错误机理、修复补丁、验证方法/新增自检用例）
1. **PBO/fence 同步与双槽生命周期**：`PresentPboSlot` 双槽 `presentWriteSlot_` 轮转、`fence`/`inFlight`/容量/宽高口径；`SubmitAsyncPresentReadback` 与 `TryHarvestPresentReadback` 跨帧 fence 等待、过期槽复用、未就绪时阻塞/丢帧策略；围栏未删除导致泄漏；CPU 回退路径与 PBO 路径计数一致性。
2. **纹理/CLUT 上传与格式/swizzle**：DirectColor（CT32/CT24/CT16/CT16S）解码到 RGBA8、Paletted（T8/T4/...）R8 索引 + 256×1 CLUT；`directTexCache_/paletteTexCache_` 键、覆盖页集、`uploadedEpoch` 失效；尺寸变化/地址别名/CLUT epoch 变化时是否正确重建；TBO 路径与 FBO 路径上传一致性；swizzle/位重组在跨 PSM 别名（Reinterpret）下的正确性。
3. **FBO/深度**：`GSGlRenderTarget` FBO/colorTex/selfSampleCopyTex、4 份深度槽按 ZBP 归属、`activeDepthSlot`/复用计数；`AttachDepthForZbp`/`BindRenderTargetForDraw` 深度附着与 `zte/ztst/zmask/date/datm` 口径；深度测试开关（`enableDepthTest` 默认关，注释待核实 zmask 极性）；FBO 完整性检查（`CheckFramebufferStatus`）失败回退。
4. **裁剪 / xyoffset / 缩放**：scissor 与 `XYOFFSET` 12.4 定点扣减（`xyOffX/xyOffY` 存原始位域，变换层按 /16 扣减）；viewport 与显示矩形缩放；非零基址（CASE3 NonZero-Base）下坐标与页计算正确性；包围盒 `GSGlBbox` 展开/空判定。
5. **混合 / ABE 双源回退**：`MapGsAlphaBlend` 的 6 种 `GSGlAlphaKind` 到 GL blend equation/factor 映射；目的 Alpha（date/datm/pabe）与目的 Alpha 测试；不可映射组合显式拒绝回退 CPU（对照 C_ABE 当前 fallback=1）；双源混合在 GL 3.3 基线下的可行边界与回退判据。
6. **dirty-page / 在途页**：`hostNewer_/gpuNewer_`、`MarkHostDirtyPages/MarkRtDirtyRect/OnTextureFlush`、`PullGpuPagesToHost/PullAllGpuDirtyToHost`；RT 脏页与 host 脏页交集判定（`HasGpuDirtyOverlap/HasHostDirtyOverlap`）；GPU 写围栏 `lastWriteFence` 是否参与在途判断；在途页被 host 覆盖前是否等待；脏页集在 Reset/跨 RT 时的泄漏。
7. **GL 状态缓存失效**：`GSGlStateTracker` 各参数去重（program/vao/arrayBuf/viewport/scissor/cull/colorMask/blend/depth）在设备丢失、Reset、切 RT、切着色器、跨线程后的 `InvalidateAll` 口径；去重是否误跳过必需 setter（如 blend factor 变化但 eq 未变）。
8. **线程 / 上下文约束**：`ownerThreadId_`、`GSGlScopedMakeCurrent` 绑定/恢复、后端 `mtx_` 锁序；哪些调用必须在 GL 拥有线程；后台线程/CPU 回退与 GL 线程并发访问 hostVram 的边界；设备丢失 `MarkDeviceLost/CheckAndHandleContextLoss` 后状态是否彻底隔离。

### B. 修复分级
- **可严格验证的正确性 bug**：优先给严格修复（默认可开或默认关+独立回退开关），每条配自检用例（离屏、无窗口，可挂现有 compare/cpu_present harness）。
- **更强修复/性能优化项**：默认关开关（env 名 + 字段定义 + 默认值 + 读取落点），如非阻塞 PBO、持久映射、FBO 池复用、纹理缓存淘汰、状态去重精简；说明收益与风险，不预设加速比。

### C. 交付格式
- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧 CPU 回退路径零改动。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化；保留 CPU/手写回退与能力探测。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_pages.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:dx11_work/03_impl/round7_selfcheck_gl3.txt>>>
<<<FILE:dx11_work/03_impl/round7_selfcheck_hw.txt>>>
<<<FILE:dx11_work/03_impl/round7_selfcheck_compare.txt>>>
<<<FILE:dx11_work/03_impl/round7_selfcheck_gl1.txt>>>
