# Q1 · Z32 深度收尾 + F_ZWrite 506 修复（DX11，按 HEAD 接口）

## 背景与现状（round9 已落地，勿推倒重做）

HEAD 已落 `gs_dx11_non_indexed_tex.{h,cpp}`、`gs_dx11_depth_target.{h,cpp}` 与 eval/backend/HLSL 接线；`PS2X_DX11_Z32_DEPTH=1` 下 I_Z32 `accepted=1 fallback=0` 但 **zDiff=286**；`F_ZWrite` 开启态 **edgeDiff=506**（默认关为 fallback=1 diff=0，默认关不受影响）。

已核实的未闭环点（`round9_impl_report.md` §13.3）：
- `GSDx11DepthTarget::AcquireDsvSlot` / `ResolveDirtySlotsToHostVram` 在 `gs_dx11_backend.cpp` 流程中**从未被调用**；DSV 槽生命周期与 host 回读未接入 Submit/Resolve/Present；`depthTarget_` 目前只做能力探测/门控/`InvalidateVramCache`。
- Z32 仍走 M1 UAV 整数 Z 写，`zbp<<5` / `DsToUint32` 路径尚有 286 像素 Z 差。
- 夹具 `tests/gs_dx11_q5_compare_test.cpp`（round9 抽取件）未落位编译；其 include 路径为 `lib/gs/dx11/gs_dx11_depth_target.h`，需按 HEAD PRIVATE include 目录适配。

## 交付要求（先结论后完整代码；新路径默认 0 开关，env 名+字段+默认值+读取落点齐全）

### ① DSV 槽生命周期接入 Submit/Resolve/Present 完整补丁

按 HEAD `GSDx11DepthTarget` 现有签名（见嵌入头）接线，给 `gs_dx11_backend.h/.cpp` 完整函数级补丁：
- **acquire/bind**：Submit 或渲染目标绑定点，按 `zbp/zbw/zpsm/width/height/vramWriteEpoch` 调 `AcquireDsvSlot`；DSV 绑定到当前上下文；记录槽 dirty。
- **释放/回读**：Resolve（`Sync`/拉取）与 Present 前，按 fence 同步口径调 `ResolveDirtySlotsToHostVram()` 把脏 DSV 槽回读并按 PS2 Z24 swizzle 写回 hostVram（保留高 8 位）；槽 LRU 淘汰/失效口径对齐现有 `InvalidateVramCache`。
- **fence 同步**：DSV 写入与回读之间的 GPU 顺序同步（复用现有 fence/PullGpu 口径，不新增独立阻塞线程）。
- **门控与粘性回退**：`PS2X_DX11_Z32_DEPTH` 默认 0；模块 `StickyFallback()` 或探测失败时回退 CPU 精确路径，不触发整卡 OnDeviceLost；格式探测 D24S8（R24G8_TYPELESS/D24_UNORM_S8_UINT/R24_UNORM_X8_TYPELESS）与 D32_FLOAT（R32_TYPELESS/D32_FLOAT/R32_FLOAT）。
- 明确：DSV 路径默认仅承接 Z24（1:1 精确映射）；Z32 超 24 位尾数有损，M1 UAV 整数 Z 路径保留；反深度归一化未完成前仅放行 ZTST==1(ALWAYS)，GEQUAL/GREATER 不套用。

### ② zDiff=286 根因修正

定位 286 像素 Z 差根因（候选：DSV 槽未 acquire/绑定导致深度未写；UAV `zbp<<5` 页偏移/swizzle 错位；`DsToUint32` 映射位口径；ZMSK/date/datm 极性；未写 lane 被覆盖）。给根因一句话 + 落点 file:line + 最小修正补丁；修复后期望 I_Z32 用例 zDiff 归零或给出可解释的残余边界差。

### ③ F_ZWrite edgeDiff=506 根因与修正

定位开启 F_ZWrite 后 506 边缘/像素差根因（候选：ZMSK 禁写极性被反转；深度写未经过 DSV；ZBUF 宽度/页宽与 RT 尺寸不一致；date/datm 目标 Alpha 测试串到深度路径）。给根因 + 修正补丁 + 断言口径；默认关行为必须与现状一致（fallback=1 diff=0）。

### ④ 比较夹具落位版

给 `=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===` 完整落位版：include 路径按 HEAD PRIVATE include 目录（`runtime/gs/dx11/...`）；覆盖 I_Z32_WriteTest、F_ZWrite、Z24 1:1 映射、Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关行为；断言与预期数字写明（zDiff/edgeDiff 达标口径；未达标时标注待真机复测，不臆造 PASS）。

### ⑤ 验证口径

给自检断言、编译命令（CMake 目标/离线批）、默认关回归必须与现状一致的说明；禁止游戏名/特定地址/图元/纹理尺寸特化；保留 CPU/手写回退。

## 嵌入源码（核对用，禁止照抄旧 ABI）

<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:dx11_work/02_agx/round9/code_q5/ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp>>>
