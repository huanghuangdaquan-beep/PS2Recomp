# Q1 · OpenGL B1–B8 剩余 bug：针对 HEAD 当前源码的局部最小补丁 + harness ABI 适配

## 背景与已落项（先核对，不要重复修）

目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；保留 CPU/手写回退；新路径默认关；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。

round8 已在 HEAD 落地的项（**不要再重写整函数**，只在其上做局部核对与补齐）：
- **B4 上下文 UAF / 跨线程守卫**：`GSGlScopedMakeCurrent` 静态恢复、owning 上下文线程校验、`OnDeviceLostLocked` 粘性回退（见 `gs_gl_device.{h,cpp}`、`gs_gl_hw_backend.cpp`）。
- **G1 RT→host 写回脏页**：`ResolveRenderTargetToHost` 写回后 `hostNewer_.UnionWith(writtenPages)`（`gs_gl_vram.cpp:1125-1129`）。
- **G3 PBO 跨源 fbp**：PBO 槽记录 `sourceFbp`，收割时源不一致丢弃（`gs_gl_vram.cpp:936/970`、`gs_gl_hw_backend.cpp:1129`）。
- **G2 深度槽**：复用槽清深度、尺寸不一致重建（`gs_gl_vram.cpp` 深度槽段）。
- csaOffset*16 环绕、`hostWriteEpoch_` 纹理失效口径已在 `gs_gl_vram.cpp:683/741` 与 `gs_gl_hw_backend.cpp:52-57`。

历史回执参考（可读，不要修改）：`dx11_work/02_agx/round8/code_q1/` 与 `live/reply_01_01r.md`。

## 要回答的问题（先结论后完整代码）

### ① 逐条局部最小补丁（B1/B2/B3/B5/B6/B7/B8）

按下面编号，每条给：**file:line 定位 → 错误机理 → 局部补丁（只改必要语句/新增小函数，不重写整函数）→ 是否仍需要开关（严格可验证修复可不开开关；行为/性能项给默认 0 env 开关 + 字段定义 + 默认值 + 读取落点）**。已落的 B4/G1/G2/G3 标注「已落，仅核对」。

- **B1 非零 FBP 寻址 / fbp×32u 回拷**：核对 `ReadVram`/RT 回拷路径对非零 fbp 的页/行寻址；确认 `tbp0/fbp` 块基址与 `fbw` 行宽换算与 CPU 后端 `ps2_gs_memory` 口径一致；回拷页写序号失效是否覆盖。
- **B2 CLUT swizzle / CSA*16 偏移 256 环绕 + 回拷页写序号失效**：核对 CLUT 索引 `(csa*16+i) & 0xFF` 环绕、CLUT 槽 swizzle 解码、CLUT 写回后缓存失效（`LoadClut`/`TextureFlush` 路径）。
- **B3 目标页 / 采样源页双 Pull**：同一 RT 混合 GPU 画→Host 局部写→GPU 再画时，目标 RT 页与采样源纹理页都要从 host 拉到 GPU；核对 `SyncHostDirtyToRenderTarget`/纹理上传路径是否漏掉任一侧；确认前一次 GPU 像素不被 host 写回覆盖。
- **B5 ABE 单/双源分路输出，不再就地翻倍**：核对双源混合（`enableDualSourceBlend`）index=0 写未缩放 Alpha、index=1 供 `GL_SRC1_ALPHA`；单源/能力不足路径回退 CPU；目的 Alpha 不被翻倍（SrcAlpha* 混合保序）；FIX>128 走 CPU 回退。
- **B6 按实际 bbox 高度申请 RT**：核对 RT/FBO 尺寸按实际绘制 bbox（而非固定/全帧）申请；尺寸变化重建；裁剪 xyoffset/scissor bbox floor/ceil 口径。
- **B7 PBO fbp 切换 / Path B 交错**：核对双 PBO 跨 fbp 切换、Path B（host 脏页上传/阻塞回拷）与异步收割交错时无 fence 泄漏、无旧帧像素混入；首帧非阻塞旧帧策略保留并标注。
- **B8 复用外部上下文全量失效状态 / uniform 缓存**：adopted 外部上下文（`!ownsContext_`）切换后，GL 状态缓存（blend/depth/viewport/scissor/纹理绑定/`uniform` 去重缓存）是否需要全量失效；核对 `gs_gl_state`/`gs_gl_shaders` 的缓存失效路径。

### ② 适配 HEAD 的 harness 完整修正版

现有 `dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 按旧 ABI 编译失败。HEAD 真实口径（以嵌入源码为准，逐条核对）：
- `GSVertex` 字段：`float x,y; double z; uint8_t r,g,b,a; float q,s,t; uint16_t u,v; uint8_t fog;`（共 14 字段；z 是 **double**）。
- `GSTex0Reg` 字段：`tbp0, tbw, psm, tw, th, tcc, tfx, cbp, cpsm, csm, csa, cld`（12 字段）。
- `GSXYOffsetReg`：`ofx, ofy`（注意类名大小写，旧文件误写 `GSXyOffsetReg`）。
- 后端类名 `GSGlHwBackend`、配置 `GSGlConfig`、`LoadGSGlConfigFromEnv()`；诊断 `GetDiagnosticsSnapshot()`；`IsHardwareActive()`/`IsDeviceLost()`。
- 入口 `int RunGSGlSelfCheckB1ToB8()`（`gl_b1_b8_main.cpp` 调用）。

请给**完整可编译的修正版**：
- `=== FILE: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp ===`：每个 B1/B2/B3/B5/B6/B7/B8 一个可运行用例（B4 保留故障注入用例），断言预期数字/返回码/`sourceFbp`/回退计数；headless 无窗口可运行；GL HW inactive 时 SKIP 而非 FAIL；打印每条 PASS/FAIL 与最终状态（0 PASS / 1 FAIL）。
- `=== FILE: dx11_work/03_impl/smoke/gl_b1_b8_main.cpp ===`：主入口修正版。
- 如 `compile_gl_b1_b8.bat` 需微调，给补丁；不省略 include/常量/注释。

### ③ 每条验证方法

逐条给出回归口径：gl3/gl1/hw/`gs_compare`/`cpu_present` 现有自检如何对照、新 harness 用例如何判定；哪些是待目标机实测、哪些可离线静态断言。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/include/runtime/gs/gs_types.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_pages.h>>>
<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_main.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/compile_gl_b1_b8.bat>>>
