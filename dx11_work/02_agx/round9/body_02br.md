# Q2b 续跑（截断续写，RESUMABLE）

上一条回复在 F1 条目 `dest=0xC` 处截断（阶段 RESUMABLE、围栏 0、正文未完成）。请从断点继续，**不要重发已给的「总结裁决」两类根因**（链接库过期 + `LowerSpecial` 漏置 `| 0x3Cu` 与缺 E-bit 停机），直接逐条完成 F1–F9。

每条给：结论（编码错 / 实现错 / 夹具错 / 旧库过期）、正确 ISA 口径、HEAD 落点 file:line、夹具修正或最小补丁片段、可断言期望值。

## 待续写条目

- **F1**：接着 `dest=0xC` 位序说明写完：X/Y/Z/W 位对应、HEAD 提交路径 lane 隔离口径、夹具应断言的 `vf3` 期望值（`(2,2,9,9)` 还是其它）。
- **F2**：MADD 是否写 ACC；三轮后 acc 各 lane 期望值；mac/status 位级布局。
- **F3**：CLIP special 0x1F 正确编码（字段位域 + 24-bit 移位历史口径）；正确机器码构造与 clip 期望值。
- **F5**：MFIR（lower funct2=0x3D）正确 opcode/funct2 编码；`LowerSpecial` 补 `| 0x3Cu` 后的夹具写法；上下校同 VF 碰撞 suppress 保留侧口径。
- **F6**：ITOF0/FTOI0 special 0x10/0x14 正确位域编码；转换口径与期望 vf2/vf3。
- **F7**：ERSQRT/ERCPR/EEXP 正确 lower 编码（含 0x3Cu 直接位）；P 队列写回与延迟；4.0 输入期望 p/vf。
- **F8**：XGKICK 正确 lower 操作码/位域；headless 桩 GS 下守卫状态与 m_vuMemory 边界安全断言。
- **F9**：IBNE/IBEQ 分支回绕掩码与期望 pc；branchDelay/branchPending 口径。
- **F4**：CLIP 红旗/历史位与 FCSET 语义（并入 F3 即可）。

## 交付

- 夹具修正片段（`UpperSpecial/LowerSpecial/UpperWord/LowerWord` 或构造常量）若需要，给完整函数/常量体；解释器未实现的指令明确标 reserved/未实现，不臆造硬件行为。
- 结尾给一张 F1–F9 汇总表：条目 / 根因归类 / 修正落点 / 期望断言值。
