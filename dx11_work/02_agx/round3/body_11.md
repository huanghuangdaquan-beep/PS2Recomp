# 本轮交付：DX11 修复 #2 —— 同状态图元合批，去掉单三角形 `Draw(4,1)`

对照当前 `gs_dx11_backend.cpp`，给出可落地补丁（完整替换或逐文件 diff）。

## 现状（逐字引用，作为修改基线）

- `Submit` 对放行图元 `pending_.push_back(PendingBatch{batch, bm, box})`；`FlushPending` 逐个 `BindAndDrawBatch`。
- `BindAndDrawBatch` 为每个图元从顶点环分配 4 顶点、常量环 1 槽，最后 `ctx->Draw(4u, 0u); // 单图元 bbox 四边形`（backend.cpp 530）。
- 实测量级（资料口径，不写成你自己的实测）：`avgBatch=1.044`，约 97% 图元因 bbox 相交被单独 Draw，Draw 约 3.3 万次/帧。

## 修复要求

1. **顶点环累积 + 同状态合并**：一批/一帧内把多个同状态图元累积进顶点环，按完整状态键（第 E.2：fbp/fbw/fpsm/scissor/zbp/zpsm/zte/ztst/zmask/ate/atst/afail/abe/alphaKind/.../tex 配置）分组，合并成一次或极少次 Draw（批量顶点，必要时 `DrawInstanced`）；任一状态变化先 flush 再开新批。
2. **硬件光栅不拆批**：HW_RT 路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批（第 E.3）；仅 UAV 软路径保留冲突拆批。
3. **scissor 掩码剔除**：bbox 覆盖的像素按 scissor 掩码正确剔除；退化/屏外图元不进环。
4. **环安全**：沿用环形缓冲安全边界（范围/16B 对齐/回绕/GPU 未完成读取覆盖/WRITE_NO_OVERWRITE/设备丢失）；溢出走 spill 缓冲，不得越界。
5. **状态与绑定去重只做参数级**（第 E.8）：program/VAO/缓冲/prelude 参数没变才跳过重复 setter；不要做整条管线状态缓存跳过。
6. 给出合批判定、顶点打包、常量槽复用、Draw 发射的具体代码；目标 avgBatch 1.044 → 15~50+（设计目标，不写实测数字）。不能落地的部分标「待实测 / 未验证」。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。
