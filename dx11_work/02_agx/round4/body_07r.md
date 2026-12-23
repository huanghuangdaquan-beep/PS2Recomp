# Q7 续问（第 3 节 VIF1 裁决在第一条 bullet 后截断）

从截断处继续补完第 3 节：
1. `ProcessVif1DirectPayloadSafe` 不接线的理由与现状解释循环内联口径对照（仓库 `ps2_vif1_interpreter.cpp` 已内联的 R15 语义、IMAGE 欠账兑现点、旧顶块吞字隔离开关）；
2. FLUSH / FLUSHE / FLUSHA 严格分流在无异步 VIF1 worker 下的裁决：现状内联同步等待是否即精确语义；`ExecuteVif1FlushCommandSafe` 的 worker-queue 回调将来接入点；
3. `ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h` 是否同批接线（裁决：接/不接 + 原因 + 将来异步 worker 引入时的接入点）；
4. 若有补丁，用 `=== FILE:` 围栏闭合；无补丁则给文字结论。
