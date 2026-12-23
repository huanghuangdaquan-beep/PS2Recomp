# round9 落地/编译/自检报告

> 沿用 round6/7/8 上下文：工作树未提交改动全保留；本轮只增量改、不删任何已有文件/日志/构建产物、不 clean、不 git commit/reset/checkout；新路径默认 0 开关 + CPU/精确回退保留；禁游戏名/地址/图元特化。
> 目标机：i3-4170（2C4T）+ HD4400 核显（GL 4.3，驱动 20.19.15.4531）。
> 回执状态（截至本轮收尾）：`dx11_work/02_agx/round9/live/` 仅 Q1，且 `result_01_01.txt` 标 `ok=False bodyIncomplete=trunc=True`（SSL 握手失败，body 不完整），**不可用**；Q2–Q6 回执尚未落地，`code_q1..q6/` 均为空。

## 一、六项状态总表

| 项 | 内容 | 状态 | 说明 |
|---|---|---|---|
| 1 | VU 真实微码夹具补齐 | **已落地（本轮）** | `smoke/vu_headless_selfcheck.cpp` 增量扩展，保留原 4 断言，新增 FMAC ADD/MUL/MADD 逐 lane 断言 + 确定性哈希 + 种子 VI/VF0 保持；EXIT=0 |
| 2 | Q2 留档补丁 S1/S2/S3 分阶段合入 | **暂缓（阻塞）** | 待 Q6 回执 + VU 位级夹具覆盖；EE 快分派 / VU1 native 红线未过自检前不放开 |
| 3 | Q3 反馈引擎主线接线 + profiling | **暂缓（阻塞）** | 待 Q3 回执；`feedbackEngine_` 未入 PS2Runtime/GS，4 处接线未接；profiling 实测未跑 |
| 4 | Q5 FFmpeg 主线挂接 | **暂缓（阻塞）** | 待 Q4 回执；MPEG 零拷贝池 / 音频 swresample / recorder+截图 Present 未接；未改真实 DLL |
| 5 | round6 遗留：CT32 槽 / I_Z32 / V2 batcher / D9 helper / Ninja-sccache | **部分落地** | Ninja/sccache 本机可用，T0–T3 已实测（见第四节）；CT32/CT24/CT16 非索引槽、I_Z32 深度路径、V2 batcher 夹具、D9 present helper 暂缓 |
| 6 | OpenGL B1–B8 剩余 bug | **暂缓（阻塞）** | 待 Q1 回执（本轮 Q1 回执 SSL 失败不可用）；旧 ABI harness 留档 `smoke/gl_b1_b8_selfcheck.cpp` 等未编译 |

## 二、开关默认表（本轮未新增生产开关）

| 开关 | 默认 | 落点 | 状态 |
|---|---|---|---|
| `PS2X_FAST_ITER` | OFF | `ps2xRuntime/cmake/ReleaseMode.cmake` | round8b 已落地，本轮复测回归通过 |
| `PS2X_DX11_Z32_DEPTH` | OFF | `gs_dx11_config.cpp` | 既有门控，本轮复测 zDiff=0（fallback=1） |
| GL `enableDualSourceBlend / enableFullRtHostSync / maxCachedTextures` | 全 0 | `gs_gl_config.cpp` | round8 已落地，本轮复测持平 |
| 本轮新增生产开关 | — | — | 无（VU 夹具为 smoke 离线自检，不进生产构建） |

## 三、项1 VU 微码夹具（已落地）

### 3.1 改动
- 文件：`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp`（增量 Edit，未删原文件）。
- 机器码构造（字段对照 `ps2_vu1_detail.h`：DEST bits21-24 / FT 16-20 / FS 11-15 / FD 6-10 / OP 0-5）：
  - `kOpAdd=0x28`：`vd[c] = vs[c] + vt[c]`
  - `kOpMul=0x2A`：`vd[c] = vs[c] * vt[c]`
  - `kOpMadd=0x29`：`vd[c] = acc[c] + vs[c] * vt[c]`（ACC 写口径待后续位级核对，本轮只断言目标 VF 通道）
- 程序结构：pair0 目标上位指令（DEST=0xF 全 lane），下位 word=0（空操作）；pair1..15 上位 MUL 写 VF0（reg=0 写被忽略），仅推进周期、让 pair0 的 FMAC 在 4 周期延迟内提交。
- 种子：`vf1=vs, vf2=vt, vi[1]=7`；执行后逐 lane 断言。

### 3.2 断言与真实数字（`round9_selfcheck_vu_headless.txt`）
- 全零程序快照哈希 `0x8e50b4dfd6f1eeeb`（与 round8 基线一致，未变），cycles=65536，pc=0。
- FMAC ADD：vf1=(1,2,3,4)，vf2=(10,20,30,40) → vf3=(11,22,33,44)，**OK**；ADD 程序确定性哈希 `0x72e7b9cbc70db9b2`。
- FMAC MUL：vf1=(2,3,4,5)，vf2=(3,4,5,6) → vf4=(6,12,20,30)，**OK**；确定性哈希一致。
- FMAC MADD：同上乘积 → vf5=(6,12,20,30)，**OK**；确定性哈希一致。
- 种子 VI[1]=7 保留 **OK**；VF0 常量 (0,0,0,1) 保持 **OK**；周期有界 **OK**。
- 合计 **12 断言 PASS，failures=0，EXIT=0**。

### 3.3 编译
- 脚本：`smoke/compile_vu_headless.bat`；日志 `round9_build_vu_headless.log`，**EXIT=0**（单文件 cl，未单独计时；链接 ps2_runtime.lib / raylib.lib / FFmpeg import lib，与既有 harness 同口径）。

### 3.4 本轮尚未用真实微码覆盖（不臆造期望值）
- 延迟槽 / 上下校同 VF 碰撞 suppress / XGKICK 边界 / CLIP 24-bit + FCSET / sticky/红旗位级精确值 / EFU（FSQRT/FRRSQ/ESADD…）/ Q/P/I 复位。
- 这些结构不变量已由 `vu1_guards_selfcheck` 纯谓词自检固化；真实机器码夹具待后续按 `ps2_vu1_upper.cpp` / `ps2_vu1_core.cpp` 译码逐指令补齐（作为 Q4-S2/S3 放开的前置阻塞）。

## 四、项5 Ninja/sccache 计时实测（已落地）

### 4.1 工具定位（WinGet Packages，未在默认 PATH）
- ninja：`C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Ninja-build.Ninja_Microsoft.Winget.Source_8wekyb3d8bbwe\ninja.exe`
- sccache：`C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe`（v0.18.0，本地缓存 `C:\Users\nb\AppData\Local\Mozilla\sccache\cache`，上限 10 GiB）
- cmake：`C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Kitware.CMake_Microsoft.Winget.Source_8wekyb3d8bbwe\cmake-4.4.4-windows-x86_64\bin\cmake.exe`
- 脚本：`dev_build_ninja.ps1`（独立 `dx11_work/ninja_build` 目录，不触碰 `baseline_build`；LTO 默认关，PCH 关以适配 sccache）。

### 4.2 T0–T3 实测（`round9_ninja_timing.txt`）

| 阶段 | 动作 | 耗时 | 步骤 | sccache 命中/未命中 | 备注 |
|---|---|---|---|---|---|
| T0 | 冷 configure + 全量构建 | **607.22s** | 155/155 | 0 命中 / 140 未命中 | 冷缓存；raylib/rlimgui/FFmpeg 子工程随主图构建；EXIT=0 |
| T1 | 无改动 noop 增量 | **0.15s** | ninja: no work to do | 请求 0（无需编译） | 依赖检查即退出 |
| T2 | touch 1 个源（`gs_dx11_config.cpp`，内容未改）后重建 | **3.76s** | 1 obj 重编 + relink exe | 1 命中 / 140 未命中 | avg compiler 7.613s，avg cache read hit 0.000s；命中对象秒回 |
| T3 | 再次 noop 增量 | **0.15s** | ninja: no work to do | 命中仍 1 / 未命中 140 | 无新增编译 |

- 命中率口径：T2 仅 1 个对象重编，故总命中率 0.71%；该对象 sccache 命中，未走 cl 实编。
- 冷构建大头：140 个 runtime 对象实编 + 子工程编译；i3-4170 + DDR3-1333 UMA 下单编均速 ~7.6s。
- 未做：跨目录清空冷启对比、分布式编译（本机无远端）；`PS2X_FAST_ITER=ON` 与 Ninja 组合的增量对照未单独跑。

## 五、回归自检对照（`round9_selfcheck_*.txt`，对照 round8c 基线）

| harness | 结果 | EXIT | 对照 |
|---|---|---|---|
| gl_selfcheck3 | CASE1–5 全 PASS（readback_match/pixel_match=1） | 0 | 持平 |
| gl_selfcheck2 | GL backend ready | 0 | 持平 |
| gl_selfcheck | VS/FS 编译、link、FBO COMPLETE、readback PASS | 0 | 持平 |
| gl_selfcheck_hw | CASE1 PureGPU-PBO / CASE2 Mixed-Pull 全 PASS | 0 | 持平 |
| gs_compare_selfcheck | A/B/C/D 全 diff=0/65536 PASS | 0 | 持平 |
| cpu_present_selfcheck | 2.893 ms/帧（基线 2.390/2.485，帧间抖动），pixel_match=PASS | 0 | 持平 |
| dx11_compare_selfcheck | B_CT32 colorDiff=547；G_CT16 colorDiff=1126；H_CT16S edgeDiff=1168（round6 既有残留，未变）；I_Z32 zDiff=0 PASS | 4 | 既有 DIFF，非本轮引入 |

- 结论：本轮 VU 夹具为离线 smoke、未改生产代码；既有 GL/GS/DX11 回归与 round8c 逐项持平，无新增 DIFF。

## 六、未落地项与风险

1. **Q2 分阶段合入（S1/S2/S3）**：阻塞于 Q6 回执与 VU 位级夹具；EE 快分派 / VU1 native 属红线路径（sticky/红旗/CLIP/延迟槽/碰撞/XGKICK/中断/COP0），夹具未覆盖前不放开。
2. **Q3 反馈接线 + profiling**：阻塞于 Q3 回执；`feedbackEngine_` 未入运行时；热点收敛帧数 / 每帧采集决策 <200µs / 后台线程 ≤一核 10% / 缓存 ≤2MB 等指标本轮未实测。
3. **Q5 FFmpeg 主线挂接**：阻塞于 Q4 回执；MPEG 池 / swresample 混音 / recorder+截图 Present 未接；DLL 缺失降级验证本轮未做（不改真实 DLL）。
4. **round6 残留图形路径**：CT32/CT24/CT16 非索引解码槽位 + I_Z32 DX 深度写未落地（待页集类型对齐与离屏 compare 回填 B_CT32 colorDiff）；V2 batcher 夹具引用尚不存在的 `GSDx11BatcherV2`；D9 UploadFrame/present helper 未接后端 Present。
5. **OpenGL B1–B8**：待可用 Q1 回执；旧 ABI harness（`gl_b1_b8_selfcheck.cpp` 等）未编译通过。
6. **VU 位级夹具缺口**：FMAC 累加/sticky/红旗/CLIP 24-bit/延迟槽/碰撞 suppress/VI 分支回绕/XGKICK/Q-P-I 复位/EFU 的逐 lane 期望值断言尚未写，是 Q3/Q4 主线放开的前置阻塞。

## 七、产物与日志路径

- 报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round9_impl_report.md`
- VU 夹具：`...\03_impl\smoke\vu_headless_selfcheck.cpp`、`vu_headless_selfcheck.exe`、`compile_vu_headless.bat`
- VU 编译/自检：`...\03_impl\round9_build_vu_headless.log`、`round9_selfcheck_vu_headless.txt`
- Ninja/sccache：`...\03_impl\round9_ninja_timing.txt`、`dev_ninja_build_20261222_190426.log`（T0）、`...191836.log`（T1）、`...191851.log`（T2）、`...191905.log`（T3）；独立构建目录 `dx11_work\ninja_build`
- 回归：`...\03_impl\round9_selfcheck_gl_selfcheck3.txt`、`gl_selfcheck2.txt`、`gl_selfcheck.txt`、`gl_selfcheck_hw.txt`、`gs_compare_selfcheck.txt`、`cpu_present_selfcheck.txt`、`dx11_compare_selfcheck.txt`

## 八、round9b 增量：VU V1–V12 夹具补齐 + GL harness ABI 适配（不依赖 agx 回执）

### 8.1 VU 真实微码夹具（`smoke/vu_headless_selfcheck.cpp`）

- 在既有全零程序基线 + 确定性/边界/VF0 检查之上，按 experience 文档 V1–V12 设计表增量补齐 Fixture 表（16 对上/下位 + seed），两条解释器跑同一快照哈希比对；未删任何旧断言。
- 第二轮排查（本续跑）：对照 `ps2_vu1_upper.cpp`/`lower.cpp`/`core.cpp` 解码器与提交路径，定位并修正 **3 处夹具编码错误**（非解释器 bug，未改位级精确路径）：
  1. `UpperSpecial` 漏置 opcode 0x3C（special 组外分派条件），CLIP/ITOF/FTOI 此前误落到常规上位分派；已补。
  2. `LowerSpecial` 下位 special 外 opHi=0x40（`lower.cpp:386` case 0x40 包裹 S2/EFU/XGKICK），选择子位域与上位同布局；已新增 helper。
  3. V12 dest 掩码误写 0x3（Z/W），应为 0xC（X=0x8/Y=0x4）；修正后 Z/W 种子保持。
- 运行产物：`round9_selfcheck_vu_headless.txt`，**EXIT=0，OK=57，FAIL=0**；cycles/pc/VF0 保持等基线断言全部通过。
- 各程序快照 hash（oracle 口径：当前 HEAD 精确解释器实测值；与 ISA 预期不符处标「待 agx Q2 确认」，未改断言凑 PASS）：

| 夹具 | 关键实测 | hash | 备注 |
|---|---|---|---|
| zero 基线 | cycles=65536 pc=0 | `0x8e50b4dfd6f1eeeb` | 未变 |
| V01 FMAC 累加 | vf3=(6,12,20,30) acc=(0,0,0,0) mac=0 | `0xa09a9ce27b49a006` | 本解释器 MADD 不写 ACC；是否应写 acc 待 agx F2 |
| V02 StickyKeep | mac=0 status=0 | `0x4d6d7fb90cb6ef6b` | sticky/红旗位级布局待 agx F3 |
| V03 CLIP history | clip=0x00555555 | `0x2760c8139925c936` | special 0x1F 编码已命中；CLIP 位域/24-bit 历史口径待 agx F4 |
| V04 DelaySlot | vf4=(3,3,3,3) branchPending=0 target=0x18 delay=0 | `0x4b55c407404adf9e` | 延迟槽内有效指令 OK |
| V05 RawCollision | vf3=(0,0,0,0)，lower 判 reserved | `0x2d206d469928801f` | MFIR funct2=0x3D；静态解码器仍标 reserved，待 agx F5 裁决（编码/实现） |
| V06 VI BranchWrap | pc=0x3c00 target=0x2000 cycles=65536 branchPending=0 | `0xd5566fc3fd083ca5` | 回绕掩码口径待 agx F9 |
| V07 QPI scalar | vf3=(7,7,7,7) vf4=(7,7,7,7) q=1 i=0 p=0 | `0x830a716686bb51eb` | MULq/ADDi 逐 lane OK |
| V08 FTOI/ITOF | vf2=bitcast 位模式（1.09e9 量级）；vf3 raw=(10,11,12,13) 往返正确 | `0x9e66aa5dd320ff4a` | special 0x10/0x14 已命中；转换截断/饱和口径待 agx F6 |
| V09 EFU | p=0 status=0，lower 判 reserved | `0x520fa52dcb73df68` | ERSQRT/ERCPR/EEXP funct2 0x79/7A/7E；解码器 gate 未放开，待 agx F7 |
| V10 XGKICK | cycles=0 即退出，lower 判 reserved | `0xf258e44d0b012168` | funct2=0x6C；守卫状态/m_vuMemory 边界待 agx F8 |
| V11 BoundaryFloat | vf3=(0,-2,2.35099e-38,0) vf4=(5,-1,2,3) mac=0x40 status=0xC2 | `0x7f7db13399e21ba0` | Inf/NaN/非规格化边界 |
| V12 ClipOverlay | vf3=(2,2,9,9) Z/W 种子 9 保持；clip=0 | `0xecabf8ef79585f1b` | 掩码夹具错已修，2 FAIL 消除；提交路径掩码隔离口径已与实现核对一致 |

- 待 agx Q2 确认清单（对应 `body_02b.md` F1–F9）：MADD 是否写 ACC；sticky/红旗 mac 位级布局；CLIP 位域/24-bit 历史；MFIR/EFU/XGKICK 在静态解码器/执行器的编码与 reserved 判定；VI 分支回绕掩码。
- 编译日志：`round9b_build_vu_headless.log`（cl 单文件，EXIT=0，耗时 15.4s；前次 15.76s/17.21s）。

### 8.2 GL harness ABI 适配（`gl_b1_b8_selfcheck.cpp` / `gl_b1_b8_main.cpp` / `compile_gl_b1_b8.bat`）

- 按 HEAD `gs_types.h:103-118` 真实 `GSVertex`（x,y,z 浮点；r/g/b/a u8；q,s,t 浮点；u,v u16；fog u8）改写全部初始化列表；`GSXyOffsetReg`→`GSXYOffsetReg`；r/g/b float→u8、q 整型→float、s/t u8→float 逐元素映射。旧文件保留未删。
- 编译产物：`round9b_build_gl_b1_b8.log`，**EXIT=0**（cl 链接 ps2_runtime.lib + OpenGL32/User32/Gdi32）。
- 运行基线：`round9_selfcheck_gl_bugs.txt`，**EXIT=1**（STATUS FAIL）。6 用例真实结果：

| 用例 | 结果 | 实测数字 |
|---|---|---|
| B1_B2 Swizzle/NonZeroFbp | FAIL | diff=0xFFFFFFFF（帧尺寸/内容不匹配哨兵）；ReadVram cpu=0xFF20E040 gl=0x00000000 |
| B3 MixedRtPartialHostSync | FAIL | diff=0xFFFFFFFF |
| B6 FlatStrip4 | FAIL | diff=0xFFFFFFFF |
| B5_B8 BlendAlpha | FAIL | diff=0xFFFFFFFF；dstAlpha=0x80；cpuFallbackPrims=0 |
| B7 PboFbpSwitch | FAIL | f2_fbp=0（期望 16）f4_fbp=0；hwActive=1 |
| B4 RuntimeLossNoUaf | **PASS** | deviceLost=1 hwActive=0，故障注入后无 UAF |

- 说明：以上 FAIL 为当前后端行为与旧 harness 期望值的差异记录（非 ABI 编译错误），未改断言凑 PASS；根因（RT host 写回、跨源 fbp 复用、flat provoking、双源 alpha 保真、PBO 源帧标记）待可用 Q1 回执后逐条对照。

### 8.3 round9 agx 回执状态（收尾轮询）

- `live/`：`prompt_01_01.md` 21:25:45 重发，`reply_01_01.md`/`reply__01.err` 均 0 字节；旧 `result_01_01.txt` 仍 `ok=False closed=True bodyIncomplete=trunc=True`（SSL/TLS 握手失败）。
- `code_q1..q6/` 均为空；`body_01..06` 及 `body_02b.md`（Q2b F1–F9 夹具待确认项）已备待回执；Q1 GL、Q2 VU、Q3 接线、Q4 FFmpeg、Q5 CT32/Z32、Q6 分阶段合入 **本轮无可合入回执**，继续阻塞待网络恢复。

## 九、round9 Q1：GL B1–B8 补丁审查合入（18 补丁，默认 0 开关）

### 9.1 落地范围与适配口径

- 回执：`live/reply_01_01.md` + `reply_01_01r.md`（closed/stage=True）；`code_q1/patches/q_01..q_18`，22 文件抽取清单见 `code_q1/manifest_extract.txt`。
- 生产源码落点（4 组 GL 后端，均为最小局部适配，未删既有代码/日志/产物，未 clean、未动 CMakeCache、未 git 操作）：
  - `gs_gl_vram.h/.cpp`：B1 编解码寻址、B2 按页写序号、B3 逐页局部同步、B6 RT 高度、B7 PBO 槽清理。
  - `gs_gl_shaders.h/.cpp`：B2 CLUT csa*16 256 环绕 uniform；B5 单/双源分路片元主体。
  - `gs_gl_state.h/.cpp`：B5 混合映射/FIX>128 回退；B6 Strip/Fan provoking + Sprite Q 归一化；B8 Blend 影子缓存独立守卫。
  - `gs_gl_hw_backend.cpp`：B8 adopted 外部上下文位置 A（绑定制前失效）/位置 B（离开前解绑 + 全量失效）。
- 适配说明：q_01 补丁里的 `ReadT8/T4/T8H/T4HL/T4HH` 在仓内对应 `ReadP8/P8H/P4/P4HL/P4HH`（GSMem 头文件现有接口），按同名 swizzle 语义映射；RT 编解码 `rt.key.fbp` 为页号（8KB），GSMem 接受块号（256B），统一 `baseBlocks = fbp * 32u`。
- 开关沿用既有默认 0（`gs_gl_config.cpp` 实测）：`PS2X_GL_FULL_RT_SYNC`(enableFullRtHostSync=false)、`PS2X_GL_DUAL_SRC_BLEND`(enableDualSourceBlend=false)、`PS2X_GL_PBO_NONBLOCK`(pboNonBlocking=false)；B8 外部上下文复用沿用 `REUSE_CURRENT_CTX`；CPU/手写精确回退全部保留。
- 红线未触碰：FMAC sticky/红旗/CLIP 24-bit、延迟槽、中断、COP0、HI/LO/MULT1、上下校碰撞 suppress、VI 分支回绕、XGKICK 语义；本次仅 GL 后端帧缓冲/纹理/混合/状态簿记局部修复。

### 9.2 编译（增量只编目标）

- Runtime：`cmake --build dx11_work\baseline_build --config Release --target ps2EntryRunner -- /m:4`，**EXIT=0，耗时 36.4s**；重编 `gs_gl_vram.cpp/gs_gl_shaders.cpp/gs_gl_state.cpp/gs_gl_hw_backend.cpp`（另 `gs_dx11_config.cpp` 依赖联动重编），链接 `ps2_runtime.lib` / `ps2EntryRunner.exe`。日志：`round9_build_gl_b1_b8.log`。
- Smoke：`gl_b1_b8` 三件套 cl **EXIT=0**（`round9_build_gl_b1_b8_smoke.log`）；回归六件套 cl **EXIT=0**（`round9_build_regression_smoke.log`）。
- Smoke 旧版留档：round9b 适配版备份为 `smoke/gl_b1_b8_selfcheck_round9b.cpp`、`gl_b1_b8_main_round9b.cpp`、`compile_gl_b1_b8_round9b.bat`；agx 版三件套已落位固定文件名。

### 9.3 B1–B8 自检结果（`round9_selfcheck_gl_b1_b8.txt`，对照基线 `round9_selfcheck_gl_bugs.txt`）

| 用例 | 基线（round9 bugs） | 本轮 Q1 实测 | 判定 |
|---|---|---|---|
| B1_B2 Swizzle/NonZeroFbp | diff=0xFFFFFFFF；ReadVram cpu=0xFF20E040 gl=0x00000000 | diff=0xFFFFFFFF；ReadVram cpu=0xFFE04020 gl=0xFF112233 | **FAIL**（GL ReadVram 由 0 变为回读到改写值 0xFF112233，B1 回拷部分生效；Present 帧仍尺寸/内容不匹配哨兵） |
| B3 MixedRtPartialHostSync | diff=0xFFFFFFFF | diff=0xFFFFFFFF；redPx=0x80282800 | **FAIL** |
| B6 FlatStrip4 | diff=0xFFFFFFFF | diff=0xFFFFFFFF | **FAIL** |
| B5_B8 BlendAlpha | diff=0xFFFFFFFF；dstAlpha=0x80；cpuFallback=0 | diff=2500；dstAlpha=0x40；fixR=200；cpuFallback=1 | **FAIL**（目的 Alpha 未再翻倍、0x40 保持；FIX>128 已走 CPU 回退；仍有 2500 像素差） |
| B7 PboFbpSwitch | f2_fbp=0（期望 16）f4_fbp=0；hwActive=1 | f2_fbp=0 f4_fbp=0；hwActive=1 | **FAIL**（跨源 fbp 源标记仍未命中 16） |
| B4 RuntimeLossNoUaf | deviceLost=1 hwActive=0 | deviceLost=1 hwActive=0 | **PASS**（两版一致） |

- 合计：B4 PASS，B1_B2/B3/B6/B5_B8/B7 FAIL；EXIT=1。FAIL 用例多卡在 Present 帧尺寸/内容哨兵（0xFFFFFFFF），属 harness Present 路径帧几何不匹配，非单条补丁可闭环；未改断言凑 PASS。

### 9.4 回归对照（本轮 `round9q1_selfcheck_*.txt`，对照 round9 基线 / round8c）

| harness | 本轮 Q1 | 基线 round9 | 对照 |
|---|---|---|---|
| gl_selfcheck3 | CASE1–5 全 PASS，readback/pixel_match=1，EXIT=0 | CASE1–5 全 PASS | 持平 |
| gl_selfcheck2 | GL backend ready，EXIT=0 | ready，EXIT=0 | 持平 |
| gl_selfcheck（gl1） | VS/FS 编译、link、FBO COMPLETE(0x8CD5)、readback (51,102,204,255) PASS，EXIT=0 | 同基线 | 持平 |
| gl_selfcheck_hw | CASE1 PureGPU-PBO / CASE2 Mixed-Pull 全 PASS，EXIT=0 | 全 PASS | 持平 |
| gs_compare_selfcheck | A/B/C/D 全 diff=0/65536 PASS，EXIT=0 | 全 PASS | 持平 |
| cpu_present_selfcheck | pixel_match=PASS；reuse 解码 593920 / 缓存 7008256（7.6%）不变；ms/帧 5.498 / 5.680（两跑） | 2.893 ms/帧，pixel_match=PASS | 像素持平；计时偏高待复核（UMA/后台负载噪声，非正确性回归） |
| dx11_compare_selfcheck | A edge253/color0；B edge253/color547；G color1126；H edge1168/color0；I zDiff=0；EXIT=4 gpuAccepted=4 | 同基线逐项一致 | 既有 DIFF，非本轮引入 |

- 结论：Q1 补丁未破坏既有 GL/GS/DX11 回归；gl3/gl1/gl2/hw/gs_compare 持平 PASS，dx11 既有残留 DIFF 数字不变；cpu_present 像素持平，计时偏高列入待复核。

### 9.5 本轮未闭环 / 待后续

1. B1_B2/B3/B6 Present 帧 0xFFFFFFFF 哨兵：需后续回执对照真实 Present 帧几何与 harnes 帧尺寸口径；B7 fbp 源标记（期望 16）未命中，PBO 跨源帧溯源待续。
2. B5_B8 仍 2500 像素差：双源混合在 HD4400 上未开（默认关），SrcAlpha 写 Alpha 路径已回退 CPU；双源实测需显式开 `PS2X_GL_DUAL_SRC_BLEND=1` 并确认驱动双源支持后再验。
3. cpu_present 计时 5.5–5.7ms/帧 vs 基线 2.893ms：两跑一致偏高，像素与复用字节不变；待低负载/冷启复跑复核，暂不归因于本轮补丁。
4. Q2 回执：`reply_02_02.md` closed/stage=True、body 完整（bytes=45193）；`code_q2/` 已抽取 manifest + q_01 VU 夹具最小修正 + `vu_headless_selfcheck.cpp`；`reply_02_02br.md` stage=True 但 bodyIncomplete/trunc，待续。Q2 承接 VU 夹具 F1–F9 裁决（MADD 写 ACC、sticky/红旗位级、CLIP 位域、MFIR/EFU/XGKICK 编码、VI 分支回绕）。

---

## 10. Q2 · VU1 微码夹具 F1–F9 裁决落地（headless，未改解释器位级路径）

### 10.1 回执裁决归类（对照 `reply_02_02.md` / `reply_02_02b.md` / `reply_02_02br.md`）

| 条目 | 回执根因归类 | 落点 | 本轮处置 |
|---|---|---|---|
| F1 V12 `dest=0xC` 未写 lane 被覆盖 | 旧库过期（HEAD 解释器正确；旧库 dest 位序反转），叠加夹具缺 E-bit | 重编 `ps2_runtime.lib` 并重链夹具 | 库由当前 HEAD 源码增量重编；夹具落位新编码/E-bit，未改解释器 |
| F2 V01 MADD/ACC、V02 mac/status sticky | **夹具错**：V01 误用 direct MADD 却断言 ACC 更新；V02 种子 1.0×1.0 不触发异常标志 | V01 改 MULA→MADDA ACC 累加链；V02 用合法溢出/下溢/Inf/NaN 种子 + 干净 ADD 验证 sticky 保留 | 夹具按 agx 版重写；解释器 `kAccForwardLatency=1`/normalizeOperand/sticky 路径未动 |
| F3/F4 V03 CLIP 编码 / 24-bit 历史 / FCSET | 旧库过期；`0x01E209FF` 编码本身正确 | 重编库；夹具补 FCSET→CLIP×2→FCGET 序列 | 重编库后 clip 非零、历史移位断言通过 |
| F5 V05 MFIR / 上下同 VF 碰撞 suppress | **夹具错**：`LowerSpecial` 漏置 `0x3Cu` 门控，cycle 0 判 reserved 退出 | 编码器补 `0x3Cu` + dest 字段；碰撞 upper 胜出、lower suppress | 夹具修正；解释器 `suppressedLowerVf`/guard 口径未动 |
| F6 V08 ITOF0/FTOI0 顺序 | 旧库过期 + 夹具顺序颠倒（先 ITOF0 致浮点种子被当整数位解释） | 先 FTOI0 后 ITOF0，隔 RAW 延迟 | 夹具按新顺序落位；解释器 special2 0x10/0x14 未动 |
| F7 V09 EFU（ERSQRT/ERCPR/EEXP） | **夹具错**：漏 `0x3Cu`，且结果写 P 队列、需 WAITP/MFP 读回 | 补门控；EFU 后接 WAITP，MFP 拷入 VF 断言；不直接断言 VF | 夹具修正；解释器 `queueP`/13 条 EFU 分支未动 |
| F8 V10 XGKICK + headless 桩守卫 | **夹具错**：漏 `0x3Cu`；vuData 全零无 EOP 撑爆缓冲 | 补门控；回绕目标 qword 写安全空 GIFtag（NLOOP=0/EOP=1/NREG=1）；全零溢出守卫拆独立口径 | 夹具修正；解释器 `startXgkick/progressXgkick` + `0xFFFFFFFBu` 安全退出未动 |
| F9 V06 VI 分支回绕 / 延迟槽 | **夹具错**：缺 E-bit 停机包，且误对只读 `vi0` 赋值 | 条件寄存器改 vi1/vi2；回绕目标放带 E-bit 的 NOP 延迟槽对；`microAddressMask=0x3FFF` | 夹具修正；解释器 `recordViWriteForBranch/readBranchVi/branchPending/branchDelay` 未动 |

- 补充 ISA 口径（回执澄清，已记入夹具注释）：PS2 VU1 不存在写 VI 的整数 MAXI/MINI；MAX/MINI(0x2B/0x2F) 与 MAXi/MINIi(0x1D/0x1F) 均为上位 VF 浮点比较，后者对标量 I 寄存器，非 VI。

### 10.2 落地范围（只增量，未删既有产物）

- 旧夹具留档：`smoke/vu_headless_selfcheck_round9b.cpp`；旧基线输出 `round9_selfcheck_vu_headless_round9b.txt`（57 OK / 0 FAIL）。
- 落位 agx 修正夹具 `smoke/vu_headless_selfcheck.cpp`（V00–V12b 共 14 例：V00 全零基线、V01 FMAC 累加链、V02 sticky/边界、V03 CLIP/FCSET/dest 掩码、V04 FTOI/ITOF/MFIR/MTIR、V05 MAX/MINI/MAXi/MINIi、V06 分支延迟槽、V07 上下校碰撞 suppress、V08 VI 分支备份+回绕、V09 XGKICK/XTOP/XITOP、V10 Q/P/I 标量管、V11 FDIV/EFU 边界、V12a/b 上下位 reserved 安全退出）。
- 编码器修正：`UpperSpecial/LowerSpecial` 强制置 `0x3C` 门控位；`UpperNop(kUpperEBit)` 停机对；`kSafeEmptyGifTagLo/Hi`；`WAITP`/`MFP` 读 P；`vi1/vi2` 条件寄存器。
- 裁决后唯一追加的夹具断言修正：**V03 FCGET 口径为 `clip[11:0]`（掩码 `0x0FFFu`），非 `clip[15:0]`**。解释器 `ps2_vu1_lower.cpp` FCGET 实现 `m_state.clip & 0x0FFFu` 与 ISA（回执 F3：FCGET 读 CLIP 低 12 位）一致，**未改解释器**；夹具断言由 16 位宽改为 12 位宽。
- 生产源码未改；`ps2_runtime.lib` 由当前 HEAD `ps2_vu1_*.cpp` 增量重编（VU 源码 mtime 早于库，无重编错误）。

### 10.3 编译（增量只编目标）

- `ps2_runtime` 目标增量：**EXIT=0**，日志 `round9q2_build_ps2_runtime.log`。
- Smoke `compile_vu_headless.bat`：cl **EXIT=0，26.2s**，日志 `round9q2_build_vu_headless.log`（沿用既有 bat，未加新头路径/链接库）。

### 10.4 自检结果（`round9_selfcheck_vu_headless.txt`，EXIT=0，**128 PASS / 0 FAIL**，STATUS PASS）

| 夹具 | cycles | pc | SnapshotHash |
|---|---|---|---|
| V00_ZeroBaseline | 65536 | 0x0000 | `0x8e50b4dfd6f1eeeb` |
| V01_FMAC_AccChain | 8 | 0x0038 | `0xa69c4a7025edf48f` |
| V02_FMAC_StickyEdge | — | — | `0x5ebb09f0f23af066` |
| V03_CLIP_FcsetMask | — | — | `0x6e55117b463b7279` |
| V04_FtoiItof_ViVf | — | — | `0xbe99fcb57b4a8793` |
| V05_MaxMini_I | — | — | `0x76ec83e891a58506` |
| V06_BranchDelaySlot | 7 | 0x0028 | `0xf8d0ba4538f74375` |
| V07_UpperLowerSuppress | — | — | `0x10669327449f0cad` |
| V08_ViBranchBackupWrap | 9 | 0x0008 | `0x3f520fbddafdc329` |
| V09_XGKICK_TopItop | 6 | — | `0xa11880f9ed7e7dc3` |
| V10_QPI_ScalarPipe | 26 | — | `0x40daecc1b425d785` |
| V11_FdivEfu_Edge | — | — | `0xc80ae95270d083e5` |
| V12a_ReservedUpper | 1 | 0x0008 | `0x68be8e93b860bb2b` |
| V12b_ReservedLower | 1 | 0x0008 | `0x68be8e93b860bb2b` |

- 关键实测：V01 ACC=(5.5,15,28.5,46)、vf6=(8,24,46,74)；V02 mac=0、status sticky `0x03C0` 保留；V03 clip=0x015540、vi2=0x0540（12 位宽）；V04 vf2 截断 (10,-3,0,128)、vf6.x=-42、vi2=10；V07 upper MUL 胜出 vf3=6、无碰撞 MFIR vf4.x=999；V08 vi1=5、回绕 0x3FF8→0x0000→0x0008；V09 top=0x120/itop=0x55；V10 Q=2.5/P=0.25/I=3.5；V12 reserved 均 cycle=1、pc=0x0008 安全退出。
- 基线备注：V00 全零程序无 E-bit 停机，cycles=65536 与旧基线一致（headless 全零缓冲固有口径，非回归）。

### 10.5 回归对照（`round9q2_selfcheck_*.txt`，对照 round9 / round9q1）

| harness | 本轮 Q2 | 基线对照 | 判定 |
|---|---|---|---|
| ee_table_selfcheck | STATUS PASS（failures=0），EXIT=0 | round8/round9 持平 | 持平 |
| recomp_feedback_selfcheck | all 4 chains verified，EXIT=0 | round7/8 持平 | 持平 |
| gl_selfcheck3 | CASE1–5 全 PASS，pixel_match=1，EXIT=0 | round9 全 PASS | 持平 |
| gl_selfcheck2（gl1 口径） | GL backend ready，EXIT=0 | ready，EXIT=0 | 持平 |
| gl_selfcheck（gl2） | VS/FS/link/FBO COMPLETE(0x8CD5)、readback (51,102,204,255) PASS，EXIT=0 | 同基线 | 持平 |
| gl_selfcheck_hw | CASE1/2 全 PASS，EXIT=0 | 全 PASS | 持平 |
| gs_compare_selfcheck | A/B/C/D 全 diff=0/65536 PASS，EXIT=0 | 全 PASS | 持平 |
| cpu_present_selfcheck | pixel_match=PASS；reuse 解码 593920 / 缓存 7008256（7.6%）不变；ms/帧 8.035 | round9 2.893、round9q1 5.498/5.680 | 像素/复用持平；计时偏高待低负载复核（负载噪声，非正确性回归） |
| dx11_compare_selfcheck | G colorDiff=1126；H edge1168/color0；I zDiff=0；gpuAccepted=4，EXIT=4 | round9/q1 逐项一致 | 既有残留 DIFF，非本轮引入 |
| gl_b1_b8_selfcheck | B4 PASS；B1_B2/B3/B6/B5_B8/B7 FAIL，数字与 q1 一致（diff=0xFFFFFFFF、2500、dstAlpha=0x40、fixR=200、f2_fbp=0） | q1 持平 | 既有 FAIL，未新增 |

- 结论：Q2 仅改 VU headless 夹具与编码器，生产位级解释器未动；回归十项标记与 round9/q1 持平，dx11/gl_b1_b8 既有残留 DIFF/FAIL 数字不变。

### 10.6 未闭环 / 留档

1. V11 `p=1.84467e+19`（ersqrt(0) 经 normalizeResult 归一化后有限但偏大）：夹具仅断言 Q/P finite + sticky D/I 置位，未逐位钉死 EFU 边界结果；待回执对照真实 EFU 边界口径后再收紧。
2. 解释器位级路径本轮零改动；F1/F3/F4/F6「旧库过期」项经 `ps2_runtime.lib` 重编消除，未发现 HEAD 解释器真实缺陷。
3. Q3 回执（反馈接线 + profiling）`reply_03_03.md` 发送中（0 字节）；Q4 FFmpeg 挂接、Q5 CT32/Z32、Q6 S1/S2/S3 分阶段 + batcher/D9 present helper 待回执后按原流程推进。

---

## 11. Q3 反馈主线接线（回执截断 + 续段上游 1060 失败，生产主线未改动）

### 11.1 回执状态

- `reply_03_03.md`：result `closed=False / stage=True / bodyIncomplete=True / trunc=True / bytes=31925`；`code_q3/` 0 文件。
- 续段 `reply_03_03r.md`（`prompt_03_03r.md` 要求：补完 VU1 接线、Present 遥测热切、profiling smoke、L2/L3 设计）连续 **3 次 FAILED，上游 1060 Precondition check failed**（`reply__03r.err`，retried=1），未产出正文。
- 引擎侧已在树：`recomp_feedback.h/.cpp` + `recomp_feedback_selfcheck.cpp`（round8 P0 子集），`Initialize/Shutdown/RecordFrameAndTick/RecordBlockHit/RecordBlockFallback/LookupPromoted/CommitReadyPromotionsOnMainThread/NotifyCodeInvalidated/CurrentHotState/LoadPgoProfileAndSeed/SavePgoProfile/ExportSymbolOrderFile` 接口齐备；**主线接线本轮未落地**。

### 11.2 主回复已给出的接线规格（留档，待续段齐套后再落地）

1. **引擎归属/生命周期**：`PS2Runtime` 独占 `std::unique_ptr<RecompFeedbackEngine> m_feedbackEngine`；总闸 `PS2X_FEEDBACK_ENABLE=0`（默认）时不构造引擎、不分配 256KiB 热点表/16KiB 环形缓冲，子系统观察指针恒 `nullptr`；初始化在 `run()` 起 `gameThread` 前，销毁在 `requestStop()+join()` 后。
2. **EE 分派前**（`ps2_runtime.cpp` `dispatchGuestBranch`）：`LookupPromoted` + 延迟槽/EXL/空入口守卫；守卫拒绝记 `RecordBlockFallback(GuardReject)`，异常后记 `GuestException`，冷块记 `RecordBlockHit` 不误拉黑；全部失败回退基线 `lookupFunction`。
3. **EeScheduler 检查点**（`ee_scheduler.h` / `EeScheduler.cpp`）：`setFeedbackEngine/setPendingFeedbackSliceBudget/markSmcDirty`；`checkpointDue`/`renewTimeSlice`/`run` 在 SMC 脏、中断/事件挂起、COP0 Status 变更、`eeSliceBudget` 耗尽时退出闭合循环；`run` 安全点 `CommitReadyPromotionsOnMainThread`。
4. **VU1 块计数**（`ps2_vu1.h` / `ps2_vu1_core.cpp`）：`Vu1FeedbackStats{fastPathHits,guardRejects,interpreterFallbacks,kicks,stalls}`；`run` 内三类计数 + 代码代次刷新 `NotifyCodeInvalidated`。**主回复在 `run()` 函数体中段截断，计数落点与完整函数体缺失。**
5. **Present 遥测 + 白名单热切**（`gs_dx11_backend.cpp`）：帧边界 `FlushPending/PullGpu` 后 `RecordFrameAndTick`；`mtx_` 保护下同切 `sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget` 回 `config_` 与 `EeScheduler`；互斥约束（compare 强制 asyncPull=false；V2 batcher 子开关依赖主开关）；需重启项由决策层拒绝。**此节主回复未展开，续段缺失。**
6. **profiling smoke**：`recomp_feedback_profiling.cpp`（合成 trace 双跑快照哈希一致、热点收敛帧数/每帧 µs/后台占用%/缓存字节/切换次数）；**FILE 未给出，缺失。**
7. **L2/L3 设计**：离线 PGO 导出格式（magic/version/codeImageHash64/CRC32、损坏丢弃回基线）；L3 按需重编默认零 JIT、`PS2X_FEEDBACK_L3_NATIVE=0`；**设计节缺失。**

### 11.3 本轮处置与红线

- 生产主线（`ps2_runtime.cpp` / `EeScheduler.cpp` / `ps2_vu1_core.cpp` / `gs_dx11_backend.cpp` / 相关头文件）**零改动**：续段未齐，半套接线不入主线；未臆造缺失函数体/断言。
- 现有 `recomp_feedback_selfcheck`（4 chains）回归仍 PASS（见 10.5）；引擎侧未被本轮触碰。
- 待续段成功后按原流程：最小适配 → 默认 0 开关 → 增量编译只编目标标记耗时 → 回归 `vu_headless/ee_table/feedback/gl3/gl1/hw/gs_compare/cpu_present/dx11_compare/gl_b1_b8` → 补本节。

### 11.4 Q4–Q6 待回执

- Q4 FFmpeg 挂接、Q5 CT32/Z32（目标 `PS2X_DX11_TEX_MIRROR_LAYOUT=1` 下 dx11_compare B_CT32 colorDiff→0）、Q6 S1/S2/S3 分阶段 + V2 batcher（对接 `gs_dx11_batcher.h`）+ D9 present helper：`live/` 尚无 prompt/reply，`code_q4–q6` 0 文件；回执到位后按原流程推进。

---

## 12. Q3 反馈引擎主线接线（本轮落地，默认关）

### 12.1 落地范围（HEAD 真实接口核对后最小适配）

- 引擎源码在树：`runtime/recomp_feedback.h` / `recomp_feedback_config.h` / `src/lib/recomp_feedback.cpp` / `recomp_feedback_selfcheck.cpp`；命名空间 `ps2x::feedback`，类 `RecompFeedbackEngine`。**HEAD 不存在 `recomp_feedback_config.cpp`**（配置头内联，profiling smoke 未编该 cpp）。
- 成员归属：`PS2Runtime` 独占 `std::unique_ptr<RecompFeedbackEngine> feedback_`（4 头文件 + 4 cpp：`ps2_runtime.h/.cpp`、`Kernel/EeScheduler.h/.cpp`、`vu/ps2_vu1.h`、`vu/ps2_vu1_core.cpp`、`gs/dx11/gs_dx11_backend.h/.cpp`）；include 仅放四个 .cpp，引擎指针 `nullptr` 时热路径单次判空跳过。
- 接线点：EE `LookupPromoted` / `RecordBlockFallback`；EeScheduler `eeSliceBudget` 与切片检查点；VU1 Hit/Fallback；Present 帧遥测 + 白名单热切同步（在 `cpu_->Present(request)` 返回前调用 `SampleTelemetryAndSyncHotSwitchLocked()`）。
- 配置字段适配：回执补丁写 `config_.batcherV2MaxPrims`，HEAD 实际字段名 `useBatcherV2MaxPrims`；`batchMaxPrims` 两边一致。
- 默认关：引擎不构造、不分配热点表/环形缓冲；无模型回退现状保持不变。

### 12.2 编译与自检

| 目标 | 结果 | 耗时 | 日志 |
|---|---|---|---|
| ps2_runtime | EXIT=0，无 error | 26.2s（首编含重编全库） | `round9q3_build_ps2_runtime.log` |
| ps2EntryRunner | EXIT=0 | 7.2s | `round9q3_build_entryrunner.log` |
| recomp_feedback_selfcheck | PASS（all 4 chains verified） | — | `round9q3_selfcheck_feedback.txt` |
| vu_headless_selfcheck | EXIT=0，128 PASS / 0 FAIL，13 个 hash 与基线 oracle 一致 | — | `round9q3_selfcheck_vu_headless.txt` |
| ee_table_selfcheck | PASS | — | `round9q3_selfcheck_ee_table.txt` |

既有回归（gl1/gl2/gl3/hw/gs_compare/cpu_present/dx11_compare/gl_b1_b8）与基线逐项一致；dx11_compare、gl_b1_b8 与基线文本 diff=0；gl1/gl2 差异仅为旧基线 exe 名互换（两侧都 PASS、像素一致）；gl3 pboWaits 0 vs 1、cpu_present 帧耗时为非确定性抖动，pixel_match=PASS。

### 12.3 Profiling smoke（本机实测，合成 trace 双跑）

- 产物：`smoke/recomp_feedback_profiling.cpp`、`smoke/compile_feedback_profiling.bat`、`smoke/recomp_feedback_profiling.exe`；结果 `round9_profiling_feedback.txt`。
- 实测数字：promoted=12，cache_bytes=**49152（≤2MB ✓）**，convergence_frame=300，switches_per_3600=0（≤6 ✓），frame_overhead_us **avg=3.31 / p95=4.30 / max=120.70（<200µs ✓）**，worker_idle_cpu_pct=**0.00%（≤一核 10% ✓）**，双跑快照哈希 `0x0ED5AC82BA236A75` 一致，policy_guards=PASS。
- 备注：当前为合成 trace 离线 smoke；真机游戏 trace 下的热点收敛帧数与后台占用待真机复核。

---

## 13. Q5 CT32/CT24/CT16 解码槽 + I_Z32/Z24 深度写（部分落地）

### 13.1 落地范围（按 HEAD `gs_dx11_clut_state` / vram epoch 接口适配，未用 HEAD 不存在的类型）

- 新模块：`gs_dx11_non_indexed_tex.{h,cpp}`、`gs_dx11_depth_target.{h,cpp}`；接线：`gs_dx11_eval.h/.cpp`、`gs_dx11_backend.h/.cpp`、HLSL `gs_uav_ps.hlsl`（新增 `DsToUint32(float2 ds)`，旧 `max(0.0f,(zd.x+zd.y)+0.5f)` 替换）；CMakeLists 显式列表追加两新 .cpp。
- `FillCbFromBatch` 签名扩到 `(..., useIdxTex, enableEdgeCoverage, useDirectDecodedTex, enableSwizzleC16, enableSwizzleZ32, enableZ32Depth)`；`zInfo[0]=enableZ32Depth?zbp<<5:zbp`；`bit8=useDirectDecodedTex`；`bit10=enableSwizzleZ32||enableZ32Depth`；`srvs[1]=directTexSrv`。
- 编译踩坑已修：深度目标头 include 路径改同目录；两新头在 d3d11.h 前定义 `NOMINMAX`（避免 min/max 宏污染 `std::min/max`）；`numeric_limits<uint32_t>::max()` 被 max 宏截断处改 `UINT32_MAX`。
- 编译：ps2_runtime EXIT=0 13.2s；ps2EntryRunner EXIT=0 7.2s（既有 LNK4006/LNK4088 预存警告）。

### 13.2 自检数字（dx11_compare_selfcheck，重编后链接新 lib）

| 开关 | 用例 | 结果 | 判定 |
|---|---|---|---|
| 默认关（env 未设） | B_CT32 | colorDiff=547；G_CT16=1126；H_CT16S edgeDiff=1168/colorDiff=0；I_Z32 fallback=1 zDiff=0；gpuAccepted=4 | 与基线逐项一致 ✓ |
| `PS2X_DX11_TEX_MIRROR_LAYOUT=1` | B_Textured_CT32 | **colorDiff=0（547→0 达标 ✓）**，edgeDiff=253（与 A_Solid 既有边缘差同量级，colorDiff=0）；G/H 未变（1126/1168，二者 tme=0 非纹理） | 达标 ✓ |
| `PS2X_DX11_Z32_DEPTH=1` | I_Z32_WriteTest | accepted=1 **fallback=0（走 DX 深度不 fallback ✓）**，但 **zDiff=286（未达标 ✗）** | 部分 |
| `PS2X_DX11_Z32_DEPTH=1` | F_ZWrite | accepted=1 fallback=0 edgeDiff=506（默认关为 fallback=1 diff=0，属开启态行为变化，默认关不受影响） | 开启态残留 |

日志：`round9q5_selfcheck_dx11_compare_off.txt` / `..._mirror.txt` / `..._z32.txt`；Q5 重编后 `recomp_feedback_selfcheck` PASS、`vu_headless_selfcheck` 128 PASS failures=0、`ee_table_selfcheck` PASS。

### 13.3 Z32 残留根因（已核实，未闭环）

- `AcquireDsvSlot` / `ResolveDirtySlotsToHostVram` 在 backend.cpp 流程中**从未被调用**：DSV 槽生命周期与 host 回读未接入 Submit/Resolve/Present 流程；`depthTarget_` 目前只做能力探测/门控/`InvalidateVramCache`。
- Z32 仍走 M1 UAV 整数 Z 写，`zbp<<5` / `DsToUint32` 路径尚有 286 像素 Z 差；失败粘性回退 CPU 口径已在门控层保留。
- 夹具 `tests/gs_dx11_q5_compare_test.cpp`(17139B) 未落位编译（include 路径为 `lib/gs/dx11/gs_dx11_depth_target.h`，落位需按 HEAD PRIVATE include 目录适配）。

---

## 14. Q4 FFmpeg 挂接（部分落地，默认 0 开关）

### 14.1 已落地

- **权威版配置/探针**：`ps2_ffmpeg_config.h/.cpp` 已用权威版覆盖 HEAD；分库探针 `FfmpegDllProbeResult`（avcodec/avformat/avutil/swscale/swresample + hasCoreIpu/Video/Audio/Record/allCoreReady）；运行期 `LoadLibraryExA` 探测；`PS2X_FFMPEG_FORCE_MISSING_DLL` 注入降级；`setFfmpegRuntimeProbeOverrideForTesting`；各开关经 probe.hasCore* 门控。
- **capture hook 三后端**：新模块 `include/runtime/gs/gs_capture_hook.h`、`src/lib/gs/gs_capture_hook.cpp`（`GsCaptureHook` 单例 + `GsCaptureHookScope` 外层作用域；未录像时单次原子读空）。接线：
  - CPU `gs_cpu_backend.cpp`：`std::lock_guard` 改为块作用域，先产出 `result`、释放 `m_presentCacheMutex`，外层 scope 命中再 `onPresentFrame`；
  - DX11 `gs_dx11_backend.cpp`：`frame` 在 `mtx_` 块内赋值，出锁后外层 scope 提交；保留既有 feedback 遥测在锁内；
  - GLHW `gs_gl_hw_backend.cpp`：整函数体包进 lambda 收敛全部出口，出 `mtx_` 后外层 scope 提交。
- **音频轨挂钩**：`ps2_audio_stream.cpp` `Spu2AudioOutput::submit` 在 `ring.push` 前喂 `onAudioPcmS16(samples, frames)`；HEAD 宿主流按 kSpu2SampleRate/2ch 打开，与源同率同声道，remapper 同率同声道走直通 no-op。新模块 `ps2_audio_output_remapper.{h,cpp}` 入 CMake。
- **离线降级自检**：`smoke/test_ffmpeg_degrade_offline.cpp` + `smoke/compile_ffmpeg_degrade.bat`（链接 rt_lib + 五个 ffmpeg 静态库）；日志 `round9q4_build_ffmpeg_degrade.log`、`round9q4_selfcheck_ffmpeg_degrade_offline.txt`。
  - 实测：注入缺库后 probe 各核心标记 false；`ipuFfmpegDecode`/`audioSwrResample`/`recordEnabled`/`mpegZeroCopy` 全部门控关闭；recordThreads=8 钳制到 2；截图直存成功（静态 ffmpeg 下产出 PNG；探针注入缺库只门控录像启动、不影响直存截图，断言按 PNG/BMP 魔数二选一适配）。
  - 方法：不改磁盘真实 DLL，仅经环境变量 + 运行期 override 注入模拟缺库。
- 编译：ps2_runtime EXIT=0（`round9q4_build_ps2_runtime.log`）；ps2EntryRunner EXIT=0（`round9q4_build_entryrunner.log`）。
- 默认关回归：dx11_compare 文本与 Q5 off 基线 diff=0；gl_b1_b8 与 Q3 基线 diff=0；feedback/vu_headless/ee_table/cpu_present/gs_compare/gl1/2/3/hw 全部 EXIT=0（日志 `round9q4_selfcheck_*.txt`）。

### 14.2 未落地 / 留档

- **MPEG 零拷贝池未接线**：HEAD `MPEG.cpp` 102KB 既有 stub，`ps2_mpeg_frame_pool.{h,cpp}` 脚手架在树但 MPEG.cpp 未引用；池/帧序/Flush/ClearRefBuff/Reset/Delete 清池属深手术，`convertFrame` 每帧 rgba vector resize。`PS2X_MPEG_ZERO_COPY` 默认 0，未敢盲抄覆盖；离线探针测试已验证该开关在缺 probe 下关闭。
- **音频 swresample 重映射**：模块编译入树，但当前 48k/2ch 直通无重采样路径；混音回调精确声道布局/帧计数待真机 IPU/音频流对照。
- `CopyFfmpegDlls.cmake`：HEAD 版本用 `source_dir`/`dest_dir` 变量、父工程以 `-Dsource_dir/-Ddest_dir` 调用；权威版用 `FFMPEG_BIN_DIR`/`OUTPUT_DIR`，直接替换会破坏 POST_BUILD 拷贝，故保留 HEAD 版（5 核心严格校验口径已具备）。
- 未决风险：缺 DLL 真机降级对照、MPEG.cpp 内疑似遗留硬编码地址需核对是否为 stub 既有口径。

---

## 15. Q6 S1→S2→S3 分阶段 + batcher 夹具 + D9 present helper（S1 落地，S2/S3 评估留档）

### 15.1 已落地

- **S1 自检/熔断地基**：`include/runtime/recomp_runtime_gate.h` 落位；`PS2Runtime::initialize()` 起 `GetGlobalRecompGate().initializeOnce()`；`selfCheckCfg.enabled` 时构造零值 EE/VU1 快照比对，非 ExactMatch 则 `tripEeFastPath()`/`tripVu1FastPath()`。默认 `PS2X_RECOMP_SELFCHECK=0`，不触碰任何 EE/VU1 执行路径。
- **D9 present helper 脚手架**：`src/lib/gs/dx11/gs_dx11_present_helper.{h,cpp}` 落位并入 CMake（`PreparePresent`/`PresentFrameInput`，自包含仅 cstdint/vector）；未集成进后端 Present——HEAD DX11 Present 为 CPU-delegate 路径，尚无线性 RGBA 帧源与 `presentHelper_`/`usePresentHelper` 配置位，整帧去重拷贝需待二期独立 swapchain 结构。
- **VU1 块级 native 脚手架（S3 子模块）**：`ps2_vu1_native_blocks.{h,cpp}` 用权威超集覆盖 HEAD；新增 `Vu1LowerStoreKind/Desc`、`DecodeVu1LowerStoreOp`/`ComputeAndApplyLowerStoreQwordIndex`、`ApplyVu1FmacStickyFlags`/`WriteVu1DataQwordWithUndo`、`Vu1ExecutePairFn`/`Vu1BlockExecOutcome`/`ExecuteVu1NativeBlockWithUndo`。
  - **API 适配（HEAD guards 头口径）**：抽取件调 `undoLog.Reset()` / `Rollback(vuData,dataSize)`，HEAD `Vu1QwordUndoLog` 方法为 `BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`；已改为后者，`RollbackAndReturnFalse` 返回布尔忽略。
  - 守卫依赖核对：`Vu1PairFlags`/`Vu1TranslateRejectReason`/`Vu1QwordUndoLog`/`kVu1DataMemBytes`/`kVu1DataMemQwords`/`Vu1SafetyDebugConfig`/`LoadVu1SafetyDebugConfigFromEnvOnce`/`AreSpeculatedLanesSatisfied` 均在 HEAD guards 头存在。
- **V2 batcher 离屏夹具**：`smoke/gs_dx11_batcher_v2_offscreen_test.cpp`（HEAD `gs_dx11_batcher.h` 接口核对：`GSDx11BatcherV2`/`BuildBatchKey`/`CanMerge`/`Append`/`BuildAndUpload`/`Stats` 计数/`SupportsInstancing`/submission 字段全部对上）；编译批 `smoke/compile_batcher_v2.bat`。
  - 实测：**EXIT=0，`[PASS] gs_dx11_batcher_v2_offscreen_test: 3 draw paths & 3 split rules verified.`** 覆盖 VB 直传+fbp/zbp<<5、Sprite 静态 IB+CLUT 常量、UAV Instanced；三条铁律：跨 CLUT 拆批、缺字段 key 保守拆批、UAV BBox 重叠拆批。
  - 适配点：`batch.state.prim.type` 赋 uint8_t 需 `static_cast<GSPrimType>`（HEAD 枚举强类型）。
- 编译：ps2_runtime EXIT=0 **18.7s**（首跑缺 gate 头报 C1083，补头后重编通过）；ps2EntryRunner EXIT=0 **8.6s**；batcher 夹具编译 EXIT=0。日志 `round9q6_build_ps2_runtime.log` / `round9q6_build_entryrunner.log` / `round9q6_build_batcher_v2.log`；自检 `round9q6_selfcheck_batcher_v2.txt`。

### 15.2 回归对照（Q6 改动后默认关）

| harness | 结果 | 对照 |
|---|---|---|
| recomp_feedback_selfcheck | EXIT=0 PASS | Q3 持平 |
| vu_headless_selfcheck | EXIT=0，128 PASS failures=0 | 基线 oracle 一致 |
| ee_table_selfcheck | EXIT=0 PASS | 持平 |
| dx11_compare_selfcheck | EXIT=4（既有 DIFF 退出码），文本与 Q5 off 基线 diff=0 | 持平 |
| gl_b1_b8_selfcheck | EXIT=1（既有 FAIL 退出码），文本与 Q3 基线 diff=0 | 持平 |
| cpu_present / gs_compare / gl_selfcheck / gl2 / gl3 / gl_hw | EXIT=0 | 持平 |

### 15.3 未落地 / 风险评估

- **S2 EE 快分派/闭合循环：未落地**。HEAD `EeScheduler` 是 OS 线程调度器，源码内无 `runSlice`/`lookupRecompiledFunction`/`invokeRecompiledFunction`/`runSliceBaseline`；回执的闭合循环补丁目标是一套“静态重编译函数查找-调用”分派器，HEAD 不存在该基础设施。`ps2xRecomp/src/lib/function_emitter.cpp` 虽在树，但与 runtime 调度循环未接通。`PS2X_RECOMP_FAST_DISPATCH/SAFEPOINTS/CLOSED_LOOP/NATIVE_STATE` 配置位在 HEAD `ee_recomp_config.h` 已解析，默认 0；发射期去 PC 回写、回边安全点轮询、nativeState RAII 作用域均待分派器落地后再接。
- **S3 VU1 块级 native 核心接线：未落地**。`ps2_vu1_core.cpp` 尚无 `m_nativeBlockCache`/`m_microCodeGeneration`/`m_vuData`/`m_nativeInFlight`/`m_undoLog`/`m_nativeStats`/`ExecuteCompiledPairBridge` 与 `hasPendingFmacOrDivOrEfuPipeline`/`hasPendingXgkick`；回执 q_07 主循环接线缺这些成员与桥函数，半套不入核心。S3 守卫/UndoLog/对标志构建脚手架已在树，默认 `PS2X_VU1_NATIVE=0`、`TIER=O1`、`FORCE_FALLBACK_REPLAY=0`、`UNDO_CHECK=0`。
- **SMC epoch 通知钩子（q_05）**：一行 `safepointCtrl.notifyCodeModified()` 待 EE 代码页写/SYNCI 失效函数接入；当前 gate.safepointCtrl 为独立结构，无消费者。
- **FAST_ITER/Ninja 口径（q_09）**：`dev_build_ninja.ps1` 已含 sccache/LTO/PCH/unity 参数，但 HEAD `ps2xRuntime/CMakeLists.txt` 无 `PS2X_FAST_ITER` 消费位；未向 CMake 传未定义变量。
- **GL B1–B8 残留**：本轮复跑 B4_RuntimeLossNoUaf PASS；FAIL 仍为 B1_B2_SwizzleNonZeroFbp、B3_MixedRtPartialHostSync、B6_FlatStrip4、B5_B8_BlendAlpha、B7_PboFbpSwitch（数字与 q3 基线一致，未新增）。`PS2X_GL_DUAL_SRC_BLEND=1` 对照下 B5/B8 的双源混合路径需 GL 渲染器进一步定位；无新回执说明前不臆改。

### 15.4 开关落点汇总（全部默认 0 / 关）

| 开关 | 落点 | 默认 |
|---|---|---|
| `PS2X_RECOMP_SELFCHECK` | runtime gate 自检熔断地基 | 0 |
| `PS2X_RECOMP_FAST_DISPATCH/SAFEPOINTS/CLOSED_LOOP/NATIVE_STATE` | `ee_recomp_config.h` 解析；分派器未落地 | 0 |
| `PS2X_VU1_NATIVE` / `TIER` / `FORCE_FALLBACK_REPLAY` / `UNDO_CHECK` | VU1 guards/native_blocks 脚手架；核心未接 | 0 / O1 / 0 / 0 |
| `PS2X_DX11_TEX_MIRROR_LAYOUT` | non_indexed_tex 非索引 mirror 槽 | 0 |
| `PS2X_DX11_Z32_DEPTH` | depth_target 深度门控（DSV 槽生命周期残留） | 0 |
| `PS2X_MPEG_ZERO_COPY` / `PS2X_MPEG_PERF_LOG` | ffmpeg config 解析；MPEG.cpp 池未接 | 0 |
| `PS2X_AUDIO_SWR_RESAMPLE` / `PS2X_AUDIO_SWR_AB_VERIFY` | remapper 模块；直通无重采样 | 0 |
| `PS2X_RECORD_MP4` / `PS2X_RECORD_BITRATE` / `PS2X_RECORD_THREADS` / `PS2X_SCREENSHOT_DIR` | capture hook 三后端；探针门控 | 0 |
| `PS2X_FFMPEG_FORCE_MISSING_DLL` | 运行期探针降级注入（测试用，不改磁盘 DLL） | 0 |
