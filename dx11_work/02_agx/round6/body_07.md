# Q7（R6-D8 AVX2 CPU 光栅内核 + R6-D9 UploadFrame 残留复核）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准；行号以贴入文件为准）

### R6-D8 AVX2 内核
- 探针已在：`gs_cpu_backend.cpp:1875-1877`（`PS2X_CPU_AVX2` env 默认 true 读取 + `ProbeCpuAvx2Support()`）；helpers 配置项 `gs_cpu_opt_helpers.h:108-110,143-144`（`enableFastPageBitsetQueue`/`enableAvx2SpanFill`/`envRasterParticipants`，加载处 143-144）；`ProbeCpuAvx2Support()`（OSXSAVE+AVX+XCR0 0x6+CPUID.7 EBX bit5）已在 helpers.h 57-103；`FillCt32Span32` 172-191 已有标量+条件 AVX2 span fill。
- **现状**：源码树未见独立 `gs_cpu_opt_avx2.cpp` 编译单元；AVX2 热路径内核未落地。
- 边界约束（必须遵守）：CLIP 位只有 SSE 标量实现，AVX2 不计算 CLIP 标志；Fast VU 是近似非逐比特；发布基线 `-march=x86-64-v2`，AVX2 显式 opt-in 查 CPUID.7 EBX bit5，**禁止 `-march=native` / 全局 `/arch:AVX2`**；AVX2 宽度堆砌到 VU1 无收益；状态位（clip/vi/q/r）漏更新会导致 clip/vi 错误。
- 目标硬件：i3-4170（Haswell，2C4T，3.70GHz，支持 AVX2），无 AVX-512；AVX2 仅作 opt-in 探针，基线 x86-64-v2。
- 既有开关：`PS2X_CPU_AVX2=0` 强制关；新内核门控 `PS2X_CPU_AVX2_KERNEL` 默认 0。

### R6-D9 UploadFrame 残留复核
- `ps2_runtime.cpp:380` `UploadFrame(Texture2D &tex, PS2Runtime *rt, ...)`；`:382-391` 静态 latch/scratch/uploadBuffer；`:442-454` latch/拷贝/同 tick 早退；`:462-478` `copyLatchedHostPresentationFrame` 失败兜底洋红帧；`:480-505` 全黑帧统计；`:507-530` 调试日志与 FBP/源 FBP/宽高 latch 记录；`:532` 起 P1 上传优化（`PS2X_UPLOAD_OPTIMIZE=0` 回退整帧清零+逐行拷）。
- 历史疑点（R2-50，次要嫌疑待核）：`smode2_bq` 偏移错（读 0x40=SYNCH1，SMODE2 在 0x20，只影响显示裁剪）；窄宽度帧行 pitch 与清零边界；latch 帧与显示源 FBP 切换（`s_lastDisplayFbp`/`s_lastSourceFbp`）在双缓冲交替场下会不会用错帧。
- 注意：FMV/logo 走 FXC 经典帧捕获另一条路径，排查时需区分。

## 要回答的问题（逐条先结论后完整代码）

### ① AVX2 独立编译单元与 CMake 分派（D8）
- 新增 `ps2xRuntime/src/lib/gs/gs_cpu_opt_avx2.cpp` 独立编译单元：仅该文件 per-file `/arch:AVX2`（MSVC）/ `-mavx2`（GCC/Clang），其余文件不加；给出 CMake 片段（`set_source_files_properties(... PROPERTIES COMPILE_OPTIONS ...)`，与现有 `ps2_runtime` target、ReleaseMode.cmake 口径兼容；不引入全局架构开关）。
- 运行时分派：`ProbeCpuAvx2Support()` + `PS2X_CPU_AVX2_KERNEL`（默认 0）+ `PS2X_CPU_AVX2` 强制关；函数指针/弱分派表，未命中标量回退；分派点在哪个现有热路径函数（指出 `gs_cpu_backend.cpp` 候选函数与行号区间），不把 AVX2 调用编进基线 TU。
- 选第一个上 AVX2 的热路径函数（填充/混合 span 类）：给完整 AVX2 实现 + 标量对照实现 + 函数指针分派；CLIP 标志、vi/q/r 状态不在 AVX2 内更新，不支持即回退标量（标明哪些指令必须留标量/解释器）。
- A/B 对照口径：AVX2 与 SSE4.2/标量版本逐位（或误差范围内）对照；i3-4170 上单函数耗时采样；不预设加速比数字。

### ② UploadFrame 复核（D9）
- 核对 `smode2_bq`/SMODE2 在显示寄存器里的真实偏移：当前代码读 0x40 是否确为 SYNCH1；给出 SMODE2 字段（INT/FFMD/DPMODE/宽度高度相关位）正确偏移与读取片段；若现状读取位置错误，给最小修复补丁（标明落点行号）。
- 窄宽度（非 640/512 等标准宽度）帧上传：行 pitch 与清零边界如何算；scratch/uploadBuffer 尺寸不足、非满高、alpha 通道的处理；列 4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 不足、alpha）。
- latch 帧与显示源 FBP 切换：`s_lastDisplayFbp`/`s_lastSourceFbp`/`usedPreferredDisplaySource` 在双缓冲交替场下是否会用错帧；给最小修复片段与离线 smoke harness 设计。
- 诊断开关 `PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；修正本身不设关（正确性项）。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新 AVX2 路径默认关；未探测到 AVX2 的机器必须走标量且不 SIGILL。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留标量回退与旧路径。

## 现状源码与参考回执 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_runtime.cpp>>>
<<<FILE:dx11_work/02_agx/round5/live/reply_06.md>>>
