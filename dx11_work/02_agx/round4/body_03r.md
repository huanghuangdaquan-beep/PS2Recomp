# Q3 续问（上轮在 `GSDx11BatchVertexRing::Upload` 函数体中段截断，围栏未闭合）

请从截断处继续，不要重复已给内容：
1. 补完 ring Upload / spill 上传、实例化盒 IB、Draw/DrawIndexed/DrawIndexedInstanced 发射部分；
2. 继续给出 batcher 与现有 `FlushPending/BindAndDrawGroup` 的共存合入方案（config 字段 `useBatcherV2`、env 名、默认值、Submit/Flush/Sync 分流、设备丢失回退顺序、统计归并）；
3. 保序口径复核结论（UAV 全对 bbox 拆批保留、HW_RT 前提）。
所有 `=== FILE:` 围栏必须闭合，函数体完整不省略。
