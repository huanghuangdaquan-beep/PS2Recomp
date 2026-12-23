# 续问（Q1）：上一条回复在"次因（A_Solid 贡献 0 像素，但"处中断，请从断点继续并补齐全部交付

上一条你的回复已给出主因裁决：VS/IA 拓扑错配（`gs_uav_vs.hlsl` 按 SV_VertexID 展开 g_bbox 四角，配合旧 TRIANGLESTRIP Draw(4,0)；后端已改成 TRIANGLELIST + Draw(3,0)，硬件只画了左上直角三角形，右下斜边 x+y=241 被 top-left rule 排除），并提到合批 `BindAndDrawGroup` 只写 first.batch 的隐藏缺陷。请不要重复已给结论，直接继续：

1. 把被中断的"次因"条目补完整：A_Solid 贡献 0 像素的次因具体是什么（边容差/重心 epsilon/bbox 口径差），在什么形状三角形上必现；与主因的边界。
2. 按原问题交付**完整函数级补丁**（这是上一条缺失的部分）：
   - 先回答拓扑错配的修法：VS 展开方式、后端拓扑/顶点数（Draw(3,0) 三角 vs bbox 四角四边形）、C++ `BindAndDrawBatch`/`BindAndDrawGroup` 与 HLSL `gs_uav_vs.hlsl`/`gs_uav_ps.hlsl` 各自怎么改；`BindAndDrawGroup` 合批只写 first.batch 的缺陷一并给出修复落点。
   - 边覆盖/重心口径对齐补丁（像素中心、边容差 epsilon、bbox floor/ceil），与 CPU 后端 `gs_cpu_backend.cpp` 3513–3670 的判定口径逐行对齐。
   - 所有新口径门控开关 **`PS2X_DX11_EDGE_COVERAGE`，默认 0**；关时走现状路径，旧行为零改动；新 config 字段给定义、env 名、默认值与读取落点。
3. 验证口径：`dx11_compare_selfcheck` 开关 0/1 两次运行的预期日志计数（A_Solid diff=0、cpuOnly=0、dxOnly=0、bothSame 对齐 CPU 覆盖数、snapMismatch=0）。
4. 风险防护与不得特化的约束（沿用上一条正文）。

交付格式不变：先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（语言 `cpp`/`h`/`hlsl`）；函数级补丁给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释；代码关键行加中文注释。请一次性输出到结束，不要中途停止。
