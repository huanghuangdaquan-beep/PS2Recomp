# Round11 Q2 · GL B6 高度口径 + B5_B8 双源混合/ABE 公式对齐

## 最新事实（断言不得改弱）

`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp`：
- **B6 FlatStrip4**：`diff=98304`（=384×256? 或 384×? 的像素字节/尺寸差，需结合 `CompareFrames` 哨兵确认），怀疑 RT 高度/FBO 高度/显示矩形/region present 的行 stride 或裁剪口径。
- **B5_B8**：`diff=2500`，`fallback=1`；HD4400 实测 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1`、`dualSource=1`，确认 `PS2X_GL_DUAL_SRC_BLEND=1` 可用。目标：在**不改断言**前提下，让双源混合路径对 ABE/Alpha 混合公式与 CPU 整数语义对齐，且开关开启时 B5/B8 不再走 CPU 回退（或仅在真实不支持/编译失败时回退，并保留计数）。

## 必须回答

1. B6：精确定位 RT 高度（PS2 `FBH`/`FBP`、framebuffer 尺寸、`GS_FRAME_HEIGHT` 之类）、FBO/纹理分配高度、scissor/viewport、`ResolvePresentationRect`/region present、PBO 行字节与输出帧高之间的不一致。给 file:line、最小增量补丁；若 98304 实际是字节数而非像素数，明确换算与 CompareFrames 判定。
2. B5/B8：列出 PS2 混合（ABE、CC/FC/Alpha、MASK、`(Cs-Cd)*As` 整数运算、舍入/截断/Alpha 公式、双源 `gl_FragData`/`gl_FragColor` 与 `GL_SRC1_COLOR` 等）在当前 GLSL 与 CPU 后端的逐项差异；给双源混合 shader/state 的完整替换块，包括：
   - `GL_BLEND`、`glBlendFuncSeparate`/`glBlendFunci` 或 `GL_ARB_blend_func_extended` 入口与颜色/Alpha 因子；
   - 整数截断/负差/Alpha 乘法的正确模拟（若 UNORM8 硬件无法精确表达，必须在 shader 内做整数定点或 per-channel 量化修正，而不是放宽测试）；
   - 开关 `PS2X_GL_DUAL_SRC_BLEND`（默认 0）、字段/读取落点；开启但扩展不可用/编译失败时的 CPU 粘性回退与 `cpuFallbackPrims` 计数。
3. 明确 `fallback=0` 的可验证条件：哪些用例必须 hardware 路径、允许哪些计数；如果 HD4400 驱动仍有不可修复量化差，给**归因证据 + 保守默认**，不得宣称已 PASS。
4. 给 selfcheck 增量（仅修真实同步/尺寸/开关读取，不修改期望值/阈值）、编译运行命令、预期日志。

## 前情

round10 `reply_04_04r.md` 已诊断：B5/B8 为 UNORM8 量化与整数负差截断 ±1 LSB、`fixOver` 超阈值回退 CPU；B6 曾怀疑 RT 高度按显示矩形截断。本轮已确认双源扩展可用，重点是把 ABE 公式与量化口径真正补齐。

## 子代理1 审计补充（最新）

- B5 双源混合能力已确认：`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1`、`dualSource=1`。重点不是扩展探测，而是 **PS2 负差值的整数舍入/截断与 Alpha 通道保留**：请逐公式核对 `(Cs-Cd)*As` 的符号、右移/取整、饱和与 `As` 本身在目标 Alpha 通道上的写入（不要让混合公式把 Alpha 也按颜色系数错误相乘）；硬件 UNORM8 无法表达的中间值应在 shader 内用定点整数模拟，或在确认无法等价时保留 CPU 回退与计数。
- B6 高度问题同时检查 CPU Present 的 alpha 归一化（`gs_cpu_backend.cpp:4669-4673`）是否造成“尺寸正确但像素被 alpha/行拷贝截断”的误判；GL 直读 PBO 与 CPU 的行 stride、显示高度、FBO/RT 高度和 region present 裁剪必须逐项对齐。

## 嵌入源码

<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:dx11_work/02_agx/round11/ref_cpu_present_alpha_4640_4700.txt>>>
<<<FILE:dx11_work/02_agx/round10/live/reply_04_04r.md>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_09_3_2_运行时探针代码_落点_gs_gl_device_cpp.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_07_2_4_gs_gl_hw_backend_cpp_ResolvePres.cpp>>>
