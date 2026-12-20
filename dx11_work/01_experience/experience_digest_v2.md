# 经验纪要终稿 v2 · experience_digest_v2.md（第 1 棒交付，供第 2 棒同步 agx / 第 3 棒落代码）

> 状态：第二轮补读已完成，**md 665/665、r15_md_extract 20/20、未读 0**；45/45 分片 done，findings 1732、docs 908、srcs 382（`_work\read2\validation.json`）。
> 本文件是对初版 `experience_digest.md` 的**修订 / 确认 + 新增可落地条目 + 上游真源码可用说明**；初版正文保留不动，冲突处以本文件 A 节为准。
> 出处口径：`unit_XX` = 分片编号（`_work\read2\shards\unit_XX.md`）；`档案:行号` = `zhz3项目完整技术档案.md`；`源码 文件:行号` = 已抽出上游源码树 `dx11_work\ref\zhz3_src\ps2xRuntime\`。凡原文无直接支撑者标 **【推断】**；未确认项见 D 节，不得写入下游实现。

---

## A. 对初版结论的修订 / 确认

| # | 初版结论（experience_digest.md） | 新证据（出处） | 处置 |
|---|---|---|---|
| A1 | M1 硬件准入漏斗 0% 命中，根因是 ABE：实测 99.98% 图元 `abe=1`；FGE 96.94%、atstAfail 3.17%。 | `unit_09` 档案:1974：ABE 开启约 99.98%；kind1=2,660,698/2,715,585≈97.98%；可识别三角 t4=2,684,795≈98.87%；zpkt zero 33,363 / image 26,546≈79.6%；vif1_worker_busy 95.3% 属非 GS worker。`unit_20/21`：w2 覆盖合并 6,939,089/7,174,638=96.72%，step7_atstAfail 是最后唯一主闸门；战斗窗 FGE≈97%。 | **确认 ABE 是 M1 0 批量根因**；FGE 由 96.94% 微调为 ≈97%。注意：96.72% 是“HW 资格预测覆盖率”，**不等于**硬件实际绘制比例（`unit_20` 档案:86682：surveyW2 谓词不含 ZTST/ZMSK/ZTE 及 (ate1,atst0,afail1) 析取项，资格与覆盖率口径必须分离）。 |
| A2 | UAV 软件路径在 HD4400 上仅 ~1.0 FPS（p50 895ms，draw 259ms，upd 53ms）。 | `unit_17` 档案:60280-60283,60308：三面墙依次 **PS/UAV ~670ms → Draw/RING 上传 65–90ms → P3 残余 ~100ms**；P2 空 PS/VS 保留 34k draw→3.5fps；P3 跳 draw→8fps。`unit_09`：PS/UAV 占 ~670ms、Draw 提交 ~36ms；cycRate draw=575.2ms/s、upd=120.0ms/s。 | **修订首墙定位**：第一墙是 PS/UAV 软件光栅，draw 提交是第二墙；不能只砍 draw。初版早期 survey 数字（p50 895ms）保留，与 P2/P3 拆分口径并列引用。 |
| A3 | 每图元一次 Draw 是提交墙主因；逐图元 draw 成本约 10.8µs。 | `unit_13` round8 reply / `unit_09`：**9.78µs/draw**、upd 1.69µs/draw；round7b 基线 55.6µs/prim（第7轮蜂群优化任务书.md）；战斗窗 ~44k draws/帧、avgBatch=1.044、ovl≈97% 闭区间 bbox 重叠。 | **确认**逐图元 Draw 是提交墙主因；单 draw 成本以核验值 **9.78µs/draw** 为准。“10.8µs”未在原文检索到，**不采用**（见 D1）。 |
| A4 | 状态压 80-uint 槽位 StructuredBuffer；单 run 512 prims。 | `unit_20` 档案:81838/82093/82377-82381：kPrimStride=80 是 **uint32 数**非字节，每槽 **320B**（80×sizeof(uint32_t)）；单 run 上限 **512×320=163,840B**（design 早期 40,960B 系漏乘 4；C1 原值 163,840B 正确）；ringBaseSlot=writeOffset/320，严禁 /80。源码 `ps2_dx11_gs_backend.cpp:179-190` 复核一致：kPrimStride=80u、kPrimBytes=kPrimStride*4、kMaxBatchPrims=256、kRunMaxPrims=512。 | **确认并勘误**：槽步长单位是 320B/槽；初版“80-uint”表述保留，落地换算必须乘 4。 |
| A5 | 16-bit PSM 用 `InterlockedAnd/Or` 原子半字 RMW。 | 源码 `ps2_dx11_gs_backend.cpp:1374`：`InterlockedAnd(vram[byteAddr >> 2], ~(0xFFFFu << sh), old);` 半字掩码按位移，4B 字内定位半字。 | **确认**。 |
| A6 | CLUT / FB 反馈环。 | 源码 `rd_texture.cpp:87-90`：`g_serialRing3d[]/g_serialRing2d[]`（FEAT-RD5/FIX-RD72）、`g_fbFeedbackRing3d[]/g_fbFeedbackRing2d[]`（FEAT-RD28b/FIX-RD72）；`gs_frontend.cpp:1548-1556,1712`：`s_rdDispFbw[4]` FEAT-RD28b 帧缓冲页范围；CLUT 环 2048 槽×1KB（`unit_01` zhz3_dx11.md:2763-2792）。 | **确认**。环在 RD/前端层；DX11 后端是否逐槽同步未在分片结论中确认（见 D3）。 |

---

## B. 新增可落地条目（只挑影响 DX11 后端 / 老电脑优化 / 全游戏适配的）

### B1 设备能力门槛：FeatureLevel / SM5.0 / UAV

- FL 列表含 11_1 / 11_0 / 10_1 / 10_0（`unit_21` 档案:89018-89024；源码 `ps2_dx11_gs_backend.cpp:947` 附近），但 **VS/PS 硬编码 SM5.0**（vs_5_0、ps_5_0），PS 经 UAV 写 VRAM（u0 绑定）。**FL10.x 设备能建设备却建不成 shader；SM4.0 不支持 PS UAV**（`unit_21` 档案:89024,89260-89269）。
- 双源混合需 **FL10_1+** 能力检测；HD4400=FL11_1，原生支持。设备回退顺序 **HARDWARE → WARP**（`unit_01` zhz3_dx11.md:3046-3061,2340-2357）。
- **落点**：目标机若为 FL10.x，SM5.0/UAV 后端不可用；能力探测必须在建设备后、编译 shader 前做分级回退（HARDWARE→WARP→CPU）。

### B2 COMPARE 解耦缺陷（ref_ 未转发传输/CLUT）

- `needPerPrim=(ref_!=nullptr)||!dxReady||RD takeover`：开 COMPARE 后强制逐图元，**绕开 RUNBATCH 与 HW_RT M2**；不解耦，M2 无法被 COMPARE 验收（`unit_20` 档案:80876,85980）。
- **ref_ 只收 Submit/Reset/Init/Present，未转发 LoadClut/BeginTransfer/UploadImage/Flush**；主机→GS 传输与 CLUT 只更新 DX 自己 `cpu_` 镜像，独立 `ref_` 不更新 → 加载条/标题纹理 ref 全黑。当前 COMPARE 对“传输/CLUT 驱动的画面”**不是完整黄金参考**，差异不能判 GPU 回归或固有语义差（`unit_20` 档案:85362,85394,85534）。
- 修复口径：四项传输在同一 `m_` 锁内转发 ref_（先 flushPending 再转发状态事件，保证 ref 图元/CLUT/传输/flush 顺序与 GPU 一致）；解耦后 ref_ 独立收图元、GPU 照走 RUNBATCH/HW_RT 快路径、Present 照常 compareFrames；5 处 replay 传 `!decoupleRef` 防双喂（`unit_20` 档案:80456,80495,81743,81744,86920）。

### B3 compareFrames 行步长（stride）bug

- CPU Present 固定 **640×512×4=1,310,720B** 缓冲，显示 width=512 / height=448；原 compareFrames 用 W*4 推行步长，致 y>0 逐行错位，**制造 44–50% 假差异**：f12 正确 130,261/917,504=14.20%，错位 94,317=10.28%（`unit_20` 档案:80330,80369,80373,85343-85426）。
- 修法：尺寸==640×512×4 且 W<=640/H<=512 时 stride=640，否则按 H 推导；比较器遍历整个 640×512 缓冲会把非显示行/列差异计入，正式口径只比显示区 width*height*4（`unit_20` 档案:85546,85659-85696）。

### B4 M2 深度铁律（SV_Depth / ZTE / 双源混合）

- **DepthEnable=TRUE 绝不能用常数 z=0 测试**：bbox 四边形 VS z 恒 0，不写 SV_Depth 时测试用光栅插值 z=0 会系统性错拒。首选真实 3 顶点 VS 输出 `pos=float4(ndcX,ndcY, v.z24/16777216, 1)`，w=1 线性、PS 不写 SV_Depth 保 Early-Z；若留 bbox 四边形，则 PS 无条件写 `SV_Depth=zv/16777216.0`（`unit_20` 档案:81569,81573,86681,86758-86797）。
- **WriteMask=ZERO 只禁写 DSV，不禁测试取深度**；UAV rmw 完全不读 ZTE，**不加 ZTE=0 短路**（`unit_20` 档案:86681,86729）。
- kind1 必须走 **D3D11 ID3D11BlendState(SRC_ALPHA/INV_SRC_ALPHA/ADD)**，PS 输出 `saturate(As*255/128)`；**严禁拷 RT 到 SRV 在 PS 手算 Cd**。双源：SV_Target0=rgb+rawPs2Alpha、SV_Target1=(0,0,0,saturate(As*255/128))；`OMSetRenderTargets` **只绑 1 个 RTV（NumViews=1）**，绑 MRT=2 会忽略 SRC1_ALPHA（`unit_20` 档案:81281,81562,81572,81709-81767）。
- M1 门条件实为 `if(!zmask || ztst!=1) reject`（要求 ZMSK=1 且 ZTST=ALWAYS）；设计表写 `!zmask` 属笔误，编码以 UAV 原行为准（`unit_20` 档案:86681；初版 §2.4 同口径）。
- 实测战斗窗 zmask1(不写深)仅 0.004%、ZMSK=0(开写深)占 99.99%；回退 UAV 会重演 M1 reject{zWrite=3,178,412} 0 批量事故，M2 首版即建 D32_FLOAT DSV+Z 页（PSMZ32 专用 swizzle）（`unit_20` 档案:81561,81570）。

### B5 Ring 规格、DISCARD rename 与回退

- **默认 32MiB，钳 16–64MiB，按 320B 对齐**；环帧首一次 WRITE_DISCARD rename（D3D11 运行时保活旧分配），帧内 NO_OVERWRITE 追加不回绕；满环/分配失败不前进偏移，整 run legacy 重放（`unit_20` 档案:81293,81365,81928,81929；源码 `ps2_dx11_gs_backend.cpp:2765-2796`）。
- 无细粒度 fence（i3-4170/HD4400 无高效 fence）；ring fence 用 `D3D11_QUERY_EVENT`，CreateQuery 失败降级为无 fence 逐帧 DISCARD；`mapNoOverwriteOnDynamicBufferSRV=0` 时保守 DISCARD-per-run 回退（源码 `:2785-2796`）。
- **D3D11 规范禁止对 DYNAMIC 缓冲调 UpdateSubresource**（静默丢数据/未定义）；RING 满环超限改 `Map(WRITE_DISCARD)` 重置 writeOffset=0，计 `ringMidFrameDiscard`，32MiB 环稳态应为 0（`unit_20` 档案:82383,82384）。
- `ringDiscardPending_` 清除时机：Map 前只复位 `ringWriteBytes_/ringFrameId_`，**Unmap 成功后才清 pending**；Map 失败保持 pending=true 下次重试 rename（`unit_20` 档案:82190,82191,82206,86744）。
- `RING_BYTES` 非法/0 回退 32MiB 默认（旧被 clamp 到 16MiB 下限）；合法值 clamp[16,64]MiB、320 对齐（`unit_20` 档案:86892,86970）。
- INST_SLOT 路径 identity VB 仅 512 项，环基址可达 10 万级会越界；RING run 强制 slotCb 基址（置 `g_instMode=0`，HLSL 走 iid+g_slotBase），run 结束恢复（`unit_20` 档案:81914,81915）。

### B6 DXBC 磁盘缓存 / shader cache

- 3 个 Ubershader（gs_draw_ps / gs_hw_ps_early / gs_hw_ps_discard）冷启 `D3DCompile(LEVEL3)` **1–2 分钟且零磁盘缓存**；`compileHlslCached` 以 FNV-1a 64 位哈希落盘 `%TEMP%\zhz3_dx11_cache\<name>_<hash>.dxbc`；`PS2X_DX11_SHADER_CACHE=0` 关闭；二次启动 <0.5s（`unit_01` zhz3_dx11.md:68-69）。
- **落点**：后端 shader 必须做磁盘缓存，否则老电脑每次启动 1–2 分钟黑等。

### B7 Present 回退、设备丢失锁存与有界重建

- 四态机 **Never / Ok / PermanentFail / TransientFail**；永久失败=FL/驱动拒绝/坏描述符；瞬态=device removed/窗口未就绪，有界重试上限 `kMaxInitRetries=10`，退避 `kRetryBackoffCalls=120` 个 present（60Hz 约 2 秒）。**旧 one-shot tried 闩锁会把瞬时失败钉死整进程且泄漏部分 swapchain，已废弃**（`unit_07` sec_4.2.txt:50-61,98-99,139-188；`unit_21` 档案:88277-88281）。
- 设备丢失判定含 **REMOVED / RESET / HUNG / DRIVER_INTERNAL_ERROR**（旧版漏判后两者）；运行时 device removed/reset 拆除并调度有界重建；永久失败→本进程回退 Vulkan；瞬态失败有界重试；D3D11 init 失败 `ps2x_dx11_present_rgba` 返回 0（源码 `ps2_dx11_present.cpp:106-205`）。
- **`PS2X_GS_PRESENT_FALLBACK`**（源码 `gs_cpu_backend.cpp:5555`、`ps2_vk_gs_backend.cpp:2049`）：首选帧近黑（≤256 非黑像素）时回退到另一 context 帧 / CPU 读回（FIX-BA）。
- **`PS2X_DX11_SKIP_VK=1`**（源码 `ps2_sdl_platform.cpp:134/308/1810/1851/2634/2647`）：跳过 Vulkan/lavapipe 初始化，设备有意缺席；present 无帧时丢弃并计数，`last_error` 落日志。

### B8 构建 / 浮点 / bit-exact 风险（老电脑 + 正确性）

- Runtime 用 **`/arch:AVX2` `/fp:fast`** 编译时，MSVC 把 `acc+a*b` 融成 FMA，与解释器差 1 ulp、**80 次启动后状态发散**；VU 文件加 `#pragma float_control(precise)` 分别舍入乘积与求和。GCC 侧 `-ffp-contract=off`、mul+add，VU 对象 FMA 52→0（`unit_04` RENDIMIENTO.md §Etapa 1；PS2_PROJECT_STATE.md session 20b/20c）。
- **AVX2 探针坑**：`avxEnabled` 只查 CPUID.1:ECX bit28(AVX1)，但 `pmaxsd` 是 VEX.128 仅 AVX2 存在；AVX1-only 机器（Sandy/Ivy）自动开启后 MADD 路径 **SIGILL**；须补 CPUID.7 EBX bit5 AVX2 检查（`unit_04` performance-audit-i3-4170.md §A8）。
- 被实测否决的实验：AVX2(x86-64-v3) 对 VU1 生成代码 **0% 收益**；`-O1` 训练 PGO 最终构建 **−9%**（45.0 vs 49.7 fps）；FSR1 锐化器 GPU 开销翻倍但 FPS 不变；`GOW_GS_FRAME_LATENCY=2` 在 GPU 饱和时 p95 32–35→51–74ms 恶化（`unit_02` gow-native-pc L907-917）。
- **落点**：本项目老电脑构建不要默认开 `/fp:fast` `/arch:AVX2`；VU/EE 数值路径必须可关闭 FMA 融合；AVX2 特性探测要双 CPUID（AVX1 + AVX2）。

### B9 日志税与探针开关

- 诊断开关全集（`unit_01` zhz3_dx11.md:171-254）：`PS2X_DX11_BATCH=0`、`BATCH_MAX` 默认 256、`STAT_EVERY=10`、`SKIP_EMPTY` 位掩码 1..15（bit0 sprite-outside / bit1 sprite-empty / bit2 tri-degenerate / bit3 tri-bbox-empty）、`DYNAMIC_RING`、`RUNBATCH`、`PERF_PROBE 0/1/2`（`NULL_PS=1` 为别名）、`FRAME_DIAG`、`PRIM_DIAG`、`COVERED_PX`、`INST_SLOT`、`HW_RT_SURVEY`、`SURVEY_EVERY=60`、`UPD_DIAG`、`UPD_EVERY=60`。
- **探针互斥坑**：`PS2X_PROBE_VU3D=1` 置 `s_vuAnyProbe=true` → `s_vu1FuncCfgOk=false` → 快引擎整条旁路；快引擎开着时记录事件环须用独立 `PS2X_VIF1_TRACE_RING=g_epRingAlways`，且该开关不得纳入 `s_vuAnyProbe` 判定（`unit_02` ApeEscape3 L566-577,L696-698）。
- 日志判读：suppressed 行仍以 `[stall:diag]` 开头，`grep -c` 不归零；探针/日志 daemon 随运行时**最后退出**（`unit_03` r16_critic_report.md:42-46,227-233；`unit_20` 档案:84918-84921）。

### B10 合批边界 / 每图元提交 / 跨 run 合并

- **HW 批次同态键**：fbp/fbw/fpsm/zbp/zpsm/scissor/zte/ztst/zmask/ate/atst/afail/abe/alphaKind/fge/colclamp/dthe/fbmsk/date/pabe/fba/tme/tex；任一变化先 flush 再开新批，否则整批回退 UAV（HW_R_MIXED_STATE）（`unit_20` 档案:81385,81395）。
- 实测：战斗窗 avgBatch=1.044、ovl≈97% 闭区间 bbox 重叠，几乎逐图元 `DrawInstanced(4,1)`；runs 1001/帧、serialFlush 133.5/帧(13.3%)，其余 **86.7%** 被 `processGIFPacket` 末尾 RAII `~RunFlush()` 打断；**PERSIST_RUN 是大头**（runs/帧 1001→150-250，upd 70→15ms/帧）（`unit_20` 档案:84224-84226,83176-83208；`unit_09`）。
- **RUNMERGE 实测零候选**：mergeableFlush/mergeablePrims/redundantBump/capFlush/geomSplit 全 0；每次状态 bump 至少一个活字段变化，首版无可直接落地的跨 run 合并收益（`unit_20` 档案:83875,83878,83882,84042）。

### B11 RD72 2D/3D 序列号拆环

- 源码 `rd_texture.cpp:87-100,1049,2242`：`g_serialRing3d[kRdRingSize]/g_serialRing2d[]` 按 serial 位 **0x80000000** 拆环；`g_fbFeedbackRing3d/2d` 反馈环；`rdRingSlot(ring3d,ring2d,serial)` 选择；`writeSerialRing` 写槽，反馈环 `store(serial)`。FEAT-RD28b 帧缓冲页范围在 `gs_frontend.cpp:1548-1712`。
- **落点**：RD 接管/快照路径要沿用 2D/3D 序列号拆环与反馈环，不能把 2D 序列号写进 3D 环（反之亦然）。

---

## C. 上游真源码可用说明（第 3 棒参考）

### C1 源码树与规模

- 路径：`dx11_work\ref\zhz3_src\ps2xRuntime\`，共 **179 文件**（78 `.cpp` / 90 `.h` / 11 `.inc`）。

### C2 关键文件（可直接核对常量 / 环境变量 / 线程 / 回退实现）

| 文件 | 字节 | 职责 / 可核对内容 |
|---|---|---|
| `include\runtime\gs\gs_backend.h` | — | **17 个纯虚方法**接口：Initialize/Reset/Submit/SubmitRun/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram/GetTransferSnapshot。 |
| `src\lib\gs\ps2_dx11_gs_backend.cpp` | 379,199（**8087 行**） | DX11 后端主体；常量 :179-190、环 :2765-2796、16-bit 半字原子 RMW :1374、探针/空 PS 分支、同态键、RUNBATCH/SKIP_EMPTY 分支。 |
| `src\lib\platform\ps2_dx11_present.cpp` | 32,982 | 交换链 Present、设备丢失四态机、有界重建、`FAIL_TEST` 钩子、interval。 |
| `src\lib\gs\gs_frontend.cpp` | 383,306 | 前端状态机、同态键、CLUT/传输/快照、RD 帧缓冲页 FEAT-RD28b、drawStateEqual/m_stateDirty。 |
| `src\lib\gs\gs_cpu_backend.cpp` | 256,608 | CPU 参考光栅、`PRESENT_FALLBACK` :5555、双源混合回退、CLUT 旋绕 doSwizzle。 |
| `src\lib\render\rd_texture.cpp` | 122,555 | RD 序列号环/反馈环、RD72 2D/3D 拆环、CLUT 5551→8888 旋绕。 |
| `src\lib\platform\ps2_sdl_platform.cpp` | 158,383 | `SKIP_VK`、设备缺席、present 丢弃计数、last_error 落日志。 |
| `src\lib\gs\ps2_gif_arbiter.cpp` / `ps2_gs_memory.cpp` | 27,051 / 90,442 | GIF 仲裁、VRAM 内存段判定与寄存器映射。 |
| 头 `gs_frontend.h` / `gs_cpu_backend.h` / `ps2_gif_arbiter.h` / `ps2_gs_memory.h` | — | 对应后端/前端/仲裁/内存的数据结构与接口声明。 |
| 另有 `ps2_vk_backend.cpp`、`ps2_vk_gs_backend.cpp`、`rd_fsr_vk.cpp`、`rd_gfx_vk.cpp`、`vk\ps2_vk_present_shader.inc` | — | Vulkan 后端 / FSR / 呈现 shader，作对照。 |

### C3 第 3 棒参考顺序与用法

1. 先读 `gs_backend.h` 接口，对齐 17 个虚方法在新后端内的职责；
2. 再读 `gs_frontend.cpp` 状态机 / 同态键 / 传输与快照屏障；
3. 然后 `ps2_dx11_gs_backend.cpp` 后端主体（常量、环、原子、探针、空 PS 分支）；
4. 最后 `present.cpp` 设备生命周期与回退。
- 本文件 B 节每条已标注源码行号或 unit/档案行号，核对时按号定位。

### C4 局限（必须遵守）

- 抽出源码**不含 CMake 构建脚本**：`/fp:fast`、`/arch:AVX2` 等配置在原仓库构建层，未在本树；B8 结论来自上游文档，不在源码内直接可见。
- 抽出源码是上游某快照，与本项目干净克隆 **HEAD a25c97a 不是同一代码基线**；接线时只作结构 / 常量 / 回退路径参照，**不可整段拷贝**。
- 本树未包含 VU1/EE 重编译器主体与前端 raylib 接线；那部分结论见初版纪要 §3、§5。

---

## D. 未确认项（不得写入下游结论）

- **D1** “逐图元 UAV draw 10.8µs”：原文未检索到，已用核验值 **9.78µs/draw**（`unit_13` round8 reply；`unit_09` dx11 账本）。
- **D2** 漏斗 ABE “拒 95%+”：核验口径是 **ABE 开启率 99.98%**（即 M1 准入漏斗因 ABE 几乎全拒），kind1 97.98%；“95%+”为概数，正式结论用 99.98% / 97.98%。
- **D3** CLUT/FB 反馈环与 DX11 后端 UAV 的逐槽一致性：源码环在 RD/前端层，DX11 后端是否逐槽同步未在分片结论中确认，落地前须回源码核对。
- **D4** 上游 RING 早期矩阵（r2/r3/r2b/r3b）启动即死 0xC000013A/0xC0000006，**已作废纠偏**，相关 upd/present 数字不得引用（`unit_20` 档案:86273-86377）。
