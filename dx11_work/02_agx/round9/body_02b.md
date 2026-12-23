# Q2b · VU1 夹具待确认项（承接 HEAD 现有 `vu_headless_selfcheck.cpp` V1–V12，不重写夹具）

## 背景

HEAD 现有离线夹具 `dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp` 已按 V1–V12 落地（保留原 4 条基线断言），实跑 `round9_selfcheck_vu_headless.txt`：EXIT=3，OK=55，FAIL=2（仅 V12 未写 Z/W lane 保持）。下列条目解释器口径/编码尚未与 ISA 核对，**不要改夹具凑 PASS**；请按精确解释器应有的语义逐条裁决，给编码口径、期望值与（若属解释器缺陷）最小补丁。

目标机 i3-4170；headless 无窗口；GS 为桩；不改生产快路径。参考源码：`ps2_vu1.h`、`ps2_vu1_detail.h`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_core.cpp`、`ps2_vu1_safety_guards.h`。

## 待确认清单（逐条给：ISA 正确口径 / 当前实现落点 file:line / 是编码错还是实现错 / 最小修复或夹具修正 / 预期断言值）

### F1 · V12 dest 掩码未写 lane 被覆盖（2 FAIL，首要）
- 实测：`V12_ClipOverlay`，upper ADD dest=0xC（X/Y），seed `vf[3][2]=9, vf[3][3]=9`；执行后 `vf3=(0,0,2,2)`，Z/W 种子 9 被覆盖成 2；`unwritten Z lane preserved`、`unwritten W lane preserved` FAIL。
- 问题：提交路径（`queueVfWrite`/`PendingVfWrite`/`applyDest`/`applyFmacDest`/`commitReadyPipelines`）是否按 dest lane 掩码隔离未写 lane？未写 lane 是否应保持旧值？给出最小补丁（只改掩码提交语句/新增小函数），或判定夹具 dest 编码有误（0xC 是否对应 X/Y）。

### F2 · V01 MADD 是否写 ACC
- 实测：三轮 MADD，`vf3=(6,12,20,30)`，`acc=(0,0,0,0)`，mac=0。
- 问题：ISA 中 MADD/MADDbc 结果是否同时写 ACC？三轮累加后 acc 各 lane 应为多少？当前解释器不写 ACC 是缺陷还是口径正确（仅 FMAC 族某些 op 写 acc）？

### F3 · V02 sticky / 红旗位级布局
- 实测：先 MADD 后干净 MUL，`mac=0 status=0`。
- 问题：mac/status 各位布局（sticky 保持位、红旗/溢出/非法/除零位）；干净指令是否清除 sticky；溢出/非法输入下应置哪些位。给位表与可断言的期望值口径。

### F4 · V03 CLIP special 0x1F 编码未命中
- 实测：CLIP 程序 `clip=0`，种子 vf1=1e20、vf2[3]=0。
- 问题：UpperSpecial 对 CLIP（special 0x1F）的编码是否正确？CLIP 指令位域（fs/ft/dest/clip 平面选择）与 24-bit 移位历史口径；为何 clip 保持 0；正确机器码应如何构造。

### F5 · V05 lower MFIR / 上下校碰撞 suppress
- 实测：upper MUL 写 vf3，lower 用 `LowerSpecial(0x3D, 3, 1, 0, 0)`（MFIR），vf3=(0,0,0,0)；lower 判 reserved。
- 问题：MFIR 正确 lower 操作码/funct2 编码；上下校同一 VF 碰撞时哪一侧保留、suppress 判据；给出可构造真实碰撞的正确 lower 机器码。

### F6 · V08 FTOI/ITOF special 0x10/0x14 编码未命中
- 实测：ITOF0 后 vf2=(0,0,0,0)，FTOI0 后 vf3 raw=(0,0,0,0)，种子 vf1=(10,11,12,13)。
- 问题：ITOF0/FTOI0 special 选择子与位域编码；转换口径（截断/饱和、定点比例）；正确机器码与期望 vf2/vf3。

### F7 · V09 EFU（ERSQRT/ERCPR/EEXP）reserved
- 实测：lower `LowerSpecial(0x79/0x7A/0x7E, 0,1,0,0)`，p=0 status=0；EFU 判 reserved。
- 问题：这三条 lower 超越函数的正确 opcode/funct 编码；P 队列写回与延迟口径；输入 4.0 时期望 p 与 vf 输出。

### F8 · V10 XGKICK 编码与 m_vuMemory 边界
- 实测：lower 0x6C，cycles=0 即退出。
- 问题：XGKICK 正确 lower 操作码/位域；headless 桩 GS 下应进入什么守卫状态（active/pending/拒绝）；m_vuMemory 边界语义与安全退出断言。

### F9 · V06 VI 条件分支回绕口径
- 实测：IBNE vi0=1/vi1=2，imm=0x3FF；`pc=0x3c00 target=0x2000 cycles=65536`。
- 问题：微码地址掩码（microAddressMask）、回绕后期望 pc、branchDelay/branchPending 口径；当前 0x3c00 是否正确。

## 交付要求

- 每条先结论（编码错 / 实现错 / 夹具错），再给 file:line 与最小补丁或夹具修正片段；需要改夹具时给完整函数体/编码常量，不省略注释。
- 可推导的期望值直接给数值；解释器未实现的指令明确标注 reserved/未实现，不臆造硬件行为。
- 嵌入源码见下。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_vu1.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_detail.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h>>>
