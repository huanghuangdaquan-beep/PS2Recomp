# Q5（R6-D7）CPU 后端脏行读侧接线（Q6a：簿记持久化 + Present 行级解码）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准；行号以贴入文件为准）

- **写侧记账已在**（`gs_cpu_backend.cpp`）：
  - `1902-1905` 建 `GSCpuDirtyPresentCache`；`1922-1944` `MarkFrameRowsDirty`；`2123-2124` `MarkSinglePixelDirty`；`3908-3913`、`4136-4137` 帧行脏标记。
  - 缓存类 `gs_cpu_dirty_present.h`：`LoadCpuDirtyPresentEnabledFromEnv()`（env `PS2X_CPU_DIRTY_PRESENT`，默认 false）、`GSCpuDirtyPresentCache`（双 slot、`GSDirtyScanlineMask`、dirtyPages 投影、`BeginPresentSlot`/`GetLastPresentDirtyRowBand`/`InvalidateAll`）。
- **读侧未接**：`gs_cpu_backend.cpp:4302-4304` 仍用 `thread_local GSCpuBackend snapshotBackend; Initialize(snapshot...)` 全新后端从整缓冲呈现；本轮源码未见读侧调用脏行缓存取脏行的点。簿记随 `snapshotBackend` 重建清空，跨帧不保留。
- **前置闭环（R6-6）**：`UploadImage` / Local→Local 写入路径（`2110-2111`、`4111-4114`）需补脏标或 `InvalidateAll()`；否则写侧漏标，读侧行级解码会出残影。
- round5 Q6a 裁决（参考回执）：簿记移持久状态（活后端成员/独立持久对象），`PresentFromLocalMemory` 只读簿记做行级解码，不随 snapshotBackend 重建清空；`PS2X_CPU_DIRTY_PRESENT=0` 旧全帧解码路径不变；pixel_match 自检通过后再改默认 1；给 i3-4170 帧解码行数/耗时采样对照口径。
- 目标硬件：i3-4170（2C4T）无 AVX-512；CPU 后端基线计数需先存档再 A/B。

## 要回答的问题（逐条先结论后完整代码，补丁可对照现有签名落地）

### ① 簿记持久化改造
- 把 `GSCpuDirtyPresentCache`（或等价簿记）从 `thread_local snapshotBackend` 临时态提升为持久状态：活后端成员，或独立持久对象（按现有后端构造/Reset/Shutdown 生命周期说明挂载点）；说明 snapshot/回放比对路径下簿记如何不被重建清空，又在 Reset/设备失效/全帧失效时正确 `InvalidateAll()`。
- 给出 `gs_cpu_backend.h` 成员声明、`gs_cpu_backend.cpp` 构造/Reset/Shutdown/Initialize 落点的完整补丁；头文件 include 不省略。

### ② 读侧行级解码接线
- `PresentFromLocalMemory`（及 `4302-4304` 所在 Present/Snapshot 路径）改为：经 `BeginPresentSlot(key, outRowsToDecode)` 取本次需解码行集，只拷/只重绘脏行；未脏区域保留上一帧 slot `rgba` 内容。
- 单像素脏标记（`MarkSinglePixelDirty`）与整行脏标记在读侧如何合并成最小重绘矩形（band y0/y1）；dirtyPages 跨别名投影到行的口径沿用 header 现状，指出需修正处。
- 完整函数体/完整替换片段：Present 读侧主函数、行级拷贝/解码 helper、slot 回写与清位顺序；标明与现有全帧解码路径的分派点。

### ③ 写侧漏标闭环（R6-6）
- `UploadImage` / Local→Local 拷贝路径（`2110-2111`、`4111-4114`）补脏标的落点与做法：按写入矩形 `MarkFrameRowsDirty`，无法界定矩形时 `InvalidateAll()`；给出两处完整补丁。

### ④ 隔行场与一致性边界
- 脏行粒度与显示 SMODE2 隔行场（INT=1/FFMD=0）如何对齐：交替场读哪几行；header 现状 `interlaceMode==1` 回退全帧的口径是否足够，指出残余风险。
- 读侧只拷脏行时，缓冲未脏区域旧内容如何保证仍是上一帧一致画面；双缓冲 FBP A/B 交替、key 不匹配换槽时的首帧全量兜底。
- 与 R6-D5 DX11 镜像增量共享脏页/行口径的边界（只给口径结论，不展开 DX11 补丁）。

### ⑤ 开关、验收与风险
- 新读侧开关：env/配置字段名 `PS2X_CPU_DIRTY_PRESENT_READ`（默认 0）；与既有 `PS2X_CPU_DIRTY_PRESENT`（写侧簿记，默认 0）的关系（读侧开启是否要求簿记开启）；字段定义、默认值、读取落点。
- 验收：脏行漏标 → 残影、脏行口径与显示行不一致 → 半高分辨率的判据；i3-4170 帧解码行数/耗时采样对照口径（全帧 vs 行级）；自检 pixel_match 通过前不翻默认 1。
- 风险：跨帧脏行叠加漏清、slot 驱逐丢历史、interlaced 场误判；回退到全帧解码路径的条件。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧全帧路径零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留能力探测与旧路径回退。

## 现状源码与参考回执 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/gs_cpu_backend.h>>>
<<<FILE:dx11_work/02_agx/round5/live/reply_06.md>>>
