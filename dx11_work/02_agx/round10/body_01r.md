# 续问（round10 Q1，承接上一条截断回复）

上一条回复在「Present() 内 `if (vram_)` 块」的 `hwRtResolve_->ResolveAsync(...)` 一行处被截断（最后可见：`const bool ok = useAsyncPull ? hwRtResolve_->ResolveAsync("Present", *vram_) : hw`）。请**从该截断点继续**，不要重述已给结论，不要重开已完成的 1A/1B 落点 1–4e。

请补齐并给完整可编译代码（完整函数体/完整文件，不省略 include 与成员；沿用你上一条的配置字段与开关口径）：

1. 4f Present() 剩余块：`hwRtResolve_`/DSV 脏槽回读分支完整收尾；Present 产出帧前调 `ResolveDepthSlotsIfDirtyLocked()`；失败粘性回退 CPU，不触发整卡 OnDeviceLost。
2. 4g 其余 CPU 读回/接管边界：`ClearFramebuffer`、`ConsumeLocalToHostBytes`、`ReadVram`、`WriteVram`、`SnapshotVram` 各自补 DSV 脏槽回读/失效对齐（完整函数体）。
3. DSV acquire/bind 闭环：在 `OMSetDepthStencilState` 之前按 `zbp/zbw/zpsm/width/height/vramWriteEpoch` 调 `AcquireDsvSlot`，成功则 `OMSetDepthStencilView(dsv, 0)`；失败/粘性回退落 CPU；格式探测 D24S8/D32_FLOAT；槽复用/LRU/失效口径对齐现有 `InvalidateVramCache`。
4. zDiff=286 根因修正：按你上一条裁决（dsTwoSum/dsTwoProd 缺 `precise` 致 FXC 消元退化、`DsToUint32` 钳位 2^32 误判、边覆盖截断）给出 HLSL `gs_uav_ps.hlsl`/`gs_uav_common.hlsl` 对应完整补丁（含 `precise` 限定符、钳位常量、zOld 读取/掩码极性、边覆盖口径）。
5. F_ZWrite edgeDiff=506 根因修正：补齐边覆盖全 bbox / `w<0` 丢弃与 CPU `v2` 基准 `denom/winding/kEdgeEpsilon=1e-4` 对齐的后端/HLSL 补丁；默认关行为必须与现状一致（fallback=1 diff=0）。
6. 比较夹具 `=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===` 完整落位版：include 按 HEAD PRIVATE 目录（`include/` + `src/lib/gs/dx11`）；覆盖 I_Z32、F_ZWrite、Z24 1:1、Z32 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关回归；断言与预期数字写明（不臆造 PASS；未达标标待真机复测）。
7. 自检断言、编译命令、默认关回归口径。

注意：围栏必须成对闭合；每个完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁给完整函数体。
