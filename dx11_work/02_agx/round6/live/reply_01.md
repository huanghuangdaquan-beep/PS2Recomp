生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 整理源码中的几何分析
模型输出:
### 结论先给（根因定位与裁决）

`A_Solid` 253 像素残差（`cpuOnly=253, dxOnly=0, bothSame=547, firstDiff=(138,102), cpuOnlyBbox=[114,102..138,138]`）的根因是**主因（解释全部 253/253 像素）+ 次因（潜在边容差缺陷，一般斜边三角形必现）的叠加**：

1. **主因（占 `A_Solid` 253/253 像素）：VS 与 IA 拓扑/顶点数错配，导致右下半个 `g_bbox` 被硬件光栅器直接截断。**
   - `gs_uav_vs.hlsl` 的 `vsMain` 忽略 `vin.pos`，按 `SV_VertexID` 的 bit0/bit1 展开 `g_bbox` 的 4 个角点（原本配合 `TRIANGLESTRIP` + `Draw(4, 0)` 生成完整轴对齐矩形 `[100,141] × [100,141]`）。
   - 但 `gs_dx11_backend.cpp` 的 `BindAndDrawBatch` / `BindAndDrawGroup` 在 P0-2 / R2-3 改造中被改成了 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST` + `ctx->Draw(3u, 0u)`（只发 `vid = 0, 1, 2`）。
   - 结果 D3D11 硬件光栅器只画出了包围盒的**左上直角三角形** `(100,100)-(141,100)-(100,141)`，丢弃了第 4 顶点 `(141,141)`。该半盒斜边方程为 $x + y = 241$，且作为右下边界被 D3D11 **top-left rule** 排除，因此只有满足 $p_x + p_y < 241$ 的像素能进入 `psMain`。
   - 顺带定位到合批隐藏缺陷：`BindAndDrawGroup` 在 `count > 1` 时也只向 `GsDrawCB` 写入了 `first.batch` 的单个三角形与 `bbox`，后续图元在 M1 UAV 路径下会被全部误画成第一个三角形。
2. **次因（`A_Solid` 贡献 0 像素，但
WebChannel 会话已建立并关闭 (SID=lOvUhT...YKVQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_03fdde57a07b6b2a requestId=r_21cc40f3e5704913 responseId=rc_88370ea2f49ea306
生成遥测: 出 430 tok · 解码 3.4 t/s (峰值 94) · 端到端 1.5 t/s · 首字 111.4s · 总 281.5s
