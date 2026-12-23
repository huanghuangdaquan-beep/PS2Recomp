# Q2 · VU1 真实微码位级快照夹具（headless，无窗口）

## 背景与约束

目标机 i3-4170（2C4T）；本任务只产出离线自检夹具，不改 VU 解释器/快路径代码。期望值来源口径必须写明：**优先用精确解释器 oracle（两份全新解释器双跑快照哈希一致）+ 公开 VU1 指令语义手算关键标量/lane 输出**；禁止把特定游戏微码固化为期望值。headless 路径：`GS gs;` 默认构造、不 `init()`，不传窗口/音频；`execute(GS&, PS2Memory*)` 用最小 GS 桩（现有夹具口径）。

现状：`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp` 只有全零程序确定性/周期有界/Q=1.0 三条基本断言；本任务补齐真实 VU1 机器码夹具。

## 要交付的内容

### ① 完整可编译的扩展版 `vu_headless_selfcheck.cpp`

用 `=== FILE: dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp ===` 围栏给完整文件（保留现有确定性双跑/周期有界/Q 复位断言，新增下述夹具）。要求：
- 每条夹具：构造 VU1 代码内存（机器码 64-bit 上下指令对，按 `ps2_vu1_core.cpp` 的编码/位域口径）+ 数据内存（可预置 VF/VI/ACC/Q/P/I）；`execute(...)` 后断言 KEY 输出（逐 lane VF/VI/ACC 值、mac/clip/status 标志位、q/p/i、cycles、pc、top/itop）；打印 PASS/FAIL 与最终快照 FNV-1a 哈希；最终 `return pass ? 0 : 3`。
- 提供机器码小工具函数（按指令助记符/字段拼 64-bit 对），便于阅读与复核；编码口径必须与 core 解码一致（先读嵌入源码核对）。
- 每条夹具标注：指令语义、预期值来源（oracle 双跑 / 手算）、覆盖的红线点。

### ② 夹具清单（至少覆盖，可合并但不得少于下列红线点）

1. **FMAC 基本与累加**：`VADD/VFMA/VMUL` 单条与连续累加，VF 四 lane 精确值；ACC 链路 1 周期转发。
2. **FMAC sticky / 下溢 / NaN 边界**：接近 ±最大值、下溢归零、Inf/NaN 输入下 mac sticky/红旗（R 标志）置位口径；断言 mac/status 位。
3. **CLIP 24-bit 移位历史 + FCSET/CLIP 红旗**：CLIP 比较写 clip 寄存器与 FCSET 语义；红旗/clip 历史位。
4. **FTOI / ITOF**：定点-浮点往返，VI/VF 取值与饱和/截断口径。
5. **MAXI / MINI**：整数比较选大/选小，VI 结果。
6. **延迟槽内有效指令**：分支/跳转后延迟槽指令仍提交；核对 `branchDelay`/`haltAfterDelaySlot` 状态。
7. **上下校写同一 VF 碰撞 suppress**：同一周期 upper/lower 写同一 VF 时按解释器 suppress 口径；断言目标寄存器未被错误覆盖。
8. **VI 分支回绕 / 延迟槽分支**：`IBEQ/IBNE` 类分支（以 core 实际支持的分支指令为准）回绕 PC、延迟槽备份 VI 值。
9. **XGKICK 边界与 m_vuMemory**：XGKICK 包地址/字节数边界；不触发真实 GS 提交时的安全口径；cycles 与 pending 状态有界。
10. **Q/P/I 复位值**：Q=1.0 复位；P/I 复位口径；单条除法/EFU 后 Q/P 标量管线值与 ready 口径。
11. **EFU/ER/SQRT 边界**：平方根/倒数除零、Inf、NaN 输入的输出与标志（以 core 实际实现为准；未实现的指令标注 reserved/保留并安全退出）。
12. **保留/非法指令安全退出**：编码保留位指令不跑飞、cycles 有界、PC 不越界。

### ③ 断言与口径说明

- 快照哈希打包字段沿用现有 `SnapshotHash`（vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/top/itop/分支状态）；新增字段不得破坏既有哈希口径。
- 每条夹具给：输入预置、执行后断言表达式、预期值手算说明或「oracle 双跑一致」标注；VI 分支备份、上下校碰撞等不可手算的点以解释器双跑 + 守卫不变量（对照 `vu1_guards_selfcheck.cpp`）为准。
- 给出 `compile_vu_headless.bat` 是否需要改动的说明（现有链接库口径）；如无需改动则明确写「沿用现有 bat」。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/include/runtime/ps2_vu1.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/vu1_guards_selfcheck.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/compile_vu_headless.bat>>>
