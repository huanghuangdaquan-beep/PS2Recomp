# Q11（用户新增方向 A）VU 微指令解析/翻译 bug 排查与 VU 性能优化

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 本仓库两条 VU 路径：
  - 重编译侧：`ps2xRecomp/src/lib/vu_translator.cpp`、`include/ps2recomp/Translators/vu_translator.h`、`vu_translation_helpers.cpp`（与 EE R5900 翻译器同族，经 function_emitter/function_table_emitter 发射）。
  - 运行时侧：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（VU1 核心）、`ps2_vu1_lower.cpp`（lower 微指令）、`ps2_vu1_upper.cpp`（upper 微指令）、`ps2_vu1_detail.h`、`ps2_vu1_safety_guards.h`；`include/runtime/ps2_vu1.h`；`Kernel/Stubs/VU.cpp`（EE 侧 VU 调度/桩）。
- 已知边界（上游既有裁决）：Fast VU 为近似、非逐比特；CLIP 位只有 SSE 标量实现；VU1 不向上堆砌 AVX2 宽度；VU0/VU1 上下校、MADD/分支/特殊指令、延迟槽与标志位、VIF/VU 接口是本重点。
- 目标硬件：i3-4170（2C4T，Haswell，AVX2）+ HD4400；所有新优化路径默认关，保留精确解释器/CPU 回退；禁止按游戏名/特定地址/特定 VU 程序特化。

## 要回答的问题（逐条先结论后可落地补丁）

### ① VU 解析/翻译正确性排查
- 逐条列出 VU 微指令（upper/lower）在解码器、操作数解码、寄存器/延迟槽、标志位（MAC/PE/Status 旗标）、分支与跳转回绕、MADD/乘加、特殊指令（转置/交叉点/归一化/绝对值/最大值等）上可能的 bug 类别；对照贴入源码指出现状实现哪些正确、哪些存疑。
- VU0/VU1 上下校差异：工作寄存器、累加器、Q 寄存器、标志位上下文在两条路径是否分离正确；VIF→VU 打包/解包、DMAC 启动/同步接口在 `VU.cpp` 与 core 内的落点。
- 延迟槽/标志位时序：VU 指令流水（IT/IS/IS/D/E）语义在现有代码里如何近似；分支目标与延迟槽、标志位可读性边界；列出必须回退精确路径的情形。

### ② VU 性能瓶颈
- 指出现最热的循环/函数（发射、解码、操作数组装、标志位更新、访存）；哪些是重复计算、可缓存、可向量化；Fast VU 近似与精确路径的调用开销。
- 给出可落地优化：数据布局/寄存器分配、跨指令常量合并、向量化候选（注明 SSE/AVX2 边界与 CLIP 位限制）、热点内联；每条优化的收益口径（i3-4170 采样，不预设数字）与风险（近似误差、标志位漏更新、流水时序偏差）。

### ③ 开关、验收与回退
- 新优化路径开关：env/配置字段名、默认 0、读取落点（标注落在 recomp 侧还是 runtime 侧）；与既有 Fast VU/探针开关的关系。
- 验收口径：上下校逐位/误差对照；标志位/分支行为一致；i3-4170 热点耗时采样；回退到精确解释器的判据与触发点。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 ps2xRecomp/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧路径零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留能力探测与精确/CPU 回退。

## 现状源码 FILE 块

<<<FILE:ps2xRecomp/src/lib/vu_translator.cpp>>>
<<<FILE:ps2xRecomp/include/ps2recomp/Translators/vu_translator.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_detail.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_vu1.h>>>
