# 第二次续问（Q7）：上一条回复在 D8 `gs_cpu_backend` 分派点代码处中断于 `fillSpanFn(reinterpret_cast<uint`（函数未完），D9 UploadFrame 复核整节仍未输出。请继续并一次性补齐

已完成（不要重复）：D8 独立编译单元 `FillCt32Span32Avx2`/`BlendLinearRgba8Span32Avx2`、标量对照、配置门控与函数指针分派表、CMake 单文件编译选项片段。

请补齐：

1. **续完 D8 分派点**：把被中断的跨帧/跨行填充函数体补完整（含 CT32 对齐 8×8 块、标量尾行/尾列兜底、`off+256<=m_vramSize` 越界保护）；`gs_cpu_backend.{h,cpp}` 分派点完整补丁；边界说明（CLIP/vi/q/r 状态不在 AVX2 更新；未探测 AVX2 走标量不 SIGILL；A/B 逐位/误差对照与 i3-4170 耗时采样口径，不预设加速比）。
2. **② D9 UploadFrame 复核（整节）**：
   - `smode2_bq`/SMODE2 偏移：现状读 0x40 是否确为 SYNCH1；SMODE2 字段（INT/FFMD/DPMODE/宽高相关位）正确偏移与读取片段；若错位给最小修复补丁（标明落点行号）。
   - 窄宽度帧上传：行 pitch 与清零边界；scratch/uploadBuffer 尺寸不足、非满高、alpha 通道；4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 不足、alpha）。
   - latch 帧与显示源 FBP 切换：`s_lastDisplayFbp`/`s_lastSourceFbp`/`usedPreferredDisplaySource` 双缓冲交替场下是否用错帧；最小修复片段与离线 smoke harness 设计。
   - 诊断开关 `PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；正确性修正本身不设关。

交付格式不变：完整文件 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点与完整函数体；新 AVX2 路径默认关；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
