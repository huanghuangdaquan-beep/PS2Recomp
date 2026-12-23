# Round11 Q5 · CT16 / CT16S 默认关残留 DIFF：HEAD linear 占位还是自检期望错误？

## 实测与目标

DX11 compare 自检（`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`，最新日志 `round10_reg_dx11_compare_selfcheck.txt`）：
- `G_CT16` colorDiff=**1154**；
- `H_CT16S` edgeDiff=**1198**；
- 运行时 `PS2X_GS_SWIZZLE_C16=0`、`PS2X_DX11_Z32_DEPTH=0`（Z32/特殊 swizzle 均关，走默认路径）。

需要给出**归因证明或最小修复**，并明确这是：
1. HEAD DX11 对 CT16/CT16S 仍使用 linear/未实现占位（纹理上传、页布局、swizzle、CLUT/CSA 或颜色转换不一致）；
2. 还是自检用例的几何/像素/期望值/格式字节序/行 stride 设定与真实 PS2 语义不符；
3. 或是默认关开关没有真正隔离某条已实现但未经真机验证的路径（若如此，应保持默认关并给出关闭后的可复现差异/降级结论，而不是强行改期望值）。

## 必须回答

1. 对照 CPU 后端与 `ps2_gs_psmct16.h`：CT16（16-bit color，RGBA5551/RGB565 等以实际 PSM 定义为准）与 CT16S 的存储格式、页/列/行 swizzle、字节序、alpha/color mask、depth/framebuffer 与纹理采样差异；给精确 file:line、公式和与实测像素分布（1154/1198 个差异）的对应推断。
2. 定位 DX11 路径：`gs_dx11_eval.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_non_indexed_tex.{h,cpp}`、HLSL（`gs_v2_*`/`gs_uav_*`）、`gs_dx11_clut_state.cpp`、`gs_dx11_config.*` 中是否存在 CT16 专用格式/转换；说明当前 D3D 格式（如 DXGI_FORMAT_B5G6R5_UNORM/B5G5R5A1_UNORM）、CPU 期望格式与 PS2 位域是否一致。
3. 若为实现缺陷：给**增量**函数级补丁/完整文件；新行为默认 0 开关（env+字段+默认值+读取落点），失败或不支持时回退 CPU 精确路径；不改变其他 PSM 与 Z32/CLUT 既有行为。
4. 若为自检用例错误：给测试增量（修正数据生成、期望、stride、裁剪/坐标、字节序或 flush/sync），但**不得通过把阈值放大或删除断言制造 PASS**；若差异源于真机未确认的硬件行为，给“待真机/PS2 参考数据”的明确标记与最小复现 dump（前 N 个差异像素、坐标、CPU/DX 解码值、帧尺寸）。
5. 给编译/运行命令、环境变量矩阵（默认、`PS2X_GS_SWIZZLE_C16=1` 若仍存在、相关 Z32/edge/CLUT 开关）、预期数字与未完成项。

## 前情

round10 已处理 CT32/Z32/F_ZWrite/CLUT 与 DX11 compare 回归；本轮日志仍是 CT16/CT16S 残留。若 round10 抽取补丁中已有 CT16 相关修改，请在复核当前 HEAD 后去重；没有合入的补丁需标注“未验证/可能过时”，不得视为已修复。

## 子代理1 审计补充（最新裁决方向）

- 默认关时：GPU DX11 路径对 C16/CT16 走 **linear 地址占位**，而 CPU 后端按 **GSMem swizzle** 访问；同时 DX11 eval 可能没有显式的 C16 不支持/拒绝门，导致“被接收但布局错误”的脏 diff。请优先核实这一因果链。
- 建议新增明确的 `enableSwizzleC16`（或与现有 C16 swizzle 开关同名的配置项；以 HEAD 实际字段为准）与**拒绝原因/回退计数**：默认关时 G/H 用例在 DX11 侧显式回退 CPU 精确路径（并在日志/统计中标记 `unsupportedC16Layout` 或等价原因），不得静默用 linear 布局参与像素比较。
- **不应默认开启 C16 swizzle，也不应修改 CT16/CT16S 断言或阈值**；若要实现 GPU swizzle，需要独立开关、逐像素等价测试和真机复核。当前轮次的保守目标是：默认关行为可解释、CPU 回退计数正确、比较结果不再把“未实现的 GPU 布局”误报为渲染器 bug；若实测证明 CPU 基准自身错误，再按证据给测试修正。

## 嵌入源码

<<<FILE:dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp>>>
<<<FILE:dx11_work/03_impl/round10_reg_dx11_compare_selfcheck.txt>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_memory.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_common.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:dx11_work/02_agx/round10/code_q1/ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp>>>
