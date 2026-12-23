# round6 方向复核与重编慢证据（round6_directions_delta）

- 复核基线：分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；复核时间 2026-12-22。
- 口径：源码结论以 HEAD 已提交内容为准；工作区存在子代理3 进行中的未提交改动，单独标注，不把未编译自检闭环的内容记为“已落地”。
- 对照材料：
  - 方向总报告：`dx11_work/01_experience/round6_optimization_directions.md`（D1–D14）
  - agx 回执：`dx11_work/02_agx/round6/live/reply_01_01r.md`（Q1 补丁）、`reply_01.md`、`reply_02.md`（0 字节，Q2 待重发）、`prompt_01_01r.md`、`result_01_01r.txt`（ok=True）
  - 实现/日志：`dx11_work/03_impl/round6_*`（子代理3 进行中）；历史：`round5_final_summary.md`、`round5_sccache_report.md`
  - round6 裁决：`dx11_work/03_impl/agx_review/round6_verdict.md`（R6-1..R6-10）

## 〇、工作区未提交改动快照（git status / diff，复核时截取）

`git status --short` 显示 5 个源码文件相对 HEAD 有未提交修改：

| 文件 | diff 量 | 内容（与 Q1 补丁对照） |
|---|---:|---|
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` | +3 | 新增 `bool enableEdgeCoverage = false;`（config.h:90 附近） |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` | +2 | `cfg.enableEdgeCoverage = ParseBoolEnv("PS2X_DX11_EDGE_COVERAGE", false);`（config.cpp:152 附近） |
| `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl` | +2 | 新增 `FLAG_EDGE_COVERAGE = 1u << 7u;`（common.hlsl:27-28） |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` | +5/−2 | `FillCbFromBatch` 加第 6 参 `enableEdgeCoverage`；bit7 置位；`BindAndDrawBatch` 按开关拆 `drawVertCount`（3/4） |
| `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl` | +36/−8 | 新增 `FLAG_EDGE_COVERAGE` 门控重心分支，现状路径保留为 else |

> 结论：Q1 补丁 **部分合入工作区，尚未提交、未跑四配置自检闭环**；下列 D1 状态按“进行中”记。除这 5 个文件外，HEAD 工作区无其他源码改动。

## 一、D1–D14 逐条核验（HEAD 0681ef2 静态证据）

状态口径：**未落地** = HEAD 源码无对应实现；**进行中** = 工作区有未提交改动；**部分** = 骨架/探针在，主体未接；**已落地** = HEAD 已含且有自检凭据（本轮静态复核范围内）。

| 编号 | 方向 | HEAD 证据（file:line） | 状态 | 复核备注 |
|---|---|---|---|---|
| R6-D1 | 边覆盖 / 重心口径对齐（准入漏斗 + PS 重心 + 退化剔除） | 准入：`gs_dx11_eval.cpp:204` PrimType、`:209` TextureEnabled、`:212` Clut、`:215` ScissorInvalid、`:221` XyOffset、`:224` FbPsm、`:225` FbMsk、`:226` ScanmskActive、`:232` ZWriteOrTest、`:241` Date、`:242` Ate、`:244` Pabe、`:245` Fba、`:246` Fge、`:247` Dthe、`:248` Colclamp、`:249` Aa1、`:252` AbeUnsupported；PS 现状路径：`shaders/gs_uav_ps.hlsl:144-158`（`area==0.0f` 剔除、v0 为基准、容差 0） | **进行中** | HEAD 为旧重心/零容差路径；Q1 补丁已部分入工作区（见 §〇），待子代理3 编译 + `dx11_compare` 量化。 |
| R6-D2 | 深度 / 纹理 / CLUT PSM 白名单对齐 | FB PSM：`gs_dx11_eval.cpp:28-29`（CT32/CT24/CT16/CT16S，HW_RT 仅 CT32）；Z PSM：`:32-35`（Z32/Z24）；Tex PSM：`:37-43`（CT32/CT24/CT16/CT16S + T8/T4/T8H/T4HL/T4HH）；索引 PSM：`:49-57`；CLUT PSM：`:60-63`；开关默认：`gs_dx11_config.cpp:143-145,148` | **未落地**（白名单即现状；扩大/对齐口径未变） | 与 round5 残留一致：CT16/CT16S/Z32 swizzle 未移植（见 D3）。 |
| R6-D3 | CT16/CT16S/Z32 swizzle 移植 + 读写侧占位收口 | 仅 C32 swizzle：`shaders/gs_uav_common.hlsl:227` `AddrC32Swizzle`；线性地址占位：`:199-204`（`AddrLinearBytes` 注释“实现待定”）；读写侧占位：`gs_dx11_vram.cpp:521-522`（Read/WriteVram 一期未接 cpu_ swizzle 路径） | **未落地** | 与 round5 R7-4 残留一致；`vram.cpp:521-522` 属读写侧独立占位，见 §三.2。 |
| R6-D4 | 高风险开关默认值复核（同态合批 / 纹理采样 / CLUT / 混合 / 异步拉取 / 诊断） | `gs_dx11_config.cpp:78` compare=false、`:86` batching=false、`:87` ringReuse=false、`:88` d1d2=false、`:131` shaderCache=false、`:132` presentFallback=true、`:139` batchFlushDrain=true、`:140` preciseDirtyPages=true、`:142` sameStateBatching=false、`:143` textureSampling=true、`:144` clutSample=false、`:145` csm2Clut=false、`:148` hwBlendOpen=false、`:149` regionPresentPull=true、`:150` asyncPull=false、`:151` statsLogging=false | **未翻默认**（HEAD 保守） | 工作区仅新增 `enableEdgeCoverage`，默认 false，未改变既有默认口径。 |
| R6-D5 | 纹理镜像增量上传（连续脏页合并 + 回退阈值） | 镜像页集：`gs_dx11_vram.cpp:104,124,165,212,223,225,241,245,246,247,357,400,580`（`hostNewer_` 位集）；全仓 Grep 无 `mirrorDirty_` / `mirrorNeedsFullSync_` / `INCREMENTAL_MIRROR` 符号 | **未落地** | 写侧 hostNewer 位集在；增量脏页合并缓冲与阈值未建。 |
| R6-D6 | batcher 合入（合并上传缓冲 + 顶点布局） | 目录无 `batcher.{h,cpp}`（`src/lib/gs/dx11/` 枚举确认）；顶点结构 `gs_dx11_backend.cpp:24-33` `VsInputCpu{pos[2],color[4],tex[2],q,uv[2],fog,zDs[2]}`，`:34` `static_assert(sizeof(VsInputCpu)==56u)` | **未落地** | **勘误**：方向报告原文写“VsInputCpu 40B”，HEAD 实际为 **56B**（静态断言 :34）；合批键/CLUT 槽锁定见 `backend.cpp:111,137-138,167-169`。 |
| R6-D7 | CPU 脏行 Present 读侧缓存接线 | 写侧簿记：`gs_cpu_backend.cpp:1903`（`m_dirtyPresent` 构造）、`:1944` `MarkFrameRowsDirty`、`:2124` `MarkSinglePixelDirty`、`:3913`、`:4137`；读侧未接：`:4302-4304` `thread_local GSCpuBackend snapshotBackend; snapshotBackend.Initialize(...); return snapshotBackend.PresentFromLocalMemory(shown);` | **未落地** | 读侧每次临时构造 thread_local 后端，跨帧缓存不复用；与 round5 ⑪ 一致。 |
| R6-D8 | CPU 后端独立 SIMD 优化 TU（AVX2/SSSE3） | 探针：`gs_cpu_backend.cpp:1876-1877`（`ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true)` + `ProbeCpuAvx2Support()`）；探针实现：`gs_cpu_opt_helpers.h:60-81`（OSXSAVE+AVX+XCR0+AVX2 位）；头内 span 填充：`:172-185` `FillCt32Span32`；无 `gs_cpu_opt_avx2.cpp` 独立 TU（Test-Path=false）；后端未调用 `FillCt32Span32`（backend.cpp Grep 无命中） | **部分** | 探针 + 头内 AVX2 span 工具已备，但后端热路径仍走 portable baseline；独立编译单元未建。另见 §三.5 配置默认值不一致。 |
| R6-D9 | UploadFrame 残影 / 黑屏口径回归 | `ps2_runtime.cpp:380` `UploadFrame`；`:384-385` `s_lastDisplayFbp/s_lastSourceFbp`；`:442-448` 按 tick latch 主机帧；`:462-467` `copyLatchedHostPresentationFrame` 全量拷入 `s_scratch`；`:480-505` 全黑扫描（`s_perfLog` 门控）；`:526-527` 回写 fbp 缓存 | **未落地** | 帧源切换/部分宽度清零/黑帧统计口径未按 round5 Q6c 矩阵收口；当前黑帧扫描仅在 `PS2X_PERF_LOG=1` 时执行。 |
| R6-D10 | glhw 路径默认开关（PBO 非阻塞 / 持久环形 / 深度附件） | `gs_gl_config.cpp:122` `enablePboReadback=true`、`:123` `pboNonBlocking=false`、`:124` `enablePersistentRing=false`、`:125` `enableDepthTest=false` | **未落地** | 与 round5 ⑦⑧⑥ 一致；GL 后端默认仍阻塞 PBO / 无持久环 / 无深度附件。 |
| R6-D11 | sccache / 编译缓存在 VS 生成器下生效 | 配置：`ps2xRuntime/CMakeLists.txt:21-29`（`find_program(PS2X_SCCACHE_PROGRAM sccache)` → `CMAKE_C/CXX_COMPILER_LAUNCHER`）；历史实测：`round5_sccache_report.md:41,45,55,194,200,210`（VS17 生成器不把 launcher 写入 vcxproj；Compile requests 0/executed 0/hits 0/misses 0；restore1 10.29s、noop2 4.08s） | **机制未生效** | 代码层配置在，但 VS 生成器路径 launcher 未落到 cl 命令；详见 `round6_rebuild_slow_directions.md`。 |
| R6-D12 | scratchpile IsoDisc 光盘层 + env 桩表配置 | `Kernel/Stubs/CD.cpp` / `CD.h` 全仓 Grep 无 `IsoDisc` / `PS2X_VM_CONFIG` / `PS2X_STUB_CONFIG` / `toml` 命中；`game_overrides.cpp:23-25,173-180` 为运行时 descriptor 注册表，无 env/toml 桩表装载；`ps2xRuntime/module/` 目录当前为空 | **未落地** | 与 round5 ⑭ 阻断项一致：真机 ELF 无光盘层/桩表不可启动。 |
| R6-D13 | 环形缓冲 / 上传缓冲复用与围栏 | 环形结构：`gs_dx11_ring.h:66` `elementStride_=16u`、`:68` `alignment_=16u`；实例化：`gs_dx11_backend.cpp:327` 顶点环 256 元素、`:328` CB 环 64 元素；围栏未实现：`gs_dx11_ring.cpp:156-163`（复用关闭时每次 DISCARD 重置）、`:204-216`（`EndFrame` 不跨帧持有切片） | **部分** | 环形缓冲在；跨帧 NO_OVERWRITE 复用所需的 ID3D11Fence/查询回收未做。 |
| R6-D14 | GPU↔CPU 回读 resolve / 围栏生命周期 | 双 staging + 双 EVENT：`gs_dx11_vram.cpp:79-95`（`D3D11_QUERY_EVENT` 双槽创建）、`:293` `End(slot.eventQuery)`、`:326/:342` `GetData` 轮询/强制收割；`PullGpu/PullGpuAsync` 内部：`:449,:469` | **部分（需勘误）** | 方向报告“无独立 resolve/围栏”与 HEAD 现状有出入：**一期 EVENT 围栏已存在**（round5 ② 落地，双槽异步回读）；未做的是与 D13 同源的跨帧 fence 复用与 ring 切片生命周期管理。 |

### 附：round6 裁决 R6-1..R6-10 在 HEAD 的落地复核（避免与 D 表重复记账）

| 裁决 | HEAD 证据 | 状态 |
|---|---|---|
| R6-1 fbp/zbp 单位 ×32 | `backend.cpp:528-529` `fbp << 5u`、`:537-538` `zbp << 5u` 后入 estimate | **已落地**（DX11 estimate 入口已补换算；glhw Read/WriteVram 侧单位契约仍见 verdict §五 遗留疑问） |
| R6-2 PBO 收割槽位分流 | `gs_gl_vram.cpp:934` `TryHarvestPresentReadback(allowBlockingWait)`、`:997-1006` 阻塞旧槽收割、`:1012-1017` 非阻塞旧槽/新槽分流 | **已落地** |
| R6-3 glhw xyoffset 定点截断 | `gs_gl_state.cpp:342-345` `float(ofx)*(1/16.0f)` / `ofy` 同口径，不再 `>>4` 丢小数 | **已落地** |
| R6-4 dimx 64 位 + mmin/texa 入键 | `backend.cpp:128` `uint64_t dimx`、`:139,:147` 比较、`:174` `tex1Mmin`；`tex1Pack` 掩码见 `:126,203` | **已落地** |
| R6-5 页估计 stride 取整 + 非对齐 +1 守卫 | `gs_dx11_pages_estimate.h:96` 向上取整 stride、`:97,:99,:113-116` 非对齐相邻页守卫 | **已落地** |
| R6-6 CPU SubmitNow 扣 xyoffset + 上传/拷贝标脏 | `gs_cpu_backend.cpp:1920-1929` 扣 `ofyPx`、floor/ceil；`:2110-2111,:4111-4114` 关联写侧 | **已落地**（SubmitNow 扣减；UploadImage/Local→Local 标脏口径见 verdict 原文，本轮未逐行复核） |
| R6-7 SPRITE/纹理/ABE 准入核验 | 本轮未在 GL/DX11 准入补对应自检；`gs_gl_state.cpp` `vCount` 分支与 harness 覆盖属待核验项 | **未闭环** |
| R6-8 Fast 无条件线性兜底过标 | `pages_estimate.h:119-128` 线性兜底仅在 `TargetPixelOffset(psm)==nullptr` 时启用 | **已落地** |
| R6-9 AVX2 探针 OSXSAVE 校验 | `gs_cpu_opt_helpers.h:70-81` OSXSAVE/AVX/XCR0/AVX2 位齐检 | **已落地**（探针层；span 填充未接后端，见 D8） |
| R6-10 VU1 入口守卫清单 | `ps2_vu1_core.cpp:29-63,1682-1699` 静态钩子，默认 OFF | **已落地**（零开销门控；native 块未接，见 verdict 原文） |

## 二、Q1 回执补丁与 HEAD 源码结构吻合核对

回执：`reply_01_01r.md`（`result_01_01r.txt`: `ok=True cfg=True model=True closed=True`）。

### 2.1 结构吻合项（逐项对过 HEAD 与工作区 diff）

| 核对点 | HEAD 现状证据 | 回执主张 | 吻合度 |
|---|---|---|---|
| `FillCbFromBatch` 参数个数 | `backend.cpp:215-216` HEAD 为 5 参：`(cb, b, box, clutSlot, useIdxTex)` | 加第 6 参 `enableEdgeCoverage` | ✅ 工作区 diff 已加第 6 参；签名处 `:216` 与调用点一致 |
| `FLAG_FST` 位序 / bit7 空闲 | `common.hlsl:25` `FLAG_FST = 1u << 6u`；`:18-26` 位 0–6 已用，**bit7 空闲** | `FLAG_EDGE_COVERAGE = 1u << 7u` | ✅ 位 7 无冲突；工作区 common.hlsl:27-28 已落 |
| PS 补充字段 g_vTex/g_vPos | `common.hlsl:44-47` `g_vTex/g_vPos/g_vCol/g_vZBits` 已声明；`ps.hlsl` 现状已引用 `g_vPos`（`:144-146`）与 `g_vTex` | 补丁读 g_vTex/g_vPos | ✅ 字段齐备，无需新增 CB/结构 |
| `BindAndDrawBatch` 拓扑/顶点数 | HEAD `backend.cpp:923,962` `TRIANGLELIST` + `Draw(3,0)`；VS 已按 bbox 四边形输出：`shaders/gs_uav_vs.hlsl:12-13`（vid0/1/2/3 四角） | 开关开时 4 顶点 `TRIANGLESTRIP` 展开完整 g_bbox，消除右下截断 | ⚠️ 工作区已拆 `drawVertCount`（854）；**拓扑是否随 4 顶点切到 STRIP 需子代理3 复核**（见风险 R2-1） |
| `BindAndDrawGroup` 共享 CB 锁定 first.batch | HEAD `backend.cpp:1004` 组 CB 仅按 `items[start].batch` 填一次；`:1018,:1057` 组内 `Draw(vertCount)` | 回执 §6.2 指出混合状态合批时 CB（bbox/vPos/vCol/vTex/vZBits/flags）锁首图元错配 | ✅ 问题成立；**工作区 diff 未改 group 路径，属待办** |
| CPU 参照公式 | `gs_cpu_backend.cpp:3460` denom=`(fy1-fy2)*(fx0-fx2)+(fx2-fx1)*(fy0-fy2)`；`:3461` 阈值 `fabs(denom)<0.001f`；`:3464` winding；`:3465` `invAbsDenom`；`:3466` `kEdgeEpsilon=1e-4f`；`:3557-3558` w0/w1；`:3564` 入内判定 `w0/w1/w2 < -kEdgeEpsilon` | HLSL 移植：同 denom、同 0.001 退化阈值、winding×invAbsDenom 顺序、w2=1−w0−w1、1e-4 容差 | ✅ 公式逐项吻合（浮点精度差异见风险 R2-2） |

### 2.2 落地风险点清单（供子代理3 审查对照）

- **R2-1 拓扑/顶点数联动**：HEAD 后端拓扑是 `TRIANGLELIST`（`backend.cpp:923,962`），VS 却是为 4 顶点 strip 四边形写的（`vs.hlsl:12-13`）。切 4 顶点时若只改 `drawVertCount` 不改拓扑，会出退化/杂散三角形。需确认 `IAS/primitive topology` 与 `Draw` 顶点数同步。
- **R2-2 浮点口径差异**：CPU 边界用 double scale + 1e-6 误差裕度（`cpu_backend.cpp:3477,3485`），HLSL 移植为纯 float 重心 + 平 1e-4 容差；贴边/接缝仍可能有 ±1px 差异，**待实测**（`dx11_compare` A_Solid/B_CT32 用例量化）。
- **R2-3 flags 打包两处重复**：`FillCbFromBatch` 内联打包（`backend.cpp:239-241`）与 `BindAndDrawBatch` 内联打包（`:896`）各一份；回执 §6.1 建议收敛到共享填充，当前未做。后续新增标志位必须双改，存在漂移风险。
- **R2-4 group 路径未修**：`BindAndDrawGroup` CB 锁首图元（`backend.cpp:1004`）未随 Q1 改；混合状态合批时 CB 状态错配风险仍在。
- **R2-5 位冲突复核**：bit7 已用于 `FLAG_EDGE_COVERAGE`；需复核 `flags[0]` 未来位分配与 `flags[1]/flags[2]/flags[3]`（CLUT/CSM2/索引纹理位）无重叠。
- **R2-6 双分支编译产物**：`ps.hlsl` 现状分支与新分支并存；需确认 fxc/运行时着色器编译两分支均通过、无未使用变量告警；关开关路径必须与 HEAD 逐像素一致（零改动承诺）。
- **R2-7 自检闭环未完成**：工作区改动尚无提交；需跑四配置构建 + `dx11_compare` off/on 量化。本轮可见 `round6_*` 日志状态（`dx11_work/03_impl/`，子代理3 进行中）：
  - 构建：`round6_build_ps2EntryRunner.log` EXIT=0，33.64s，仅既有 LNK4006/LNK4088；smoke 编译 8 个 TU 均 EXIT=0。
  - `round6_selfcheck_dx11_compare_off.txt`：A diff=253、B diff=800、C/D/E/F PASS；`round6_selfcheck_dx11_compare_on.txt`：A PASS diff=0、B DIFF 800、C/D/E/F PASS；两版 STATUS 均 DIFF `gpuAccepted=2`。
  - 其余自检：`compare.txt`（GL 比对）PASS；`cpu_present.txt` pixel_match=PASS（2.984ms/frame，复用占 7.6%）；`gl3.txt` Strip-4v/Sprite-2v PASS；`hw.txt` PureGPU-PBO/Mixed-Pull PASS；`pages.txt` PASS；`vu1.txt` failures=0 PASS；`gl1.txt` GL 4.30 HD4400 ready；`dx11.txt` device OK、VS/PS 编译通过。
  - 待办：B_CT32 纹理采样 800 像素差异未闭环；DX11 A 用例 off/on 口径差异需在四配置构建后复核。
- **R2-8 HLSL `abs()` 重载**：退化阈值 `abs(denom)<0.001f` 需确认 `denom` 为 float（HLSL `abs` 对 int/float 重载不同）；CPU 侧 `std::fabs` 已明确 float（`cpu_backend.cpp:3461`）。

## 三、方向报告未列出的新发现（仅列有源码证据项）

> 不重复 D1–D14 与 verdict R6-1..R6-10 已记账条目；下列为静态扫描新增。

1. **DX11 准入对非零 xyoffset 全拒，变换层扣减未在 DX11 路径实现**
   - 证据：`gs_dx11_eval.cpp:219-222`：`if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u) return Reject(XyOffset);`
   - 影响：带非零 xyoffset 的图元一律回退 CPU，DX11 GPU 占比下降；CPU 侧（`cpu_backend.cpp:1920-1929`）与 glhw 侧（`gs_gl_state.cpp:342-345`）已扣减，DX11 准入/VS 路径未跟进。关联 R6-3/R6-6，但 DX11 闸门本身未在裁决中点名。
2. **Read/WriteVram 读写侧仍是 swizzle 占位，未接 cpu_ 路径**
   - 证据：`gs_dx11_vram.cpp:521-522`：“线性地址占位；完整 PS2 页/块 swizzle 口径以 GSCpuBackend 为准；Read/WriteVram 一期应在 PullGpu 后转调 cpu_ swizzle 路径并标 HostNewer，当前占位待修。”
   - 影响：RMW 读写经此路径时地址口径可能错；与 R6-1 单位契约相邻，但属独立读写侧缺陷。
3. **环形缓冲无围栏，复用关闭时每次 Alloc 走 DISCARD 重置**
   - 证据：`gs_dx11_ring.cpp:156-163`（`!reuse` 时 `allocOffset=0u`、`WRITE_DISCARD`、`++discardCount`）、`:204-216`（`EndFrame` 清 `usedBytes_`，不跨帧持有）。
   - 影响：高频 Map/Unmap + 每次 DISCARD 弃缓冲内容；性能量级待实测。注：与 D13 同源，此处补充具体行为证据。
4. **CPU RMW 路径仅一次地址查表（既有 TODO）**
   - 证据：`gs_cpu_backend.cpp:2571` `// TODO: only one address lookup for rmw`，`:2572` `frmw` 判定。
   - 影响：RMW 读取帧缓冲前的地址查表可合并；属低优先性能项，未在方向报告列。
5. **CPU AVX2 配置默认值两处不一致**
   - 证据：`gs_cpu_opt_helpers.h:144` `ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", false)`（cfg 默认关）；`gs_cpu_backend.cpp:1876` `ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true)`（探针标志默认开）。
   - 影响：同一 env 两个默认口径；探针 `m_cpuAvx2` 为 true 但 `cfg.enableAvx2SpanFill` 为 false，状态语义易混。建议统一默认值并注明两者职责。
6. **DX11 回退路径保守标脏全盘**
   - 证据：`gs_dx11_backend.cpp:455`：回退 CPU 分支 `vram_->HostNewer().setAll();`。
   - 影响：任一图元回退即标全盘宿主脏，下一帧镜像上传量偏大；与 D5 增量镜像相关，属回退路径的过标行为，方向报告未单列。

## 四、待办与口径限制

- 子代理3 需在工作区改动上完成：四配置构建、`dx11_compare` off/on 量化、group 路径复核、flags 打包收敛；结果回写 `round6_*` 日志后再更新本表状态。
- 子代理2 Q2（`reply_02.md` 0 字节）待重发；本轮不对 Q2 内容做结论。
- 归档分片阅读进度见 `round6_coverage_check_v3.md`：342 条未读，凡引用未读分片的结论均为待复核。
- 本轮未运行游戏、未做真机/性能实测；所有“收益/影响”判断为静态推断，标注“待实测”。
