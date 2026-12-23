# round6 下一轮优化方向报告（round6_optimization_directions）

- 基线：`feat/dx11-gs-backend`，HEAD `0681ef2`（父 `d582a97`，再父 `df47836`）；工作区干净，本轮未改源码、未 commit。
- 骨架：`dx11_work\03_impl\round5_final_summary.md` §五「下一轮明确优先级」；新增方向来自前轮 digest（`experience_digest_v2.md`、`round2_incremental_digest.md`）与本轮对 HEAD 源码的定向核对。
- 证据纪律：每条给出来源文件 + 行号 + 原文关键句/数字；源码状态给 `文件:行号`；本轮未在原文直接定位到的写“资料中未见/推断”。
- 开关口径：所有新改动必须带默认 0/关的回退开关，回滚方式为不设环境变量；未编译/未运行验证的条目标“待实测”。
- 优先级：**P0**（DX11 验收门槛，不达标不得放开任何回退类开关）＞ **P1**（已规划方案的落地项）＞ **P2**（工具链/真机/架构纪律项）。

## 出处核验记录（返工整改 v2）

- **核验方法**：资料引文按“引号内关键词在被引文件该行 ±3 行内子串匹配（去空白后比较）”机器核验；代码状态引用逐条定向 Read/Grep 复核文件存在与行号。
- **核验数字**：总引用 **68** 条；逐字匹配 **68/68**；行号偏移 **0**；不匹配 **0**；修正 **18** 条（重指向真实文件/行号，或改正代码事实/符号名）；降级 **2** 条（转述/推断、无逐条原文出处）；代码文件存在性 **19/19**，缺失 0。
- **核验脚本与结果**：`round6_work\audit_citations_v2.py`；结果 `round6_work\citation_audit_v2.json`（旧 `audit_citations.py` / `citation_audit.json` 保留未覆盖）。

### 修正清单（18 条，原出处有误 → 已改指真实位置）

| # | 条目 | 原问题 | 修正后出处/事实 |
|---|---|---|---|
| C1 | D1-ev2 | 原引 `round5_summary.md:58-60`「A_Solid 残差 253…」，文件内无此段 | `round5_final_summary.md:19`（diff=253, cpuOnly=253, dxOnly=0）、`:38`（残留边覆盖 253） |
| C2 | D2-ev2 | 原引 `round5_summary.md:61-62`「B_Textured_CT32 残差 547…」，文件内无此段 | `round5_final_summary.md:19`（B_CT32 diff=800, bothDiffColor=547）、`:38`（残留镜像颜色 547） |
| C3 | D3-ev1 | 原引 `round5_summary.md:63-64`「CT16/CT16S/Z32 swizzle 未移植…」，文件内无此段 | `round5_final_summary.md:38` 原文「CT16/CT16S/Z32 swizzle 未移植」 |
| C4 | D5-ev1 | 原引 `round5_summary.md:67-68`「R6 镜像增量…」，全库 grep 不到 | `round5_summary.md:25-28` Q3 原文（`CopySubresourceRegion`、`mirrorDirty_`、75%/段>32 回退、`PS2X_DX11_INCREMENTAL_MIRROR` 默认 0）+ `final_summary:17`（③ 未做） |
| C5 | D6-ev1 | 原引 `round5_summary.md:69-70` Q4 虚构段 | `round5_summary.md:33`（VB 48B/CB 80B 失配）、`:39`（前置需新对齐 48B/80B v2 VS/PS）+ `final_summary:18`（④ 未做） |
| C6 | D7-ev1 | 原引 `round5_summary.md:71-72` Q6a 虚构段 | `round5_summary.md:51`（簿记跨帧保留、`PresentFromLocalMemory`、`PS2X_CPU_DIRTY_PRESENT=0` 旧路径）+ `final_summary:25`（读侧复用未接线） |
| C7 | D8-ev1 | 原引 `round5_summary.md:73` Q6b 虚构段 | `round5_summary.md:52`（`gs_cpu_opt_avx2.cpp`、per-file `/arch:AVX2`、探针分派、禁 `-march=native`）+ `final_summary:26`（⑫ 未做） |
| C8 | D9-ev1 | 原引 `round5_summary.md:74` Q6c 虚构段 | `round5_summary.md:53`（4 处漏项/用例矩阵/离线 harness）+ `final_summary:27`（⑬ 未做） |
| C9 | D10-ev1 | 原引 `round5_summary.md:65-66` Q5 虚构段 | `round5_summary.md:43-47` Q5 a–e 原文 + `final_summary:20-24`（⑥⑦⑧⑨⑩ 未做/回归已 PASS/未回退） |
| C10 | D11-ev1 | 行号偏移：「Compile requests 0」原引 :39 | `round5_sccache_report.md:41`（无 CLToolExe/CLToolPath）、`:45`（Compile requests 0）、`:47`（Cache hits 0）、`:55`（Ninja 或 target 级 COMPILE_LAUNCHER 结论） |
| C11 | D12-ev1 | 原引 `round5_summary.md:75-77` 真机虚构段 | `round5_final_summary.md:28`（阻断：missing-target + 无 IsoDisc 光盘层）、`:71`（需移植 IsoDisc + config 桩表注册） |
| C12 | D4-ev2 | 原引 `verdict:28-34`「R7-1/2/4/6/7/8 已修，R7-3/R7-5 在队列」；状态归属错误 | 已修状态以 `round5_final_summary.md:33-39` 为准（R7-3 CSM 槽位分离、R7-5 回绕失效均**已修**，非在队列）；开关口径原文 `round7_verdict.md:59` |
| C13 | N12 | 行号偏移：帧率口径原引 digest:237（实为证据纪律条） | `round2_incremental_digest.md:235`（§9.22 帧率口径：guest p95/p99、guest_flip_hz 与 host_hz 分开） |
| C14 | D10 配置事实 | `enablePboReadback` 误写默认 0；字段名 `persistentRing` 不准 | `gs_gl_config.cpp:122` 默认 **true**；`:123` pboNonBlocking=0；`:124` `enablePersistentRing=0`；`:125` enableDepthTest=0 |
| C15 | D10 底座行号 | `gs_gl_device.cpp:445-460` 误标为 RAII 守卫 | `:226-233` `GSGlScopedMakeCurrent` 守卫；`:430-460` `MakeCurrentInternal` |
| C16 | D8 helpers 符号 | `kCpuOptAvx2` 在源码树不存在 | `gs_cpu_opt_helpers.h:108-110,143-144`：`enableFastPageBitsetQueue`/`enableAvx2SpanFill`/`envRasterParticipants` |
| C17 | D12 CD.cpp 事实 | 误写「`CDNop::stub` 空实现」 | `CD.cpp:207-261` 实现 `sceCdRead` 桩查表/时序状态（`tryRead` 参数组合回退）；**未见 IsoDisc 镜像读取层** |
| C18 | D12 环境变量 | 把 `PS2X_VM_CONFIG_PATH`/`PS2X_STUB_CONFIG` 当作源码树既有引用 | 源码树 grep 未见该二变量引用；clean 树无 `.toml` 桩表；回退口径改为“真机/光盘路径不默认开，开关待登记后补” |

### 降级清单（2 条：转述/推断，无逐条原文出处）

| # | 表述 | 依据与降级说明 |
|---|---|---|
| D1 | 「dx11_compare 默认全 PASS 前不得放开回退类开关」 | 依据 `round5_final_summary.md:19`「无证据 → 不放默认」+ `round7_verdict.md:59`「保持所有新默认开关为 0……修复前不得扩大 GPU 路径默认启用面」综合而来；报告内已标注为转述/推断，无逐条原文出处。 |
| D2 | 「按默认开关复跑，回退计数/设备移除零新增」 | `round7_verdict.md` 原文无此句；已改为 `:59` 保守口径（保持默认开关 0、不扩大 GPU 默认启用面）；“回退计数/设备移除零新增”降级为推断，待验收时以对比日志口径核实。 |

> 代码状态行号为本轮定向 Read/Grep 复核记录；**未在 HEAD 复测运行时行为**，正确性仍以自检/真机为准；未编译/未运行验证的条目标“待实测”。

---

## 〇、round6 裁决缺陷在 HEAD 0681ef2 的落地状态（先核对，避免重复修）

来源：`dx11_work\03_impl\agx_review\round6_verdict.md`（R6-1…R6-10）。下表“本轮核对”列为对 HEAD 源码定向 Grep/Read 的结论；代码内 `round6 R6-x` 注释与对应改动互相印证。**未在本轮复测运行时行为**，正确性仍以自检/真机为准。

| 裁决 | 主题 | HEAD 当前状态（本轮核对） | 代码位置 |
|---|---|---|---|
| R6-1 | fbp/zbp 与 Read/WriteVram `base` 单位 32 倍错位 | **已改口径**：glhw Read/WriteVram 不再 ×32u，base 直传页集计算（注释标明 R6-1）；DX11 estimate 入口的页/块换算仍需复测 fbp≠0 用例 | `glhw/gs_gl_hw_backend.cpp:1303-1307, 1344-1347`；`dx11/gs_dx11_backend.cpp:433-443`；`include/.../gs_dx11_pages_estimate.h` |
| R6-2 | PBO 收割槽位 `^1u` 破坏非阻塞双缓冲流水 | **已分流**：提交翻转后区分 staleSlot（旧槽 `presentWriteSlot_`）与 freshSlot（`^1u`）；非阻塞先收割旧槽、旧槽为空再探查新槽，旧槽 inFlight 释放 fence 防泄漏 | `glhw/gs_gl_vram.cpp:899-931, 947-1012` |
| R6-3 | xyoffset bbox 裁剪用 `>>4` 丢小数，最高 15/16 像素漂移 | **glhw 准入已按拓扑门控**；`>>4` 定点口径在 CPU 后端多处仍存在（见下“待核”），gl state 裁剪/缩放口径需复测 | `glhw/gs_gl_state.cpp:311-324`；CPU `gs_cpu_backend.cpp:963-975, 3231-3237, 3436-3444, 3763-3769` |
| R6-4 | `DrawStateSig::dimx` 截 32 位；tex1Pack 缺 mmin/掩码/texa | **dimx 已升 `uint64_t`**；`tex1Mmin`/`texaPack`/clampPack 字段已入签名；CLUT 失效序号是否需入键待复测 | `dx11/gs_dx11_backend.cpp:113-128, 147, 209` |
| R6-5 | Fast 脏页估计非对齐 baseBlocks / 奇数 fbw 漏页 | **已修**：stridePages 向上取整；`baseBlocks & 31 != 0` 额外置位相邻页 | `include/.../gs_dx11_pages_estimate.h:95-117`；`gs_cpu_dirty_present.h:211, 383` |
| R6-6 | CPU 脏行簿记未扣 xyoffset；UploadImage/Local→Local 未标脏 | **部分已修**：SubmitNow 已减 `ofy/16.0f`（`:1924,1929`）；UploadImage 与 Local→Local 写入路径是否补脏/InvalidateAll 本轮未核到，**切行级复用前必须闭环** | `gs_cpu_backend.cpp:1920-1938, 2110-2111, 4111-4114` |
| R6-7 | 自检缺口中 SPRITE/纹理采样/ABE 是否真被拒绝需核验 | **拓扑门控存在**：SPRITE 需 `topoExpand` 且顶点数=2；纹理/ABE 放行开关与覆盖用例待补 | `glhw/gs_gl_state.cpp:314-324`；`glhw/gs_gl_hw_backend.cpp:804-807` |
| R6-8 | Fast 无条件附加行线性兜底，脏页过标近 1 倍 | **已修**：行线性兜底仅在 `TargetPixelOffset(psm)==nullptr` 时启用 | `include/.../gs_dx11_pages_estimate.h:119-124` |
| R6-9 | AVX2 探针默认值与 OSXSAVE 校验 | **已修**：探针同时校验 OSXSAVE + AVX + XCR0(XMM/YMM) + CPUID.7 EBX bit5 | `gs_cpu_opt_helpers.h:58`；`gs_cpu_backend.cpp:1876-1877` |
| R6-10 | VU1 未来接 native 块前的入口守卫补全清单 | **钩子已在、默认 OFF**；流水覆盖/PC 对齐/舍入模式待未来接 native 时核对 | `vu/ps2_vu1_core.cpp:29-63, 1682-1699` |

> 结论：round6 裁决中的编码/估算/PBO 缺陷在 HEAD 大多已落地；剩余风险集中在 **R6-1 单位口径复测、R6-6 写侧脏标闭环、R6-7 放行路径核验**，这三项并入下方 P0/P1 跟踪。

---

## 一、P0：DX11 验收门槛（先把默认路径做到全 PASS）

### R6-D1 ｜ round5 ⑤ ｜ DX11 边覆盖 / 重心残差 253 像素（A_Solid）

- **资料证据**
  - `dx11_work\03_impl\round5_fix_selfcheck_dx11_compare.txt:2`：`[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536 firstDiff=(138,102) cpu=0xFF3C3CFF dx=0xFF3C3CFF | cpuOnly=253 dxOnly=0 bothDiffColor=0 bothSame=547`。
  - `dx11_work\03_impl\round5_final_summary.md:19`（⑤ 现状）：原文「A_Solid diff=253（cpuOnly=253, dxOnly=0），B_CT32 diff=800（cpuOnly=253, bothDiffColor=547），C/D/E/F 回退 CPU diff=0，snapMismatch=0」；同文件 `:38`（R7-4 残留）：「边覆盖 253（CPU 覆盖 800 vs GPU 547）、非索引 CT32 纹理镜像颜色 547、CT16/CT16S/Z32 swizzle 未移植」。
  - `round2_incremental_digest.md:172`（R2-66）：`avgBatch=1.044`、ovl 打断约 97%、一图元一 `Draw(4,1)`；覆盖口径问题属于光栅化边界，不属于合批问题。
- **当前代码状态（HEAD 0681ef2，定向核对）**
  - 准入：`ps2xRuntime\src\lib\gs\dx11\gs_dx11_eval.cpp:204` 只放 3 顶点 `GS_PRIM_TRIANGLE`；bbox 由 `computePrimBbox`（`:94-116`）按顶点 floor/ceil 得到。
  - PS 边覆盖/重心选择逻辑在 `shaders\gs_uav_ps.hlsl`（本轮未逐行通读，待实测确认重心像素判定点）；**当前没有**专门对齐 PS2 边覆盖口径的开关或代码。
  - 自检程序：`dx11_work\03_impl\smoke\dx11_compare_selfcheck.cpp`。
- **建议改动面**：`gs_dx11_eval.cpp` bbox 口径、`gs_uav_ps.hlsl`（或 HW_RT PS）三角形覆盖/重心插值；先定位 firstDiff=(138,102) 落在左边/下边还是重心内点，再决定是光栅规则（左上规则）还是重心采样差。
- **预期收益**：A_Solid 从 diff=253 降到 0；这是 dx11_compare 两条 GPU 准入用例之一，不消除则硬件光栅路径的覆盖正确性无验收基线。
- **风险**：边覆盖口径改歪会把原本正确的内点像素回退/错绘；必须保留 CPU 后端对照。
- **回退开关（默认 0）**：建议 `PS2X_DX11_EDGE_COVERAGE=1` 门控新口径，默认 0 走现状。
- **依赖**：R6-D4 的验收基线先固定；不依赖 batcher/镜像增量。
- **交给 agx 的问题**：
  1. PS2 三角形光栅在边/重心像素上的覆盖判定，与 D3D11 左上规则逐像素差多少？firstDiff=(138,102)、bbox=[114,102..138,138] 这个残差带更像边带还是重心带？
  2. 纯 CPU 逐像素光栅的采样点规则（像素中心/角点）与 GPU 三角形插值的对照点，应在 PS 哪一段对齐？
  3. 是否需要在 VS/PS 里显式做重心质心（centroid）插值，而不是依赖像素中心插值？

### R6-D2 ｜ round5 ⑤ ｜ 非索引 CT32 纹理镜像布局残差 547（B_Textured_CT32）

- **资料证据**
  - `round5_fix_selfcheck_dx11_compare.txt:4`：`B_Textured_CT32: ... diff=800/65536 firstDiff=(100,100) cpu=0xFF2D1E3F dx=0xFF2D1E3F | cpuOnly=253 dxOnly=0 bothDiffColor=547 bothSame=0`。
  - `dx11_work\03_impl\round5_final_summary.md:19`：原文「B_CT32 diff=800（cpuOnly=253, bothDiffColor=547）」；同文件 `:38` 残留项「非索引 CT32 纹理镜像颜色 547」。
  - 上游：合并件 `#094 zhz3_dx11.md`（A 组）、`#039 gow-native-pc-架构与老电脑流畅优化全解析.md`；本轮未逐字重读档案 #095，结论以前轮 digest R2-65/70 为准。
- **当前代码状态**
  - 纹理 PSM 白名单：`gs_dx11_eval.cpp:37-47`（IsSupportedTexPsm 含 CT32/CT24/CT16/CT16S/T8/T4/T8H/T4HL/T4HH）。
  - UAV 侧 CT32 地址 swizzle：`shaders\gs_uav_common.hlsl:206-239 AddrC32Swizzle`；PS 侧调用 `shaders\gs_uav_ps.hlsl:218-220`。
  - **现状**：非索引 CT32 纹理镜像（mirror）布局的上传/采样路径未与 CPU 镜像采样对齐；配置开关 `PS2X_DX11_TEXTURE_SAMPLE` 默认 1（`gs_dx11_config.cpp:146`），CLUT 采样默认 0（`:147`）。
- **建议改动面**：纹理镜像布局在 host→GPU 上传镜像、GPU 侧采样镜像两处逐块对齐；对照 CPU 端 `GSSwizzle`/镜像函数（`ps2xRuntime\src\lib\gs\` 内，待定位）。
- **预期收益**：B_Textured_CT32 bothDiffColor 547 → 0；带 CT32 非索引纹理的图元不再因布局差被怀疑颜色正确性。
- **风险**：镜像/swizzle 改动影响所有已准入纹理；错位会整幅贴图偏移。
- **回退开关（默认 0）**：`PS2X_DX11_TEX_MIRROR_LAYOUT=1`，默认 0 沿用现状上传/采样。
- **依赖**：R6-D1 的覆盖口径先稳定；与 R6-D3 的 swizzle 移植共享地址函数。
- **交给 agx 的问题**：
  1. 非索引 CT32 纹理在 PS2 VRAM 内的镜像布局（行列翻转/块序）与 CPU 采样函数的逐块映射表是什么？
  2. bothDiffColor=547 与 cpuOnly=253 叠加，如何在自检里把“镜像布局差”和“边覆盖差”拆成两个可分别计数的指标？
  3. 上传侧镜像与采样侧镜像，哪一侧先改对才能让 CPU/GPU 颜色一致？

### R6-D3 ｜ round5 ⑤ ｜ CT16 / CT16S / Z32 swizzle 地址移植

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:38`（R7-4 残留）：原文「CT16/CT16S/Z32 swizzle 未移植」；本轮定向核对：HLSL 目前只有 CT32 的 `AddrC32Swizzle`，16 位色与 Z32 深度的块序/字节序函数待补。
  - 白名单现状：`gs_dx11_eval.cpp:29`（HW_RT 仅 CT32）、`:41`（纹理含 CT16/CT16S）、`:32-35`（Z32/Z24）。
- **当前代码状态**
  - `gs_uav_common.hlsl:206-239` 仅有 `AddrC32Swizzle`；**未见** `AddrC16Swizzle`/`AddrC16SSwizzle`/`AddrZ32Swizzle`（本轮 Grep 命中仅 C32 一处）。
  - 帧缓冲 16 位掩码口径：`gs_dx11_eval.cpp:69`（CT16/CT16S `fbmsk & 0x80F8F8F8`）。
- **建议改动面**：在 `gs_uav_common.hlsl` 补 CT16/CT16S/Z32 地址函数；PS/CS 采样与回写两侧同步；CPU 端 swizzle 函数作为逐位对照基准。
- **预期收益**：扩大可走 GPU 路径的帧缓冲/纹理 PSM 覆盖面；当前这些 PSM 即便准入也可能地址错位（待实测）。
- **风险**：16 位打包顺序（高低半字节/字节序）写错会整屏色偏；Z32 深度地址错会污染深度测试。
- **回退开关（默认 0）**：`PS2X_DX11_SWIZZLE_C16=1`、`PS2X_DX11_SWIZZLE_Z32=1`，默认 0。
- **依赖**：R6-D2 的地址函数框架；自检需补 CT16/CT16S/Z32 用例（当前自检仅 A/B/C/D/E/F 六例）。
- **交给 agx 的问题**：
  1. CT16/CT16S 与 Z32 在 PS2 帧缓冲里的块序、行 pitch、半字节打包顺序，与 CT32 swizzle 的差异点逐项列出。
  2. HLSL 侧地址函数应按 16 位单元还是 32 位字实现？回写打包顺序如何对应？
  3. 现有 CPU 端 swizzle 函数在哪个文件、能否直接作为逐位对照 oracle？

### R6-D4 ｜ NEW（验收纪律，源自 round5 §五-1）｜ 准入放开门槛：dx11_compare 默认全 PASS 前不得放开回退类开关

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:19`（⑤ 现状）原文：「默认：A_Solid diff=253（cpuOnly=253, dxOnly=0），B_CT32 diff=800（cpuOnly=253, bothDiffColor=547），C/D/E/F 回退 CPU diff=0，snapMismatch=0。无证据 → 不放默认。」
  - `dx11_work\03_impl\agx_review\round7_verdict.md:59` 原文：「保持所有新默认开关为 0……修复前不得扩大 GPU 路径默认启用面。」已修 R7-1..R7-8 的状态见 `round5_final_summary.md:33-39`（R7-3 CSM 槽位分离、R7-5 回绕失效均已修，非在队列）。
  - 「dx11_compare 默认全 PASS 前不得放开回退类开关」为本报告基于上两条的**转述/推断**，无逐条原文出处。
- **当前代码状态（开关默认值，`gs_dx11_config.cpp:142-150`）**
  - `sameStateBatching` 默认 **0**（`:142`）；`enableTextureSampling` 默认 1（`:143`）；`enableClutSample` 默认 **0**（`:144`）；`enableCsm2Clut` 默认 **0**（`:145`）；`hwBlendOpen` 默认 **0**（`:148`）；`regionPresentPull` 默认 1（`:149`）；`asyncPull` 默认 **0**（`:150`）；`pboNonBlocking`（GL）默认 0（`gs_gl_config.cpp:122`）。
  - 准入拒绝原因码全集：`gs_dx11_eval.cpp:17-24`（kReasonNames）。
- **建议改动面**：不改功能，先固化验收纪律——把“默认环境 dx11_compare 全 PASS + 回退计数零新增”列为 R6-D1/D2/D3 完成的前置门；任何 `enable*` 开关翻默认前，必须有对照自检结果存档。
- **预期收益**：避免在覆盖/布局未达标时把漏斗放大，导致黑块/色偏被当成回归难定位。
- **风险**：门槛过严会拖慢功能铺开；但资料 R2-68/§9.7 明确“覆盖率不达标禁止通过禁止回退强行达标”。
- **回退开关（默认 0）**：本项为纪律，无新开关；上述既有开关默认保持 0。
- **依赖**：R6-D1/D2/D3 先达标。
- **交给 agx 的问题**：
  1. 六例自检之外，需要补哪些最小用例才能覆盖 CT16/CT16S/Z32/CLUT/ABE/xyoffset 这些拒绝路径？
  2. “回退计数零新增”的计数口径应取 eval 拒绝原因码分布，还是 compare 日志的 fallback 计数？
  3. 开关放开的顺序建议：先 CLUT_SAMPLE 还是先 HW_BLEND？各自依赖哪些已达标项？

---

## 二、P1：已规划方案的落地项

### R6-D5 ｜ round5 ③ ｜ 镜像增量同步（hostNewer_ / gpuColor_ 页集增量）按 Q3 方案

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:17`（③ 现状）：「未做」；agx Q3 方案见 `02_agx\round5\round5_summary.md:25-28`：`:25` 原文「增量走连续脏页合并 `CopySubresourceRegion`（BOX 按字节，`DstX=startByte`）」；`:26`「独立 `mirrorDirty_` + `mirrorNeedsFullSync_`：不复用 hostNewer/gpuColor（前者上传后即清、后者回拷后即清，会漏拷/误清）」；`:27` 回退全量条件「脏页占比 ≥75%、连续段 >32、区间越界/未按 4B 对齐」；`:28` 开关 `PS2X_DX11_INCREMENTAL_MIRROR` 默认 0。
  - 现状双向拷贝描述：`round2_incremental_digest.md:64`（R2-22）：`pushGpu` 逐页 `UpdateSubresource`，`pullGpu` 先 `CopyResource` 到 staging 再 `Map(READ,0)` 阻塞同步映射；`:178`（R2-69）Present 路径至少一次量级双向拷贝。
- **当前代码状态**
  - 本轮 Grep 全仓**未见** `INCREMENTAL_MIRROR` 或等价环境变量；`gs_dx11_vram.h/.cpp` 的 hostNewer_/gpuColor_/gpuZ_ 页集为现有结构（待逐行核对增量消费点）。
  - 配置里 `regionPull=1`（`gs_dx11_config.cpp:143`），`asyncPull=0`（`:150`）。
- **建议改动面**：按 Q3 落地增量页集上传/下载；先做边界页（页内部分脏）与跨路径（UAV↔HW_RT）交接复核，再开增量。
- **预期收益**：减少每帧 4MB 量级整包拷贝；资料 R2-23 指出减少整包 memcpy 是上传墙主要方向之一（具体数字待实测）。
- **风险**：增量漏标脏页会花屏；跨路径交接漏 push/pull 会读到旧帧。
- **回退开关（默认 0）**：`PS2X_DX11_INCREMENTAL_MIRROR=1`，默认 0 走整帧同步。
- **依赖**：R6-D4 验收基线；与 R6-D14 的读回 fence 纪律配套。
- **交给 agx 的问题**：
  1. hostNewer_ 与 gpuColor_/gpuZ_ 页集的增量交集，在边界页（部分行脏）上如何求交才不漏不重？
  2. UAV 软路径与 HW_RT 路径切换时，增量页集需要在哪几个 resolve 点强制交接？
  3. 增量上传/下载的脏页判定，能否复用 CPU 侧脏行缓存（R6-D7）的页/行口径？

### R6-D6 ｜ round5 ④ ｜ Batcher V2：先建对齐 48B/80B 新着色器，再按 Q4 修 batcher

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:18`（④ 现状）：「未做」；agx Q4 定稿见 `02_agx\round5\round5_summary.md:33-39`：`:33` 原文「VB 48B / CB 80B 与现有着色器 56B `VsInputCpu` + 416B `GsDrawCbCpu` 失配（InputLayout 错位/全黑/崩溃）」；`:39`「前置需新建对齐 48B/80B 的 v2 VS/PS，或退回复用现状 56B/416B 布局」；开关 `useBatcherV2/useBatcherV2SpriteIb/useBatcherV2UavInst` 待追加。
  - 合批现状与目标：`round2_incremental_digest.md:82`（R2-29）：HW_RT 路径由 ROP/Early-Z 保序，不必按 bbox 拆批；目标 `avgBatch 1.044 → 15~50+`，Draw 33k → 1,000–2,000。
  - 状态键完整性：`round2_incremental_digest.md:84`（R2-30）。
- **当前代码状态**
  - 本轮枚举源码**未见**独立 batcher 文件（`ps2xRuntime\src\lib\gs\dx11\` 下无 `*batcher*`）；合批逻辑在 `gs_dx11_backend.cpp`/`gs_dx11_eval.cpp` 内。
  - 现有 RING 顶点结构 40B（R2-32：`sizeof(GsHwVertex)=40`，对齐量改 16B）。
- **建议改动面**：先出新对齐布局（48B/80B）的 VS/PS 与实例化输入，再改 batcher 槽位分配与同态批拆分；旧着色器/旧路径保留可回退。
- **预期收益**：`avgBatch` 从 1.044 向 15~50+ 提升，Draw 次数降一个量级（R2-29 目标值，待实测）。
- **风险**：布局/槽位错位致 SLOTID 恒 0（R2-34 记录过 `BATCH=0 + INST_SLOT=1` 忽略 StartInstanceLocation 的 FAIL 已修案例）；状态键不全则整批颜色/混合串扰。
- **回退开关（默认 0）**：`PS2X_DX11_BATCHER_V2=1`，默认 0 走旧提交路径。
- **依赖**：R6-D1/D2 覆盖与颜色正确先达标；状态键集合按 R2-30 列全。
- **交给 agx 的问题**：
  1. 48B 与 80B 两种对齐布局分别容纳哪些顶点/实例字段？与现有 40B `GsHwVertex` 如何映射？
  2. 同态批的状态键清单（fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子/tex 配置）在当前 eval 上下文里是否都能取到？
  3. 实例化 Draw（`DrawInstanced` + StartInstanceLocation）在 HD4400/FL11_1 上的可用性与已知坑？

### R6-D7 ｜ round5 ⑪ ｜ CPU 脏行读侧接线（Q6a）

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:25`（⑪ 现状）：「部分（仍默认 0）……读侧复用未接线（`gs_cpu_backend.cpp:4302-4304` thread_local snapshotBackend 读不到持久缓存）」；agx Q6a 设计见 `02_agx\round5\round5_summary.md:51`：原文「簿记移持久状态（活后端成员/独立持久对象），`PresentFromLocalMemory` 只读簿记做行级解码，不随 snapshotBackend 重建清空；`PS2X_CPU_DIRTY_PRESENT=0` 旧全帧解码路径不变」。
- **当前代码状态（HEAD 定向核对）**
  - 写侧记账已在：`gs_cpu_backend.cpp:1902-1905`（建 `GSCpuDirtyPresentCache`）、`:1922-1944`（`MarkFrameRowsDirty`）、`:2123-2124`（`MarkSinglePixelDirty`）、`:3908-3913`、`:4136-4137`（帧行脏标记）；缓存类 `gs_cpu_dirty_present.h:146-171`（`LoadCpuDirtyPresentEnabledFromEnv`/`GSCpuDirtyPresentCache`）。
  - **读侧未接**：`gs_cpu_backend.cpp:4302-4304` 仍用 `thread_local GSCpuBackend snapshotBackend; Initialize(snapshot...)` 全新后端从整缓冲呈现；本轮 Grep **未见**读侧调用脏行缓存取脏行的点。
- **建议改动面**：Present/Snapshot 读侧按脏行缓存只拷/只重绘脏行；先复核写侧记账与真实脏行一致（R2-72：页集按真实 bbox/页交集求交，不按整行整帧宽标脏）。
- **预期收益**：CPU 后端 Present 路径减少整缓冲拷贝（具体 MB/帧待实测）；这是 CPU 光栅路径在弱机上的主要拷贝开销之一。
- **风险**：脏行漏标 → 残影；脏行口径与显示行（interlaced 场）不一致 → 半高分辨率。
- **回退开关（默认 0）**：缓存自带环境开关（`gs_cpu_dirty_present.h:146`，名称待核），默认关；读侧新接线另加 `PS2X_CPU_DIRTY_PRESENT_READ=1`。
- **依赖**：先闭环 round6 裁决 R6-6——UploadImage / Local→Local 写入路径补脏标或 `InvalidateAll()`（`gs_cpu_backend.cpp:2110-2111, 4111-4114`）；与 R6-D5 镜像增量共享脏页口径。
- **交给 agx 的问题**：
  1. 脏行缓存的行/块粒度与显示 SMODE2 隔行场（INT=1/FFMD=0）如何对齐？交替场读哪几行？
  2. 单像素脏标记（`MarkSinglePixelDirty`）与整行脏标记在读侧如何合并成最小重绘矩形？
  3. 读侧只拷脏行时，缓冲未脏区域的旧内容如何保证仍是上一帧一致画面？

### R6-D8 ｜ round5 ⑫ ｜ AVX2 CPU 光栅内核（Q6b）

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:26`（⑫ 现状）：「未做」，仅探针；agx Q6b 方案见 `02_agx\round5\round5_summary.md:52`：原文「新增 `gs_cpu_opt_avx2.cpp`，CMake 仅对该文件 `/arch:AVX2`（GCC/Clang `-mavx2`），其余文件不加；运行时 `ProbeCpuAvx2Support()`（OSXSAVE+AVX+XCR0 0x6+CPUID.7 EBX bit5）分派，未命中标量回退；`PS2X_CPU_AVX2=0` 强制关；禁全局 `-march=native`」。
  - 边界约束：`round2_incremental_digest.md:146`（R2-55）CLIP 位只有 SSE 标量实现，AVX2 不计算 CLIP 标志；`:156`（R2-60）Fast VU 是近似非逐比特；`:229`（§9.16）发布基线 `-march=x86-64-v2`，AVX2 显式 opt-in 查 CPUID.7 EBX bit5，**禁止 `-march=native`**。
- **当前代码状态**
  - 探测已在：`gs_cpu_backend.cpp:1875-1877`（`PS2X_CPU_AVX2` 环境变量默认 true 读取 + `ProbeCpuAvx2Support()`）；helpers 配置项 `gs_cpu_opt_helpers.h:108-110,143-144`（`enableFastPageBitsetQueue`/`enableAvx2SpanFill`/`envRasterParticipants`，加载处 :143-144）。
  - **现状**：源码树未见 `gs_cpu_opt_avx2.cpp` 编译单元（本轮文件枚举仅命中 helpers 头与后端探针）；AVX2 路径未落地。
- **建议改动面**：先挑一个填充/混合热路径函数做 AVX2 单函数 A/B；CLIP 标志、vi/q/r 状态不在 AVX2 内更新，不支持即回退标量（R2-55/57）。
- **预期收益**：CPU 填充/混合向量化（加速比待单函数 A/B 实测，不预设数字）。
- **风险**：AVX2 宽度堆砌到 VU1 无收益（R2-63/§9.16）；状态位漏更新导致 clip/vi 错误。
- **回退开关（默认 0）**：`PS2X_CPU_AVX2=0` 强制关（已有）；新内核门控 `PS2X_CPU_AVX2_KERNEL=1`。
- **依赖**：R6-D7 读侧先稳；CPU 后端基线计数存档。
- **交给 agx 的问题**：
  1. 当前 CPU 光栅/填充哪几个函数是最热路径，适合第一个上 AVX2？
  2. AVX2 内不计算 CLIP 标志时，哪些指令必须留在标量/解释器回退？
  3. AVX2 与 SSE4.2 版本如何做逐位（或误差范围内）对照 A/B？

### R6-D9 ｜ round5 ⑬ ｜ UploadFrame 残留复核（Q6c）

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:27`（⑬ 现状）：「未做」，已知一处候选部分宽度清零隐患；agx Q6c 见 `02_agx\round5\round5_summary.md:53`：原文「列 4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 尺寸不足、alpha 通道）；给 `ps2_runtime.cpp:535-590` 最小修复片段与离线 smoke harness 设计」。
  - 历史疑点：`round2_incremental_digest.md:132`（R2-50）：「`UploadFrame` `smode2_bq` 偏移错（读 0x40=SYNCH1，SMODE2 在 0x20，只影响显示裁剪）」；标注为“次要嫌疑待核”。
- **当前代码状态**
  - `ps2xRuntime.cpp:380` `UploadFrame(Texture2D &tex, PS2Runtime *rt, ...)`；`:442-478` latch/拷贝/兜底洋红帧；`:480-494` 全黑帧统计。本轮未逐行复核 `smode2_bq` 偏移与窄宽度清零段。
- **建议改动面**：定位显示帧源/目标 FBP、宽度高度解码；核对 SMODE2 字段偏移；窄宽度帧的行缓冲清零边界。
- **预期收益**：消除显示裁剪/黑帧隐患（不提速，正确性项）。
- **风险**：显示路径改错直接影响首帧/FMV 呈现；R2-79 指出 FMV/logo 走 FXC 经典帧捕获另一条路径，排查时需区分。
- **回退开关（默认 0）**：`PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；修正本身不设关。
- **依赖**：无硬依赖；可与 R6-D7 并行。
- **交给 agx 的问题**：
  1. `smode2_bq`/SMODE2 在显示寄存器里的真实偏移是多少？当前代码读 0x40 是否确为 SYNCH1？
  2. 窄宽度（非 640/512 等标准宽度）帧上传时，行 pitch 与清零边界应如何算？
  3. latch 帧与显示源 FBP 切换（`s_lastDisplayFbp`/`s_lastSourceFbp`）在双缓冲交替场下会不会用错帧？

### R6-D10 ｜ round5 ⑥⑦⑧⑨⑩ ｜ glhw 五段补丁按 Q5 落地

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:20-24`（⑥⑦⑧⑨⑩ 现状）：均「未做/未做（回归已 PASS）/未做（既有实现未回退）/未做」；agx Q5 五段见 `02_agx\round5\round5_summary.md:43-47`：`:43` a)「FBO 深度附件与 host Z：深度脏页与颜色页集分开追踪……未完成整数 Z 归一化/反深度前，GEQUAL/GREATER/NEVER 维持拒绝」；`:44` b)「纹理增量上传：脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带」；`:45` c)「非阻塞 PBO 双槽流水：`glFenceSync` + `GetSynciv` 非阻塞探测」；`:46` d)「隐藏窗口 HGLRC + 互斥：保存/恢复 prev HDC/HGLRC、跨线程检测」；`:47` e)「ABE 走 GPU：现状已部分支持（5 种组合映射 + tcc=0 顶点 Alpha / tcc=1 纹理 Alpha）」。
  - 上游 GL 能力分级：`round2_incremental_digest.md:228`（§9.15）：4.6→4.3 逐级尝试，GLSL 430，拿不到硬件渲染器降级软件光栅兜底。
- **当前代码状态（`ps2xRuntime\src\lib\gs\glhw\` 定向核对）**
  - 配置：`gs_gl_config.cpp:122-125`——`enablePboReadback` 默认 **true**（`:122`）、`pboNonBlocking=0`（`:123`）、`enablePersistentRing=0`（`:124`）、`enableDepthTest=0`（`:125`）；**未见**增量纹理上传、隐藏上下文复用、GPU ABE 混合的独立配置项。
  - 已有底座：`gs_gl_device.cpp:226-233` RAII 上下文绑定守卫（`GSGlScopedMakeCurrent`）、`:430-460` `MakeCurrentInternal`；`:505` offscreen hidden window 兜底；`:574` dummyRc；`:722-744` offscreen WGL Core context；`:854/858` `glFramebufferTexture2D`/`glFenceSync` 函数指针；`gs_gl_hw_backend.cpp:1092` 双 PBO + `GL_SYNC_FENCE` 异步读回显示矩形；`gs_gl_vram.h:22` FboBlit 枚举。
- **建议改动面（五段，逐段独立开关、独立 A/B）**
  1. FBO 深度附件 / host Z 跟踪：按 ZBP 建深度纹理，ATE/ZTEST 走真实深度；
  2. 增量纹理上传：脏纹理页增量 `glTexSubImage*`，避免整纹理重传；
  3. 非阻塞 PBO：`pboNonBlocking` 打开后走 fence 异步收割，避免 `glFinish` 阻塞；
  4. 隐藏 HGLRC + 互斥：复用离屏上下文，绑定/释放加锁，替代每帧 MakeCurrent 抖动；
  5. GPU ABE 混合：把可映射的 PS2 混合因子映射到 GL blend，不可映射回退。
- **预期收益**：GL 后端从软件光栅/FBO blit 向硬件光栅推进；具体帧率收益待逐段 A/B，不预设。
- **风险**：GL 驱动差异大（HD4400 级）；深度/混合映射错会色偏或遮挡错误；上下文复用涉及线程归属纪律（R2-43/46）。
- **回退开关（默认 0）**：`PS2X_GL_FBO_DEPTH`、`PS2X_GL_TEX_INCREMENTAL`、`PS2X_GL_PBO_NONBLOCKING`（已有 `pboNonBlocking` 默认 0）、`PS2X_GL_HIDDEN_RC`、`PS2X_GL_GPU_ABE`，全部默认 0。
- **依赖**：每段先在 GL 4.6/4.3 两级驱动验证；不阻塞 DX11 P0。
- **交给 agx 的问题**：
  1. 五段补丁各自的最小验收用例与回退判据是什么？哪段风险最低应先做？
  2. GL 上下文复用（隐藏 HGLRC）在 EE/GS/Vif1Worker 多线程下，绑定守卫与锁顺序如何避免 R2-46 记录的持锁 join 死锁？
  3. PS2 ABE 因子映射到 GL blend 的可映射子集清单，哪些组合必须回退 CPU？

---

## 三、P2：工具链 / 真机 / 架构纪律项

### R6-D11 ｜ round5 ⑮ ｜ sccache 接入：切 Ninja 或 target 级 COMPILE_LAUNCHER

- **资料证据**
  - `round5_final_summary.md:29`（⑮ 现状）：「安装完成，未生效……下一轮：切 Ninja 生成器，或 shim 脚本 `sccache cl.exe %*`。」
  - `dx11_work\03_impl\round5_sccache_report.md:41`：VS 2022 生成器下 `ps2_runtime.vcxproj` 无 `CLToolExe`/`CLToolPath`/sccache 引用；`:45` `Compile requests 0`、`:47` `Cache hits 0`；`:55` 结论「launcher 已在缓存层配置，但 VS 2022 生成器没有把它落到 cl.exe 编译命令上……建议复测方向：改用 Ninja 生成器，或在 target 上显式设置 `COMPILE_LAUNCHER` 属性后重新 configure 验证」。
- **当前代码状态**
  - `ps2xRuntime\CMakeLists.txt:20-33` 已 `find_program(PS2X_SCCACHE_PROGRAM sccache)` 并设 `CMAKE_C/CXX_COMPILER_LAUNCHER`；缓存层有值，但 VS 工程文件无 `CLToolExe/CLToolPath`（report §2.2）。本机 sccache 0.18.0 已装。
- **建议改动面**：方案 A 改 Ninja 生成器重新 configure；方案 B 给编译 target 显式设 `COMPILE_LAUNCHER`；复测 `sccache --show-stats` 出现非零 Compile requests。
- **预期收益**：重复编译命中缓存（收益取决于缓存命中率，待复测）；不影响运行时行为。
- **风险**：生成器切换可能牵动既有 VS 工程/调试配置；sccache 对 MSVC 预处理器哈希有时不稳，需观察 Non-cacheable 计数。
- **回退开关（默认 0）**：`PS2X_ENABLE_SCCACHE=OFF` 即不挂 launcher；不改动运行时开关。
- **依赖**：无；纯构建侧。
- **交给 agx 的问题**：
  1. 本项目 CMake 目标结构下，`COMPILE_LAUNCHER` 应设在哪个 target/目录级最稳？
  2. Ninja 与 VS 生成器在本仓库现有配置（/m:4、Release、NOMINMAX）下有无已知不兼容？
  3. MSVC 头文件/预处理器版本变化时，sccache 缓存失效键如何确认可靠？

### R6-D12 ｜ round5 ⑭ ｜ 真机移植：IsoDisc 光盘层 + config 桩表注册

- **资料证据**
  - `dx11_work\03_impl\round5_final_summary.md:28`（⑭ 现状）：「阻断（已留证）」，三端各 70s 超时，卡入口 `DirectJump 0x100134→0x100134`（`[guest-branch:missing-target]`，本地无静态重编译函数表 + 无 IsoDisc 光盘层），未出帧、无 ISO 读盘；`:71` 原文「⑭ 真机：需移植 IsoDisc 光盘层 + config 桩表注册（参考 fork `config_scaj201.toml` 有 202 条桩）」。
- **当前代码状态**
  - 光盘层：`ps2xRuntime\src\lib\Kernel\Stubs\CD.cpp` 实现 `sceCdRead` 桩查表/时序状态（`tryRead` 按 a0/a1/a2 等参数组合回退，`:207-261`），**未见 IsoDisc 镜像读取层**；clean 源码树本轮枚举**未见** `.toml` 桩表文件，也**未见** `PS2X_VM_CONFIG_PATH`/`PS2X_STUB_CONFIG` 环境变量引用。
  - 真机侧 `android/`、`vita/` 目录存在骨架（见代码盘点）。
- **建议改动面**：移植/对接 IsoDisc 镜像读取到 CD 层；按真机机型登记 config 桩表；先在模拟器路径验证桩表解析，再上真机。
- **预期收益**：真机可引导到标题画面（前置条件，不提速）。
- **风险**：光盘异步读/seek 时序与 EE 线程同步错会卡死；桩表漏注册表现为 missing-target 跳过。
- **回退开关（默认 0）**：真机/光盘路径不默认开；桩表与配置路径待登记后再补开关，回滚方式为不设对应环境变量。
- **依赖**：R6-D11 工具链稳定后再做真机迭代；与 R6-D7 等运行时项无强耦合。
- **交给 agx 的问题**：
  1. IsoDisc 层在现有 CD stub 接口上需要补哪些命令（read/seek/stat/异步回调）？
  2. config 桩表的注册格式（stub 名 → 地址/实现）在仓库内有无既有范例可复用？
  3. 真机引导前，模拟器侧需要哪些日志/探针才能定位 missing-target 与读盘阻塞？

### R6-D13 ｜ NEW（架构纪律）｜ RING 环形上传安全论证前置；DYNAMIC_RING 不翻默认

- **资料证据**
  - `round2_incremental_digest.md:88`（R2-32）：RING 默认 32MiB（clamp 16–64MiB，`kPrimBytes=320B=80×uint32`）；安全论证必须覆盖 buffer 范围、对齐（2 的幂，`sizeof(GsHwVertex)=40` 不能直接作 alignment，改 16B）、回绕、GPU 未完成读取覆盖、`WRITE_NO_OVERWRITE` 语义、设备丢失/失败路径。
  - `:90`（R2-33）：`DYNAMIC_RING` 实测更差（upd 773ms/s，上传耗时放大约七倍），**不要**开环形动态上传做常规测试；RING 须先独立 A/B 再组合。
- **当前代码状态**：RING/环形缓冲相关结构在 DX11 后端与 GL `persistentRing`（默认 0）；本轮未逐行核对环形范围/对齐实现（待实测）。
- **建议改动面**：在下一轮任何环形上传改动前，先出安全论证清单逐项过；DYNAMIC_RING 类负收益方案保持默认关。
- **预期收益**：避免环形覆盖导致的 GPU 读到旧/脏顶点这一类难定位故障。
- **风险**：论证不足就上环形，回绕覆盖 GPU 在读区间会花屏/崩溃。
- **回退开关（默认 0）**：环形/持久缓冲类开关默认 0；`PS2X_GL_PERSISTENT_RING` 沿用现状。
- **依赖**：与 R6-D6 batcher V2 的顶点布局对齐配套。
- **交给 agx 的问题**：
  1. 当前环形缓冲的范围、对齐、回绕判定代码分别在哪些函数？是否已有 fence/NO_OVERWRITE 保护？
  2. GPU 未完成读取时，环形回绕如何检测并拒绝覆盖？
  3. 设备丢失/Map 失败路径在环形下是否能安全降级到 staging？

### R6-D14 ｜ NEW（架构纪律）｜ HW_RT 读回必须 fence/resolve；禁止只靠 hostNewer_ 推断 RTV 脏页

- **资料证据**
  - `round2_incremental_digest.md:70`（R2-25）：HW_RT 后 RTV/DSV 输出不经过 vramBuf UAV，必须在每个需要主机读回的点（ReadVram/SnapshotVram/Present 前 pullGpu/`latchHostPresentationFrame`）插 GPU fence/事件做 RTV→staging→host resolve/copy；**禁止只靠 `hostNewer_` 页集推断 RTV 脏页**。
  - `:194`（R2-77）：六处 resolve 触发点（BeginTransfer/UploadImage/pushGpu/pullGpu/Present/FBP 切换）；UAV 回退分支 resolve 后显式 `pushGpu()` 再 `bindGpuState()`；FBP 切换 resolve 后建议显式 pushGpu（现靠 texOverlap 兜底，脆弱）。
- **当前代码状态**：DX11 `pullGpu`/`pushGpu`/`resolveHwRt` 在 `gs_dx11_vram.cpp`/`gs_dx11_backend.cpp`（本轮未逐行核对 fence 插入点，待实测）；GL 侧已有 `glFenceSync` 函数指针（`gs_gl_device.cpp:858`）。
- **建议改动面**：按六处触发点核对 fence/resolve 闭环；FBP 切换把 texOverlap 兜底改为显式 pushGpu。
- **预期收益**：消除跨路径读到旧 GPU 结果的隐患（正确性项）。
- **风险**：fence 加太多会拖慢提交；需区分必须同步点与可异步点。
- **回退开关（默认 0）**：诊断开关 `PS2X_DX11_RESOLVE_TRACE=1`；同步本身不设关。
- **依赖**：R6-D5 增量镜像落地前先把本纪律坐实。
- **交给 agx 的问题**：
  1. 六处 resolve 触发点当前哪些已插 fence、哪些仍靠页集推断？
  2. RTV→staging→host 的 resolve 在 DX11 用 CopyResource+Map 还是更轻的 staging 路径？
  3. FBP 切换时显式 pushGpu 应放在 activateHwTarget 的哪一步，避免重复 resolve？

---

## 四、不要做 / 已证伪清单（避免下一棒重复造轮子）

| # | 方向 | 否决依据（资料） | 结论 |
|---|---|---|---|
| N1 | 减少“重复提交/重复哈希”当主优化 | `round2_incremental_digest.md:94`（R2-35）：同帧完全重复哈希率 0.45%（判据 <5%），屏外 6–9%；前端无同址二次入队/重放循环，DMA 无重复消费 | 不要做 |
| N2 | `DYNAMIC_RING` 动态环形上传做常规路径 | `:90`（R2-33）：实测 upd 773ms/s，上传耗时放大约七倍，负收益 | 不翻默认，不重做 |
| N3 | std140 UBO 替代 glUniform；跨 CLUT 图集合批；TEXFLUSH 当 no-op 优化；一刀切过滤透明混合 | `:231`（§9.18）、`round2_incremental_digest.md` R2-7 | 已证伪，不重做 |
| N4 | 整条管线状态缓存 + 跳过 setter | `:230`（§9.17）：实测负收益；状态去重只做参数级（prelude/绑定参数没变时跳过重复调用） | 不要做 |
| N5 | 把 AVX2 宽度堆砌到 VU1 解释/JIT | `:162`（R2-63）、`:229`（§9.16）：VU1 当前不是主墙；AVX2 收益在 CPU 光栅填充，不在 VU1 | 不做 |
| N6 | 覆盖率不达标时禁止回退强行达标；用常数 z=0 冒充深度测试 | `:176`（R2-68）、`:220`（§9.7） | 红线，禁止 |
| N7 | 凭 `IMAGE packet truncated` 警告改 GS 解包逻辑 | `:114`（R2-42）：8 条 truncated 为已知噪音，各基线都在；R16-D 正是被这类警告启发犯错 | 不要改 |
| N8 | 同一资源同时绑 SRV 与 UAV | `:180`（R2-70）：只读采样走 SRV，可写走 UAV；同绑绕过纹理缓存、触发管线保守串行化 | 禁止 |
| N9 | 发布编译用 `-march=native` | `:229`（§9.16）：基线 `-march=x86-64-v2`（SSE4.2/POPCNT），AVX2 显式 opt-in 查 CPUID | 禁止 |
| N10 | 在 VIF 解释循环内自旋忙等；持锁 join；join 后再投递 | `:120`（R2-44）、`:122-124`（R2-45/46） | 线程纪律红线 |
| N11 | 结构不支持的 VU1 block 强推 native；Fast VU 当逐比特 | `:140`（R2-52）、`:156`（R2-60）：不支持留精确引擎；Fast VU 是近似，对比必须 fallback+replay | 不要强推 |
| N12 | 把 host 呈现次数当游戏帧率 | `:235`（§9.22）：验收看 guest 帧 p95/p99 与最长慢帧；guest_flip_hz 与 host_hz 分开统计 | 口径纪律 |

---

## 五、本轮未在资料中定位、需自行验证的事项（不得当作已证事实）

1. GL 后端如何接入 16 纯虚方法的 `gs_backend.h` 接口与 fallback 层级（`round2_incremental_digest.md:56` R2-20）。
2. `EstimateTargetPages()` 整行估页公式是否存在、按何口径估脏页（`:184` R2-72）。
3. Present 层 raylib `UpdateTexture()` 逐帧喂 pixels 的具体调用点（`:178` R2-69）。
4. vramSrv 只读 SRV 绑定与 t0/t1/t3 槽位清理的当前行号（`:180-182` R2-70/71）。
5. UMA/统一内存在本项目代码中的显式抽象（`:62` R2-21，资料中未见术语）。
6. 合并件 #095 技术档案（380,953 行）本轮未逐字重读；其中细颗粒结论以已存档 digest 为准，引用前需回档案复核。

## 六、产物与凭据

- 本报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_optimization_directions.md`
- 覆盖核对：`round6_coverage_check.md`（旧，脚本抽取口径）；`round6_coverage_check_v2.md`（返工核验状态）；代码盘点：`round6_codeinventory.md`
- 出处核验：`round6_work\audit_citations_v2.py`、`round6_work\citation_audit_v2.json`（旧 `audit_citations.py` / `citation_audit.json` 保留未覆盖）
- shards_v2 校验器：`round6_work\validate_shards_v2.py`、`round6_work\shards_v2_validation.json`（当前 BLOCKED）
- 机器核对数据：`round6_work\manifest.json`、`cross_check.json`、`index_audit.json`、`entries_meta.json`
