# Q3：DX11 batcher 合入——TRIANGLESTRIP 改 TRIANGLELIST + 与现有 FlushPending 二选一/共存方案

> 说明：r3code 三个文件本次已完整贴入（上一会话因路径解析缺失）。请直接基于贴出的源码产出补丁；若单轮输出装不下，优先保证 batcher.h/.cpp 的 LIST 改造补丁与 config 开关围栏完整，合入方案文字可在后续续问补齐。

## 现状
round3 取码的 batcher（reply_11）：HW_RT 路径已绑 TRIANGLELIST，但 **UAV 软路径仍绑 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP`**（见 `gs_dx11_backend.r11.cpp` 拓扑接线行）；STRIP 跨图元桥接会把相邻图元的连接点误当三角形顶点，违反 P0-2 保序修复口径。
当前仓库 `gs_dx11_backend.cpp` 已有自写合批：`DrawStateSig` / `MakeDrawStateSig` / `FlushPending` / `BindAndDrawGroup`（TRIANGLELIST，每图元 3 顶点，同状态签名连续合批；UAV 软路径按 bbox 全对相交拆批，HW_RT 不拆批）。

## 待贴源码
### round3 取码 batcher（拟合入对象）
<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h>>>

<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp>>>

<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.r11.cpp>>>

### 当前仓库 DX11 后端（现有 FlushPending 路径）
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>

### 现有配置开关
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h>>>

## 请给裁决与完整补丁

1. **batcher 改 LIST**：
   - UAV 软路径拓扑由 STRIP 改 LIST；给出每图元顶点展开口径（LIST 下每图元独立 3 顶点，strip 桥接顶点如何去除/退化）；若用索引缓冲（IB）方案更省带宽，给出 IB 布局与 `DrawIndexed` 发射；两方案取舍写清楚（HD4400 / i3-4170 / DDR3-1333 口径）。
   - 顶点环形缓冲、实例化盒（UavInstanceBox / DrawInstanced）、溢出 spill 路径在 LIST 下的顶点数/索引数换算修正；列出所有受影响的常量（每批顶点数、primCount、Draw 顶点数）。
   - 补丁文件用 `=== FILE:` 围栏，给完整函数体，不省略。

2. **与现有 FlushPending 的合入方案**：
   - 评估 batcher 与现有 `FlushPending/BindAndDrawGroup` 的重叠：状态键字段、拆批规则、环形上传、状态去重哪些已等价、哪些 batcher 更全/更旧；
   - 给最小合入方案，三选一明确推荐：① 完全替换现有路径；② 共存（新 config 开关 `useBatcherV2`，env kill-switch，默认走现有 FlushPending）；③ 抽取公共层；
   - 共存方案下：后端成员如何持有两套队列、Flush/Submit/Sync 边界如何分流、设备丢失回退 CPU 的顺序、统计与诊断如何归并；旧路径必须保留可回退。
   - 新配置字段写入 `GSdx11Config`（字段名、默认值、env 名、注释）；现有 `enableBatching` / `sameStateBatching` / `enableHwRt` 与新开关的关系写清楚。

3. **保序口径复核**：UAV 软路径 bbox 全对相交拆批（非仅相邻比较）在 LIST 展开后是否仍然成立；HW_RT 跨重叠合批的前提（ROP/Early-Z 保序）在两条路径下分别标注。

约束：不引入游戏特化；任何新路径失败即保序回退 CPU；补丁可对照现有接口签名落地。
