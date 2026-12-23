# Q1 续跑（截断续写）

上一条回复在 B8 补丁的 `GSGlStateTracker::InvalidateAll()` 处截断（围栏未闭合、阶段停在 STREAMING）。请从断点继续，不要重发已给过的 B1/B2/B3/B5/B6/B7 内容。

## 续写顺序

1. **补完 B8**：接着已贴的 `InvalidateAll()` 继续写完整函数，再给 `SetBlend` 完整实现（拆分 `blendEnableValid_` / `blendParamsValid_` 两个守卫，ABE=0 不得置参数有效；constAlpha_ 影子初值与外部上下文全量失效路径），包含外部上下文复用（`adoptedExistingContext`）下失效程序/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定的 `InvalidateAll` 调用落点。代码围栏必须闭合。
2. **B4 核对**：B4（RuntimeLossNoUaf）HEAD 实跑已 PASS，只需一句话确认无需补丁，不要展开。
3. **Harness 适配完整代码（必须给全，不能只给片段）**：按 HEAD 当前 ABI 给出可编译的自检 harness 三件套——
   - `smoke/gl_b1_b8_selfcheck.cpp`：6 用例（B4 RuntimeLossNoUaf、B1_B2、B3、B6、B5_B8、B7）；类型口径对齐 HEAD：`GSVertex` 13 字段（x,y float；z double；r,g,b,a uint8；q,s,t float；u,v uint16；fog uint8），`GSTex0Reg` 12 字段，`GSXYOffsetReg`（注意大小写），后端类 `GSGlHwBackend`、配置 `GSGlConfig`、`LoadGSGlConfigFromEnv()`。
   - `smoke/main.cpp`（harness 入口，若 HEAD 已有入口则给新增/改动部分）。
   - `smoke/compile_gl_b1_b8.bat`。
   每个文件用 `=== FILE: <相对 ps2xRuntime 或 smoke 路径> ===` 头围栏给出完整文件；若你认为 B1–B8 补丁需要按 HEAD 局部适配而非整函数重写，在补丁小节标注「需按 HEAD 局部适配」并指出改动点，但 harness 三件套必须是可直接落地的完整版本。
4. 结尾给每条 bug 的：根因一句话、落点 file:line、是否需要运行时开关（默认 0、保留手写/CPU 回退）。

## 约束

- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；不预设加速比；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。
- 不要照抄旧 ABI 字段名；全部以本轮嵌入的 HEAD 头文件为准。
