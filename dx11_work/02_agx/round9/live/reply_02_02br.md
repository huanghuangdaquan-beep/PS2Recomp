生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补全 VU1 指令集 F1 至 F9 的解码与逻辑实现
[Agent 状态] 完成 VU1 F1-F9 指令解码与逻辑补全
[思考] 继续写入正文内容至指定围栏
模型输出:
### F1 · `dest=0xC` 位序与未写 Z/W lane 保留

- **结论**：**旧库过期**（HEAD 解释器实现正确；失败日志中 `vf3=(0,0,2,2)` 是链接了旧版 `baseline_build/.../ps2_runtime.lib` 所致，旧库存在反向 `dest` 位序缺陷）。
- **正确 ISA 口径**：`dest` 位于 `bits 24:21`（`DEST(i) = (i >> 21) & 0xF`），为 **MSB-first 的 XYZW 掩码**：
  - `bit3 (0x8)` → `X (lane 0)`
  - `bit2 (0x4)` → `Y (lane 1)`
  - `bit1 (0x2)` → `Z (lane 2)`
  - `bit0 (0x1)` → `W (lane 3)`
  因此 `dest=0xC`（`0b1100`）只写入 `X/Y`，`Z/W` 必须原样保留。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_detail.h`（`DEST(i)`）；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`laneForComponent(c)` 返回 `1u << (3u - c)`，`applyDest` / `queueVfWrite` / `commitReadyPipelines` 均按此掩码仅提交置位 lane，未置位 lane 保持原值）。
- **夹具修正**：V12 断言本身正确，无需改夹具；重编 `ps2_runtime.lib`（`cmake --build dx11_work\baseline_build --target ps2_runtime --config Release`）后重链 `vu_headless_selfcheck.exe`。
- **可断言期望值**：预置 `vf3=(9,9,9,9)` 并以 `dest=0xC` 写 `(2,2,...)` 后，`vf3 = (2.0f, 2.0f, 9.0f, 9.0f)`，`clip = 0x00000000u`。

---

### F2 · V01 `MADD`/`ACC` 与 V02 `mac`/`status` sticky 位布局

- **结论**：**夹具错**（HEAD 解释器实现正确）。V01 误用 `MADD` 却断言 `ACC` 更新；V02 种子 `1.0f * 1.0f` 不触发任何异常标志。
- **正确 ISA 口径**：
  - `MADD`（direct `0x29`）：只写 `vf[fd] = ACC + vf[fs] * vf[ft]`，**不写 `ACC`**。
  - `MADDA`（special `0x29`）：写 `ACC = ACC + vf[fs] * vf[ft]`，经 `kAccForwardLatency = 1u`（1 拍前递）供下条指令读取。
  - `mac`（16-bit，非 sticky，每条 FMAC 覆盖）：`bits 3:0 = Z`、`bits 7:4 = S`、`bits 11:8 = U`、`bits 15:12 = O`（每 4 位组内 MSB-first：`bit3=X..bit0=W`）。
  - `status`（12-bit）：`bits 3:0 = 当前 Z/S/U/O`、`bit 4 = I (0x10)`、`bit 5 = D (0x20)`、`bits 9:6 = sticky ZS/SS/US/OS (0x040/0x080/0x100/0x200)`、`bits 11:10 = sticky IS/DS (0x400/0x800)`。后续一条干净的 FMAC 清零 `mac` 与 `status[3:0]`，但保留 `status[11:6]`。
  - 注：`normalizeOperand` 会将 `exp==0` 刷为带符号零、`exp==0xFF`（Inf/NaN）钳位到 `±FLT_MAX`（`0x7F7FFFFF`），测 O/U sticky 应通过合法极大/极小有限数相乘触发。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp`（`MADD` `0x29` 与 `MADDA` `specialOp 0x29`）；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`kAccForwardLatency = 1u`、`normalizeOperand`、`mac`/`status` 提交路径）。
- **夹具修正**：V01 将 `MADD` 改为 `UpperSpecial(0x29u, 0xFu, ft, fs)`（`MADDA`）连跑三轮并加 E-bit 停机；V02 改用合法溢出/下溢/负数运算（如 `1e25f * 1e25f` 触发 O/OS）后接一条干净 `ADD` 验证 `mac` 归零且 `status` sticky 保留。
- **可断言期望值**：
  - V01（`acc` 从 0 起三轮累加 `(6, 12, 20, 30)`）：`acc = (18.0f, 36.0f, 60.0f, 90.0f)`。
  - V02（触发 O/U/S/Z 后接干净 FMAC）：`mac == 0x0000u`，`status & 0x000Fu == 0u`，对应 sticky 位（如溢出 `0x0200u`、下溢 `0x0100u`、负 `0x0080u`、零 `0x0040u`）保持置位。

---

### F3 + F4 · V03 `CLIP`（special `0x1F`）编码、24-bit 历史移位与 `FCSET`

- **结论**：**旧库过期**（夹具编码与 HEAD 一致，`0x01E209FFu` 正确；实测为 0 系旧 `ps2_runtime.lib` 所致）。
- **正确 ISA 口径**：
  - `CLIPw.xyz` 位域：`bits 24:21 = dest`、`bits 20:16 = ft`（取 `|ft.w|`）、`bits 15:11 = fs`（取 `fs.xyz`）、`bits 10:6 = (0x1F >> 2) = 0x07`、`bits 5:0 = 0x3C | (0x1F & 3) = 0x3F`。`dest=0xF, ft=2, fs=1` 时机器码为 `0x01E209FFu`。
  - 6-bit 裁剪标志（设 $w = |ft.w|$）：`bit0 (+X): fs.x > +w`、`bit1 (-X): fs.x < -w`、`bit2 (+Y): fs.y > +w`、`bit3 (-Y): fs.y < -w`、`bit4 (+Z): fs.z > +w`、`bit5 (-Z): fs.z < -w`。
  - 24-bit 历史移位：每次执行 `clip_next = ((clip << 6) | flags6) & 0xFFFFFFu`，保留最近 4 次结果。
  - `FCSET imm24`：直接以 24-bit 立即数覆写 `clip`（重置既有历史）；`FCGET` 读出 `clip` 低 12 位到目标 VI。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp`（`specialOp 0x1F` `CLIP`）；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`queueClip`）；`ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`（`FCSET` / `FCGET`）。
- **夹具修正**：`CLIP` 编码无需改，重编 `ps2_runtime.lib` 即可；如需覆写验证，可先 `FCSET` 再连续执行 `CLIP`。
- **可断言期望值**：以 `fs=(2.0f, -2.0f, 0.5f, 0.0f)`、`ft.w=1.0f` 为例，单次 `flags6 = 0x09u`（`+X` 与 `-Y`）：
  - 初值 `0` 执行 1 次：`clip == 0x000009u`；连续执行 2 次：`clip == 0x000249u`；
  - 若先 `FCSET 0x123456u` 再执行 1 次该 `CLIP`：`clip == ((0x123456u << 6) | 0x09u) & 0xFFFFFFu == 0x8D1589u`。

---

### F5 · V05 `MFIR`（lower `funct2=0x3D`）与上下同 VF 碰撞 suppress

- **结论**：**夹具错**（`LowerSpecial` 漏置 `| 0x3Cu` 与 `dest` 字段，导致 cycle 0 触发 `reserved` 中止；HEAD 解释器正确）。
- **正确 ISA 口径**：
  - VU1 lower `opHi == 0x40`（`bit31 = 1`）扩展指令必须满足 `direct = instr & 0x3Fu >= 0x3Cu`，解码为 `funct2 = (instr & 3u) | ((instr >> 4) & 0x7Cu)`。
  - `MFIR` 的 `funct2 = 0x3D`：`bits 24:21 = dest`、`bits 20:16 = ft`（目标 VF）、`bits 15:11 = is`（源 VI）、`bits 10:6 = 0x0F`、`bits 5:0 = 0x3D`。当 `dest=0xF, ft=3, is=1` 时机器码为 `0x81E30BFDu`。
  - **上下同 VF 碰撞 suppress 口径**：同包 upper 与 lower 同写同一非零 VF 时，**upper 胜出，lower 写入被抑制（suppress）**。HEAD 中 `decodeInstructionPair` + `run()` 置位 `upperVfShadowReg` / `suppressedLowerVf`（全 `dest=0xF` 下与 `ComputeLowerVfWriteMaskAfterUpper` 按 lane 抑制等价）。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`（`decodeLowerUsage` / `execLower` 的 `opHi == 0x40`、`direct >= 0x3Cu` 与 `funct2 == 0x3D`）；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`decodeInstructionPair` / `run()`）；`ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h`（`ComputeLowerVfWriteMaskAfterUpper`）。
- **夹具修正**：改用下文补全 `| 0x3Cu` 的 `LowerSpecial(0x3Du, 0xFu, 3u, 1u)`。
- **可断言期望值**：
  - 独立 `MFIR.xyzw vf3, vi1`（`vi1 = 0x1234`）：`vf3` 四个 lane 的 u32 位模式均为 `0x00001234u`（负 16-bit 如 `0x8001` 则符号扩展为 `0xFFFF8001u`）；
  - 同包碰撞（upper 写 `vf3 = upperVal` 与 lower `MFIR vf3, vi1` 并行）：停机后 `vf3 == upperVal`（upper 保留，lower 被抑制）。

---

### F6 · V08 `ITOF0` / `FTOI0`（special `0x10` / `0x14`）

- **结论**：**旧库过期 + 夹具测试顺序颠倒**（HEAD 解释器正确；`0x01E2093Cu` / `0x01E2097Cu` 编码本身正确，但旧 `ps2_runtime.lib` 致零，且 V08 把 `ITOF0` 放在 `FTOI0` 之前导致浮点种子被当整数位解释）。
- **正确 ISA 口径**：
  - 均为 upper special2 指令，**源为 `fs`（`bits 15:11`），目标为 `ft`（`bits 20:16`）**，`dest` 在 `bits 24:21`：
    - `ITOF0`（`specialOp = 0x10`）：`bits 10:6 = 0x04`、`bits 5:0 = 0x3C`。将 `vf[fs]` 按 `int32_t` 位模式转 `float`（`ITOF0/4/12/15` 分别除以 `1/16/4096/32768`）写入 `vf[ft]`。
    - `FTOI0`（`specialOp = 0x14`）：`bits 10:6 = 0x05`、`bits 5:0 = 0x3C`。将 `vf[fs]` 浮点向零截断并饱和至 `[INT32_MIN, INT32_MAX]`，以 `int32_t` 位模式写入 `vf[ft]`。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp`（`specialOp 0x10..0x13` `ITOF0..15` 与 `specialOp 0x14..0x17` `FTOI0..15`）。
- **夹具修正**：重编 `ps2_runtime.lib`，并将 V08 改为先 `FTOI0.xyzw vf2, vf1`（`0x01E2097Cu`）再 `ITOF0.xyzw vf3, vf2`（`0x01E3113Cu`，注意隔开 RAW 流水线延迟或插 NOP）。
- **可断言期望值**：预置 `vf1 = (3.75f, -2.9f, 0.0f, 100.25f)` 时：
  - `vf2` 按 `int32_t` 位解释为 `(3, -2, 0, 100)`（u32: `0x00000003u, 0xFFFFFFFEu, 0x00000000u, 0x00000064u`）；
  - `vf3` 按 `float` 解释为 `(3.0f, -2.0f, 0.0f, 100.0f)`。

---

### F7 · V09 EFU（`ERSQRT` / `ERCPR` / `EEXP`）

- **结论**：**夹具错**（`LowerSpecial` 漏置 `| 0x3Cu` 导致 cycle 0 `reserved`，且未通过 `P` / `WAITP` + `MFP` 读取结果；HEAD 已完整实现全部 13 条 EFU 指令，非 reserved）。
- **正确 ISA 口径**：
  - 均为 lower `opHi == 0x40` 扩展指令（须置 `| 0x3Cu`），`fs` 在 `bits 15:11`，分量选择 `fsf` 在 `bits 22:21`（`0=X,1=Y,2=Z,3=W`）。
  - 结果经 `queueP` 延迟写入 **`P` 寄存器**，**不写 `VF`，不改 `status`**；读取到 `VF` 需配 `WAITP`（`funct2=0x7B`）+ `MFP`（`funct2=0x64`）。
  - `fs=1, fsf=0(X)` 逐位核验机器码与延迟：
    - `ERSQRT`：`funct2=0x79`，延迟 18 拍 → `0x80000FBDu`（$1/\sqrt{x}$）；
    - `ERCPR`：`funct2=0x7A`，延迟 12 拍 → `0x80000FBEu`（$1/x$）；
    - `EEXP`：`funct2=0x7E`，延迟 44 拍 → `0x80000FFEu`（`vuEexp(x)` $\approx e^{-x}$）；
    - `WAITP`：`funct2=0x7B`（`fs=0`）→ `0x800007BFu`；`MFP.xyzw vf2, P`（`funct2=0x64, dest=0xF, ft=2`）→ `0x81E2067Cu`。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`（EFU 全部 13 条分支 `0x70..0x76, 0x78..0x7A, 0x7C..0x7E`、`0x7B WAITP`、`0x64 MFP`；`queueP`）。
- **夹具修正**：使用补齐 `| 0x3Cu` 的 `LowerSpecial`，每条 EFU 后跟 `WAITP`（或足够 NOP）再停机，直接断言 `p`（并可选用 `MFP` 拷入 `vf` 断言）。
- **可断言期望值**（输入 `vf1.x = 4.0f`，各自配合 `WAITP`）：
  - `ERSQRT`：`p == 0.5f`（`0x3F000000u`），`vf` 不变；
  - `ERCPR`：`p == 0.25f`（`0x3E800000u`），`vf` 不变；
  - `EEXP`：`p ≈ 0.018316f`（与 `vuEexp(4.0f)` 逐位一致或容差 `1e-4f`），`vf` 不变。

---

### F8 · V10 `XGKICK` 与 headless 桩 GS 守卫

- **结论**：**夹具错**（`LowerSpecial` 漏置 `| 0x3Cu`，且 `vuData` 全零导致无 `EOP=1` 撑爆 64KB 缓冲；HEAD 解释器正确）。
- **正确 ISA 口径**：
  - `XGKICK is` 为 lower `opHi == 0x40` 扩展指令，`funct2 = 0x38`（`bits 10:6 = 0x0E`, `bits 5:0 = 0x3C`），`bits 15:11 = is`（qword 基址寄存器）。`is=1` 时机器码为 `0x80000BBCu`。
  - VU1 `vuData` 为 16KB（1024 qwords），`startXgkick` / `progressXgkick` 按 `(qwordAddress * 16u) % m_activeVuDataSize` 回绕读取，每 2 拍搬运 1 qword 入 64KB 缓冲。
  - **headless 桩 GS 守卫**：若 `vuData` 全零，GIFtag 的 `EOP=0` 永远不结束，达到 64KB 上限时触发 `reportReservedInstruction(false, 0xFFFFFFFBu)` 安全退出且绝不越界访问 `m_vuMemory`。要测试正常 `XGKICK` + 16KB 回绕，须在目标 qword 写入合法空结束 GIFtag：`tagLo = (1ull << 60) | (1ull << 15)`（`NLOOP=0, EOP=1, FLG=0, NREG=1`），`tagHi = 0`。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`（`funct2 == 0x38` `XGKICK`）；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`startXgkick` / `progressXgkick`、`reportReservedInstruction(false, 0xFFFFFFFBu)`）。
- **夹具修正**：使用 `LowerSpecial(0x38u, 0u, 0u, 1u)`（`0x80000BBCu`）；正常回绕用例在 `vuData` 回绕目标 qword 写入安全空 GIFtag；全零溢出守卫拆为独立子用例验证安全中止。
- **可断言期望值**：
  - 合法空 GIFtag + 16KB 回绕（如 `vi1 = 1024` 回绕至 qword 0）：正常 E-bit 停机，无 reserved 报错，无越界；
  - 全零 `vuData` 守卫用例：在 64KB 上限触发 reserved（内部码 `0xFFFFFFFBu`）安全停止，不崩溃、不越界。

---

### F9 · V06 `IBNE` / `IBEQ` 分支回绕与 `branchDelay` / `branchPending`

- **结论**：**夹具错**（缺少 E-bit 停机包，且误对只读硬连线零寄存器 `vi[0]` 赋值；HEAD 解释器精确无误）。
- **正确 ISA 口径**：
  - **回绕掩码**：`microAddressMask()` 对 VU1 为 `0x3FFFu`（16KB，2048 条 8 字节包），VU0 为 `0x0FFFu`。目标地址：`(pc + 8u + sign_extend_11(imm11) * 8) & 0x3FFFu`。
  - **`branchPending` / `branchDelay`**：分支在当拍判定条件并锁存目标（若紧邻上一拍 IALU 写同一 VI，`recordViWriteForBranch` 置 `delaysNextBranchRead = true`，`readBranchVi` 读写前旧值），随后必定先执行紧随的 1 条延迟槽指令包，下一拍 `pc` 才切到目标地址。
  - **`vi[0]` 只读恒 0**：分支条件必须使用 `vi[1]..vi[15]`。
  - 原日志 `pc = 0x3C00` 复核：`target = 0x2000` 无 E-bit 形成 1026 拍死循环，跑满 65536 拍上限时 `65536 = 63 * 1026 + 898`，PC 恰好落在 `(0x2000 + 896 * 8) & 0x3FFF = 0x3C00`，印证回绕与周期精确。
- **HEAD 落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`microAddressMask()`、`recordViWriteForBranch` / `readBranchVi`、`run()` 中 `branchPending`/`branchDelay` 与 E-bit 停机）；`ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`（`IBEQ` / `IBNE`）。
- **夹具修正**：改用 `vi1`/`vi2` 作条件寄存器；在回绕目标（如 `pc = 0x0000` 放 `IBNE vi1, vi2, -2` 跳到 `0x3FF8`）放置带 `kUpperEBit` 的停机 NOP 包，其后 `0x0000` 放延迟槽 NOP（或让分支位于 `0x0008`，目标 `0x3FF8` 带 E-bit，延迟槽 `0x0000` 为纯 NOP）。
- **可断言期望值**：以 `pc = 0x0008` 放 `IBNE vi1, vi2, -3`（`vi1 != vi2`，延迟槽 `0x0010` 执行 `IADDIU vi3, vi0, 7`），目标 `(0x0010 + (-3) * 8) & 0x3FFF = 0x3FF8` 放带 `kUpperEBit` 的 NOP、延迟槽 `0x0000` 为纯 NOP：停机后断言 `vi3 == 7u`、`pc == 0x0008u`（执行完 `0x3FF8` E-bit 包及其延迟槽 `0x0000` 后的下一 PC），且未触发周期上限。

---

### 夹具最小修正补丁（`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp`）

落点：`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp` 顶部指令编码辅助函数区（替换原有 `UpperSpecial` / `LowerSpecial` / `UpperNop` 辅助定义）：

```cpp
// E-bit 位于 upper 指令 bit30，用于正常结束微码程序（随后再执行 1 条延迟槽包即停机）
static constexpr uint32_t kUpperEBit = 0x40000000u;

// Upper NOP：specialOp=0x2F (NOP)，可选附加 E-bit
static constexpr uint32_t UpperNop(bool eBit = false) {
    // 0x2F >> 2 = 0x0B (bits 10:6), 0x3C | (0x2F & 3) = 0x3F (bits 5:0) => 0x000002FFu
    return (eBit ? kUpperEBit : 0u) | 0x000002FFu;
}

// Upper special2 编码器（适用于 CLIP=0x1F, ITOF0=0x10, FTOI0=0x14, MADDA=0x29 等）
static constexpr uint32_t UpperSpecial(uint32_t specialOp,
                                       uint32_t dest,
                                       uint32_t ft,
                                       uint32_t fs,
                                       bool eBit = false) {
    // bits 10:6 存 specialOp[6:2]，bits 5:0 必须置 0x3C 门控位并合入 specialOp[1:0]
    return (eBit ? kUpperEBit : 0u)
         | ((dest & 0xFu) << 21)
         | ((ft & 0x1Fu) << 16)
         | ((fs & 0x1Fu) << 11)
         | (((specialOp >> 2) & 0x1Fu) << 6)
         | 0x3Cu
         | (specialOp & 3u);
}

// Lower opHi==0x40 扩展指令编码器（适用于 MFIR=0x3D, XGKICK=0x38, ERSQRT=0x79, ERCPR=0x7A, WAITP=0x7B, EEXP=0x7E, MFP=0x64）
static constexpr uint32_t LowerSpecial(uint32_t funct2,
                                       uint32_t destOrFields,
                                       uint32_t ft,
                                       uint32_t fs) {
    // bit31=1 表示 opHi==0x40；bits 5:0 必须 >= 0x3C 才会进入 funct2 二级分发，否则 cycle 0 触发 reserved
    return 0x80000000u
         | ((destOrFields & 0xFu) << 21)
         | ((ft & 0x1Fu) << 16)
         | ((fs & 0x1Fu) << 11)
         | (((funct2 >> 2) & 0x1Fu) << 6)
         | 0x3Cu
         | (funct2 & 3u);
}

// 已逐位核验的代表性机器码常量（解码式：(w & 3u) | ((w >> 4) & 0x7Cu)）
static constexpr uint32_t kEncClip_F_ft2_fs1   = UpperSpecial(0x1Fu, 0xFu, 2u, 1u); // 0x01E209FFu
static constexpr uint32_t kEncItof0_F_ft2_fs1  = UpperSpecial(0x10u, 0xFu, 2u, 1u); // 0x01E2093Cu
static constexpr uint32_t kEncFtoi0_F_ft2_fs1  = UpperSpecial(0x14u, 0xFu, 2u, 1u); // 0x01E2097Cu
static constexpr uint32_t kEncMadda_F_ft2_fs1  = UpperSpecial(0x29u, 0xFu, 2u, 1u); // 0x01E20ABDu
static constexpr uint32_t kEncMfir_F_ft3_is1   = LowerSpecial(0x3Du, 0xFu, 3u, 1u); // 0x81E30BFDu
static constexpr uint32_t kEncXgKick_is1       = LowerSpecial(0x38u, 0x0u, 0u, 1u); // 0x80000BBCu
static constexpr uint32_t kEncErsqrt_fs1x      = LowerSpecial(0x79u, 0x0u, 0u, 1u); // 0x80000FBDu
static constexpr uint32_t kEncErcpr_fs1x       = LowerSpecial(0x7Au, 0x0u, 0u, 1u); // 0x80000FBEu
static constexpr uint32_t kEncWaitp            = LowerSpecial(0x7Bu, 0x0u, 0u, 0u); // 0x800007BFu
static constexpr uint32_t kEncEexp_fs1x        = LowerSpecial(0x7Eu, 0x0u, 0u, 1u); // 0x80000FFEu
static constexpr uint32_t kEncMfp_F_ft2        = LowerSpecial(0x64u, 0xFu, 2u, 0u); // 0x81E2067Cu

// Headless XGKICK 安全空结束 GIFtag：NLOOP=0, EOP=1 (bit15), FLG=0, NREG=1 (bit60)
static constexpr uint64_t kSafeEmptyGifTagLo   = (1ull << 60) | (1ull << 15);
static constexpr uint64_t kSafeEmptyGifTagHi   = 0ull;
```

---

### F1–F9 裁决汇总表

| 条目 | 根因归类 | 修正落点 | 可断言期望值 |
| :--- | :--- | :--- | :--- |
| **F1** | 旧库过期 | 重编 `ps2_runtime.lib` 并重链夹具 | `vf3=(2,2,9,9)`，`clip=0` |
| **F2** | 夹具错 | V01 改用 `MADDA`；V02 改合法溢出/下溢种子+干净 FMAC | `acc=(18,36,60,90)`；`mac=0` 且 `status[11:6]` sticky 保留 |
| **F3/F4** | 旧库过期 | 重编 `ps2_runtime.lib`（`0x01E209FFu` 编码正确） | 单次 `0x09`、两次 `0x249`；`FCSET 0x123456` 后 `0x8D1589` |
| **F5** | 夹具错（编码缺 `\| 0x3Cu`） | `LowerSpecial` 补 `\| 0x3Cu` 与 `dest`（`MFIR=0x81E30BFDu`） | 独立 `MFIR` 写入 `vi1` 位模式；同包碰撞 upper 胜出 |
| **F6** | 旧库过期 + 夹具顺序反 | 重编 `ps2_runtime.lib`；V08 改为先 `FTOI0` 后 `ITOF0` | `vf2=(3,-2,0,100)`（i32）；`vf3=(3,-2,0,100)`（f32） |
| **F7** | 夹具错（编码缺 `\| 0x3Cu` + 读错寄存器） | `LowerSpecial` 补 `\| 0x3Cu` + 接 `WAITP`（可选 `MFP`） | 输入 `4.0f`：`ERSQRT p=0.5`、`ERCPR p=0.25`、`EEXP p≈0.018316`，`vf` 不变 |
| **F8** | 夹具错（编码缺 `\| 0x3Cu` + 无 EOP） | `XGKICK=0x80000BBCu`；`vuData` 写 `kSafeEmptyGifTagLo` | 合法 tag 正常 E-bit 停机无越界；全零触发 `0xFFFFFFFBu` 安全中止 |
| **F9** | 夹具错（缺 E-bit + 写 `vi0`） | 改用 `vi1`/`vi2` 并在回绕目标放 `UpperNop(true)` | 延迟槽生效（`vi3=7`），`pc` 落停机包延迟槽后且不触周期上限 |
WebChannel 会话已建立并关闭 (SID=MyHeO0...L2MA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_e36330c8b6350a51 requestId=r_cc75cb00ad9effd8 responseId=rc_8a9ac40138a37b2a
生成遥测: 出 6.4K tok · 解码 132.7 t/s (峰值 680) · 端到端 41.7 t/s · 首字 97.0s · 总 148.8s
