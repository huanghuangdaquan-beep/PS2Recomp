# 续问（Q7）：上一条回复在 D8 AVX2 独立编译单元内 `BlendLinearRgba8Span32Avx2(...)` 函数签名处中断（AVX2 内核未完），D9 UploadFrame 复核整节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- D8 结论与裁决（独立 TU per-file `/arch:AVX2`、探针 + `PS2X_CPU_AVX2_KERNEL` 默认 0 + `PS2X_CPU_AVX2` 强制关、函数指针分派、未命中标量回退）；独立编译单元 `gs_cpu_opt_avx2.cpp` 起头（部分 span fill/混合 AVX2 实现已给，`BlendLinearRgba8Span32Avx2` 未完）。

请补齐以下内容，不省略 include/成员/常量/注释：

1. **续完 D8 AVX2 编译单元**：从 `BlendLinearRgba8Span32Avx2` 继续；补齐 CMake 片段（`set_source_files_properties(gs_cpu_opt_avx2.cpp PROPERTIES COMPILE_OPTIONS ...)`，MSVC `/arch:AVX2` / GCC/Clang `-mavx2`，与 `ps2_runtime` target、ReleaseMode.cmake 口径兼容，不引入全局架构开关、不用 `-march=native`）；运行时分派表与探针分派点（指出 `gs_cpu_backend.cpp` 候选函数与行号区间）；每个 AVX2 函数配套标量对照实现；明确 CLIP 标志、vi/q/r 状态不在 AVX2 内更新、不支持即回退标量；A/B 逐位/误差对照与 i3-4170 单函数耗时采样口径（不预设加速比）。
2. **② D9 UploadFrame 复核（整节）**：
   - `smode2_bq`/SMODE2 显示寄存器真实偏移：现状读 0x40 是否确为 SYNCH1；SMODE2 字段（INT/FFMD/DPMODE/宽高相关位）正确偏移与读取片段；若现状读取位置错误，给最小修复补丁（标明落点行号）。
   - 窄宽度帧上传：行 pitch 与清零边界计算；scratch/uploadBuffer 尺寸不足、非满高、alpha 通道处理；列 4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 不足、alpha）。
   - latch 帧与显示源 FBP 切换：`s_lastDisplayFbp`/`s_lastSourceFbp`/`usedPreferredDisplaySource` 在双缓冲交替场下是否会用错帧；最小修复片段与离线 smoke harness 设计。
   - 诊断开关 `PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；正确性修正本身不设关。

交付格式不变：完整文件 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点与完整函数体；新 AVX2 路径默认关，未探测到 AVX2 的机器必须走标量且不 SIGILL；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
