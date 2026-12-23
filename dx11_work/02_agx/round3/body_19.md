# 本轮交付：P2 排查结论 —— VIF1 DMA 卡死根因假设与补丁建议（结合当前仓库源码）

请先阅读以下当前仓库文件，再给结论（不要只凭经验清单）：
- `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`
- `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h`
- `ps2xRuntime/src/lib/Kernel/Stubs/DMA.cpp`
- `ps2xRuntime/src/lib/Kernel/Stubs/EeScheduler.cpp`
- `ps2xRuntime/src/lib/ps2_runtime.cpp`

## 已核实经验条目（作为排查输入，结论需对照源码复核）

### 已钉死根因：pending-image 误吞指令流（R2-36..42）
- `processVIF1Data` 主循环顶部 pending-image 块：在 `m_vif1PendingPath2ImageQwc≠0` 且下一条 opcode 非 DIRECT/DIRECTHL 时，把后续 `chunkQw` 个 qword 当图像数据拼成合成 PATH2 IMAGE 包发出并 `pos += chunkQw*16` 跳过；peek 只判是否 DIRECT，不校验 opcode 合法性。错误假设"DIRECT 之后紧跟的字节就是图像续传数据"。实测每帧 7520 字节块在 pos=2584（pending=128）吞 2048 字节、pos=4752（pending=4）吞 64 字节；被吞段含维系指令流的关键内容，peek=00000000 实为合法 NOP。
- 仅 `PS2X_VIF1_ASYNC=1` 异步 worker 路径命中；同步路径不触发。
- 故障链：VIF1 指令流错位 → 误读 UNPACK 把像素写进 VU1 作业表 q28/q29/q30 → 快引擎在垃圾表上全部 fallback（taken 卡 321/322，fallback 191→639→1087→1535 暴涨）→ EE 卡死在 GS/VIF1 同步（`eePc≈0x27BC60`，sceGsSyncPath 一带），vsyncTick 停涨、FPS→0、黑屏。
- 关键判据：`PS2X_VU1_FUNC=0` 关掉快引擎走纯解释器仍卡死（vsyncTick=534、eePc=0x27BC60、stall fns 0x3b2c00/0x3b2ef8/0x3b2ce8/0x3ac9d8/0x3b14f0）——fallback 是下游第一个有计数器的报警器，快引擎只是受害者；根因在上游 VIF1 数据入口。
- 正确修法（R15 语义）：删除该误吞块；GIF IMAGE 欠账 `m_vif1PendingPath2ImageQwc` 只在 DIRECT 分支内记账与兑现（`chunkQw=min(pending,qwCount)` 切合成包）；两次 DIRECT 之间的 UNPACK/MSCAL/FLUSH/NOP 照常执行。消融：`PS2X_VIF1_NO_R16D=1` 下 FPS 9–11、vsyncTick 911、taken 1,576,320、fallback=0、标题画面正常；修复后默认环境 60s：FPS 9–10、vsyncTick 912、taken 1,567,488、fallback=0、presents=630、gpuPrims=8,975,280、gpuDraws=307,672、avgBatch=29.172、cpuPrims=0。
- 探针互斥坑：`PS2X_PROBE_VU3D=1` 置 `s_vuAnyProbe=true` → `s_vu1FuncCfgOk=false` → 快引擎整条旁路；要在快引擎开着时记录事件环，必须用独立开关 `PS2X_VIF1_TRACE_RING`（`g_epRingAlways`），且不纳入 `s_vuAnyProbe` 判定。
- 已知噪音：8 条 `[gs:warn] IMAGE packet truncated`（avail=0 expected=2048/64）在基线/消融/fix1/fix2 都存在；严禁为消警告在缺证据情况下改 GS 解包逻辑。

### 线程归属 / 等待纪律（R2-43..49）
- EE 主线程在 VIF1 fence/enqueue、GS fence/反压阻塞；`vif1_fence`/`vif1_sync_lag` 守卫在 `t_onVif1Worker` 时 early-return，票据标 "EE thread only"；`gs_fence` 先 `gsFlushPending()` 再等 `st.q.empty() && !st.busy`；`gs_backpressure` 生产者混合（EE PATH3 提交侧 + Vif1Worker GIF 回调）；`vif1_worker_busy/idle` 属 Vif1Worker。
- 等待/排空必须走既有 worker 队列与 `g_waitTicks` 口径；**不得在 VIF 解释循环内自旋忙等**。FLUSH 三命令不可混用：FLUSHE 不等 PATH，FLUSH 不等 PATH3（E-bit XGKICK 除外），FLUSHA 等 PATH3。
- 停机顺序：封提交入口（EE/game requestStop）→ 排空消费者（vif1/copier→arbiter GS→vpExec/vpExec2）→ 探针（RPC/probe_ae/probe_prof/AN1）→ 日志 daemon 最后；全部 join 完成后才释放池/状态/缓冲；禁止持锁 join、禁止 join 后再投递。
- arbiter 死锁：join 不持锁——句柄锁内 `std::move` 到局部 `toJoin`，释放 `st.m` 后才 join；排空谓词 `q.empty && !busy` 满足才移交线程；`cvWork` 唤醒消费者、`cvIdle` 唤醒背压/排空生产者；stop 仅锁内读写，worker 句柄只锁内移交；reset 先 shutdown 再加锁清状态。
- EE 自旋等待要退化为有界睡眠：`func_17A2A0` 的 `while(*0x29C7D0==1)` 空转抢核；改 100µs 步长睡眠并按 294.912MHz 补计周期（28–31→51–60 fps，VU1 18→9ms/帧）。信号量忙循环案例：`0x282148` stub 返回 0 触发信号量清理删除，改返回 1 后 thread2 正确阻塞。
- 调度器优先级反转：真实 EEOS 规则 0 最低、127 最高、大数赢；旧调度器从 0 向上扫、小数号可抢占，致启动线程 prio0 垄断 CPU、游戏线程 prio1 永不调度；patch 47 改 `selectReady/requestPreemptionIfHigher/hasReadyAtOrAbovePriority/changePriority` 扫描方向。
- 其他已记录死循环/卡死根因（排查对照）：空队列 NULL 链表（`sub_0023B9D0`，队空 count=−1，链表头读 scratchpad[0x38] 永不相等）；heap free list 损坏（0x13DD20）；RB-tree NULL 对象（0x29DA60）；`0x171008/0x15F1E8` 列表自旋用 bounded hook（256 节点 + 范围检查）；IPU stub 曾调美版地址 0x00126428，选难度时跑绘制循环卡死 EE。

### 已排除项（R2-50，避免重复排查）
- `s_vuImmFlags`/`s_vuImmWrites`（`PS2X_VU_IMMF/IMM`）默认 OFF，`=1+=1` 组合无效；`PS2X_VU1_FAST=1` 复测同样卡死；missing-target 旧 `std::abort` 改 `MissingFunctionPolicy(SkipCallDebug)` + 日志；GS 三处副本隔行门控只影响画面合成，不碰 EE/VIF1 指令流；CPU/VK 后端改动与该卡死无关。次要嫌疑待核：`dispatchGuestBranch` 跳转语义（嵌套调用 vs `ctx->pc=targetPc; return false` 回中央调度）；`UploadFrame` `smode2_bq` 偏移错（读 0x40=SYNCH1，SMODE2 在 0x20，只影响显示裁剪）；STC 清除时机。

## 请输出

1. **源码定位核对**：在上述文件里逐条核对 R2-36 误吞块、IMAGE 欠账记账、FLUSH 三命令、fence 守卫/票据归属、排空谓词、停机/join 顺序、调度器优先级方向是否与当前代码一致；一致/不一致分别指出文件与函数（行号可附）。
2. **根因假设排序**：结合 EE 卡死在 VIF1 DMA / GS 同步的症状，给出候选根因假设（含"上游 VIF1 入口误吞"为主，其余为对照），每条给证据、反证、如何最小复现。
3. **补丁建议**：对可落地项给函数级 diff 或完整函数；不可落地项说明原因与边界；红线（第 E.11）：禁止解释循环自旋忙等；IMAGE 欠账只在 DIRECT/DIRECTHL 记账；FLUSH 语义不混用；停机顺序与持锁 join 禁令保持。
4. **待核清单**：列出资料中未见、需在本仓库实测确认的点（对照 R2-50 次要嫌疑）；不编造实测结果、FPS 或修复后数字。

## 约束复述

- 不改 `ps2xRuntime/` 既有源码做结论依据；新改动默认开关为 0/关；未编译/未运行验证标「待实测」。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不确定项单列「未验证 / 风险」。
