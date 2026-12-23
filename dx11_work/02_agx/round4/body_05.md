# Q5：DX11 精确脏页性能——逐像素 TargetPixelOffset 改页集合快速求法

## 现状
`EstimateTargetPagesPrecise(baseBlocks, fbw, psm, bbox)` 当前对 bbox 内每个像素调用 `GSMem::TargetPixelOffset(psm)` 求字节偏移再 `pageOfOffset` 置位。全屏大图元约 28.7 万次/帧，在 i3-4170 上构成性能阻断。
现状函数原文（`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` 67–93 行）：

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>

## 对齐基准（仓库 swizzle 闭式）
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_memory.h>>>

## 请给裁决与完整补丁

1. **页集合闭式快速求法**：按 CT32 / CT24 / CT16 / CT16S / Z32 / Z24 分别给出"像素 (x,y) → 页号"的位分解公式（对照上面 addrPSMCT32/addrPSMCT16Like 中的 page 项：`block>>5 + (y>>k)*pagesPerRow + (x>>6)`，k 按 PSM 取 5 或 6；CT24/Z24 对照仓库口径补齐）。
2. **bbox 到页集的采样算法**：不必逐像素。给出两种可落地算法并取舍：
   - a) 页步长采样：x 方向按页宽（CT32/CT16 均 64px）、y 方向按页高（CT32 32px / CT16 64px）采样边界点，覆盖页集合；
   - b) 8×8 块 / 列 swizzle 闭式：直接由 bbox 角点与步长枚举受影响页；
   证明不漏标脏：swizzle 只在页内重排块/列，页号由 `(x>>6, y>>k, block>>5)` 决定，故同一页内像素不会因块交换落到其他页；给出反例边界（跨页边界、fbw 行宽、fbp 非 0）的处理。
3. **C++ 伪代码/补丁**：替换 `EstimateTargetPagesPrecise` 的完整函数体（含 `pageOfOffset` 口径保持一致；GSDx11PageSet 接口以仓库 `gs_dx11_pages.h` 为准）；保留旧逐像素法作为开关回退（config 字段/env 名/默认值）；快速法结果与逐像素法必须等价。
4. **等价性自检用例思路**：固定图案（棋盘/斜带/各 PSM 边界坐标），对比快速法页集与逐像素法页集的差集/并集；列出必须覆盖的边界（x=63/64、y=31/32、y=63/64、fbp!=0、fbw 非 1、bbox 裁剪到 scissor）。

约束：不引入游戏特化；快速法只允许多标脏（保守），禁止漏标；补丁可对照现有接口落地。
