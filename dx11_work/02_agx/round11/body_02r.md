# 续问（round11 Q2，接截断点）

上一条在 **1.4 `gs_gl_hw_backend.cpp`（Path C 只读查 RT + Presentation Alpha 归一化对齐 CPU）** 的「落点：`ps2xRuntime/src/lib...`」处截断。请从该函数/补丁继续，不要重复 1.1 表格和已给出的 1.2/1.3 完整代码（若上下文里 1.3 未闭合，请先闭合围栏）。

继续交付：

1. 完整给出 1.4 的函数级替换/精确 diff：
   - Path C 先做只读 `FindRenderTarget`/`Acquire` 检查；目标高度大于现有 RT 且不能安全扩容/初始化时，不要销毁旧 RT 后返回未初始化 FBO，应回退 CPU Present（沿用现有 fallback 计数与粘性口径）；
   - GL Present 输出帧按 CPU `gs_cpu_backend.cpp:4669-4673` 等价归一化 alpha=255（仅在 PS2 显示口径要求时；若现有 `pmode`/alpha 配置另有语义，给条件分支与依据）；
   - 同步 PBO 行 stride、frame 尺寸和 `CompareFrames` 契约，不修改测试期望。
2. B5/B8 双源混合完整补丁：
   - 已确认 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`，`PS2X_GL_DUAL_SRC_BLEND=1` 可开启；
   - 给 GLSL/状态设置中 PS2 ABE/负差值整数舍入、alpha 保留与饱和的完整修正（若硬件 UNORM8 不能精确模拟，用定点整数/预乘或逐像素 CPU 回退，并给 `cpuFallbackPrims` 计数与触发条件）；
   - 开关默认 0、字段/env/读取落点、扩展或编译失败时 CPU 粘性回退；开启且正确时的 fallback=0 判定条件（区分“回退计数为 0”与“仅 fixOver 超阈值但允许 CPU”的测试断言）。
3. selfcheck 增量：只改真实同步/尺寸/alpha/开关读取，不弱化 B5/B8/B6 断言；给编译运行命令、预期日志和真机待复测项。
4. 若 B6 的 98304 实际是字节数或 CompareFrames 哨兵，请在结论中明确换算。
