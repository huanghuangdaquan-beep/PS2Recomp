生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写关于第三部分完整内容的完整续写
模型输出:
## 第 3 节补完：VIF1 安全分流与守卫头裁决

### 总体结论
- `ProcessVif1DirectPayloadSafe`：**不接线**，现状解释循环内联处理即可，守卫头预留。
- `ExecuteVif1FlushCommandSafe`（`FLUSHE / FLUSH / FLUSHA` 严格分流）：**不接线**，无异步 worker 下现状 `continue`（no-op）即是精确同步语义，守卫头预留。
- `ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h`：**均不同批接线**，保持落树预留，待未来引入异步 VIF1/VU1 worker 时同批落地。
- **本节无代码补丁**：`ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp` 现状已满足 R15 正确性与旧路径回退要求，不作多余改动。

### 1) `ProcessVif1DirectPayloadSafe` 不接线的理由与现状内联口径对照

| 语义项 | 仓库 `ps2_vif1_interpreter.cpp` 现状（已内联） | `ProcessVif1DirectPayloadSafe` 包装方案 | 对照结论 |
| :--- | :--- | :--- | :--- |
| 旧顶块吞字隔离 | 主循环顶部用 `LegacyPendingImageEnabled()` 门控，仅当显式设置 `PS2X_VIF1_LEGACY_PENDING_IMAGE=1`（默认 OFF）时才吞后续 qword；默认 OFF 时两次 `DIRECT/DIRECTHL` 间的 `NOP / UNPACK / MSCAL / FLUSH` 正常执行。 | 要求删除主循环顶部吞块。 | 现状已完整实现 R15 语义且自带 env 回退开关。 |
| IMAGE 欠账兑现点 | 仅在 `opcode == VIF_DIRECT \|\| opcode == VIF_DIRECTHL` 分支内执行：若 `m_vif1PendingPath2ImageQwc != 0u`，先从当前载荷开头切 `settleQw = min(m_vif1PendingPath2ImageQwc, qwCount)` 构造合成 `FLG=2`（`kGifFmtImage`）GIFtag（仅欠账清零时置 `EOP=1`），经 `submitGifPacket(GifPathId::Path2, ..., true, m_vif1PendingPath2DirectHl)` 兑现，清零时同步复位 `m_vif1PendingPath2DirectHl = false`。 | 在 DIRECT 内调用 `imageDebt.ConsumeContinuationInDirect(qwCount)` 并通过 `submitSyntheticImageFn` 回调提交。 | 逻辑 1:1 等价，且现状原生保留 `m_vif1PendingPath2DirectHl` 状态，无需额外穿透 `callbackCtx`。 |
| 剩余载荷与新欠账记账 | `remainQw = qwCount - settleQw` 大于 0 时直接 `submitGifPacket(GifPathId::Path2, ...)`，随后调 `pendingGifImageQwc()` 扫描未完结的 `FLG=2/3` IMAGE 欠账并写回 `m_vif1PendingPath2ImageQwc` / `m_vif1PendingPath2DirectHl`。 | 通过 `submitGifPacketsAndReturnRemainingImageQwcFn` 回调返回剩余欠账再 `RecordRemainingImageQwc`。 | 现状直调无间接跳转，且避免 `m_vif1PendingPath2ImageQwc` 与 `Vif1Path2ImageDebt` 双份状态漂移。 |
| 诊断追踪环 | 无热路径写入开销。 | 每次 DIRECT 调用 `traceRing.Record(...)`。 | 当前无异步竞态问题，不应在热路径无条件写入 trace ring。 |

### 2) `FLUSH / FLUSHE / FLUSHA` 严格分流在无异步 VIF1 Worker 下的裁决

- **当前架构下 `continue`（no-op）即精确语义**：
  - `VIF_MSCAL / VIF_MSCALF / VIF_MSCNT` 同步调用 `m_vu1MscalCallback` / `m_vu1MscntCallback`，返回前 `VU1Interpreter::run()` 已执行完毕并调用 `flushPipelines()`（包括所有 `XGKICK` -> `GifPathId::Path1` 提交完成）。
  - `VIF_DIRECT / VIF_DIRECTHL` 同步调用 `submitGifPacket(GifPathId::Path2, ...)`，返回前 PATH2 已完成提交。
  - PATH3 同步提交（受 `VIF_MSKPATH3` 遮蔽的包在解除遮蔽时由 `flushMaskedPath3Packets()` 同步排空）。
  - 因此在无异步 VIF1 worker、无异步 VU1 线程的现状下，`ExecuteVif1FlushCommandSafe` 的三个回调（`waitVu1` / `waitPath1And2` / `waitPath3`）的精确等价语义全部是 **no-op**。**严禁**在 VIF1 解释循环中引入任何自旋忙等。
- **将来引入异步 VIF1/VU1 Worker 时的接入点**：
  - 新增总开关 `PS2X_VIF1_ASYNC`（默认 `0` / OFF），仅在开启异步 worker 时于 `opcode == VIF_FLUSHE || opcode == VIF_FLUSH || opcode == VIF_FLUSHA` 分支调用 `ExecuteVif1FlushCommandSafe`；
  - 三个回调必须绑定到基于条件变量或栅栏的阻塞等待（禁止自旋）：
    - `waitVu1ViaWorkerQueueFn` -> `vu1Worker.WaitIdle()`（`FLUSHE`、`FLUSH`、`FLUSHA` 均触发）；
    - `waitGifPath12ViaWorkerQueueFn` -> `gifArbiter.WaitPath12Idle()`（`FLUSH`、`FLUSHA` 触发）；
    - `waitGifPath3ViaWorkerQueueFn` -> `gifArbiter.WaitPath3Idle()`（仅 `FLUSHA` 触发）。

### 3) `ps2_vif1_path2_guard.h` 与 `ps2_runtime_arbiter_guard.h` 同批接线裁决

| 守卫头 | 裁决 | 不接线原因 | 将来异步 Worker 引入时的接入点 |
| :--- | :--- | :--- | :--- |
| `ps2_vif1_path2_guard.h` | **不接（预留）** | PATH2 IMAGE 欠账仅在 `DIRECT/DIRECTHL` 兑现的语义已由 `ps2_vif1_interpreter.cpp` 内联落地；`Vif1FlushWaitSpec` 与 `Vif1IsolatedTraceRing` 在同步单线程下无实际并发需要。 | 引入异步 VIF1 worker（`PS2X_VIF1_ASYNC=1`）时，在 `PS2Memory` 内以 `Vif1Path2ImageDebt` 替换裸成员 `m_vif1PendingPath2ImageQwc`，并挂接受 `PS2X_VIF1_TRACE_RING=0`（默认 OFF）控制的 `Vif1IsolatedTraceRing` 与 `ExecuteVif1FlushCommandSafe`。 |
| `ps2_runtime_arbiter_guard.h` | **不接（预留）** | 该守卫面向多生产者线程（EE PATH3 / VIF1 worker PATH2 / VU1 worker PATH1）并发提交到 GIF arbiter 的时序与互斥保护；当前全链路单线程按序调用 `submitGifPacket`，接入只会在高频提交路径徒增锁/原子开销。 | 与 `ps2_vif1_path2_guard.h` 同批，在引入异步 VU1/VIF1 worker 后接入 `PS2Memory::submitGifPacket` 及 `ps2_gif_arbiter` 的 PATH1/PATH2/PATH3 仲裁入口，受 `PS2X_VIF1_ASYNC=0`（默认 OFF）门控，关闭时保持零开销单线程直通路径。 |

### 4) 补丁结论
本节裁决为**全部维持现状内联实现、两枚守卫头继续预留**，无需修改 `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp` 或其他 VIF1/Arbiter 源文件，故无代码补丁输出。
WebChannel 会话已建立并关闭 (SID=0uyUz7...OTXw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_0a0bcd3d0dd2e87a requestId=r_6584c78f87cdca74 responseId=rc_c32c3232394eccce
生成遥测: 出 1.6K tok · 解码 129.5 t/s (峰值 171) · 端到端 37.6 t/s · 首字 27.1s · 总 43.4s
