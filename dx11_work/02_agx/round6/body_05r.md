# 续问（Q5）：上一条回复在"补丁 2：`gs_cpu_backend.cpp` 构造/Initialize/Reset/Shutdown 落点"的 `ResetUnlocked()` 函数体处中断于 `m_cl`（代码未完），后续 ②③④⑤ 节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- ① 簿记持久化结论；补丁 1（`gs_cpu_backend.h` 成员声明/include）已完整；补丁 2 起头：`GSCpuBackend()`/`~GSCpuBackend()`/`InitializeNow`/`ResetNow` 汇入 `ResetUnlocked()`，析构先停线程再释放成员；需完整替换 `ResetUnlocked()`，并在 `CaptureFrameNow` 处替换为带增量交接的实现、新增两个辅助函数。

请补齐以下内容，不要省略 include/成员/常量/注释：

1. **续完补丁 2**：从被中断的 `ResetUnlocked()` 函数体继续，给完整函数体（簿记成员在 Reset/Shutdown/失效时 `InvalidateAll()` 的口径）；`CaptureFrameNow`（即 `PresentFromLocalMemory` 读侧路径）增量交接完整实现；两个新增辅助函数完整签名与函数体。
2. **② 读侧行级解码接线**：经 `BeginPresentSlot(key, outRowsToDecode)` 取本次需解码行集，只拷/只重绘脏行；未脏区域保留上一帧 slot `rgba`；单像素脏标记与整行脏标记合并成最小重绘矩形（band y0/y1）；dirtyPages 跨别名投影到行的口径与需修正处；完整函数体/完整替换片段与分派点。
3. **③ 写侧漏标闭环（R6-6）**：`UploadImage` / Local→Local 拷贝路径（`2110-2111`、`4111-4114`）按写入矩形 `MarkFrameRowsDirty`，无法界定矩形时 `InvalidateAll()`；两处完整补丁。
4. **④ 隔行场与一致性边界**：脏行粒度与 SMODE2 隔行场（INT=1/FFMD=0）对齐，交替场读哪几行；header 现状 `interlaceMode==1` 回退全帧口径是否足够；未脏区域旧内容一致性；双缓冲 FBP A/B 交替、key 不匹配换槽首帧全量兜底；与 R6-D5 脏页/行口径边界。
5. **⑤ 开关、验收与风险**：读侧开关 `PS2X_CPU_DIRTY_PRESENT_READ`（默认 0）与既有 `PS2X_CPU_DIRTY_PRESENT`（写侧簿记，默认 0）的关系（读侧开启是否要求簿记开启）；字段定义、默认值、读取落点；残影/半高分辨率判据；i3-4170 帧解码行数/耗时采样对照口径；slot 驱逐/跨帧漏清风险与回退全帧解码条件；pixel_match 自检通过前不翻默认 1。

交付格式不变：完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点与完整函数体；新路径默认关，旧全帧路径零改动；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
