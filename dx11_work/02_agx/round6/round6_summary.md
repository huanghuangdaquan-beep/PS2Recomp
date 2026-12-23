# round6 回执汇总（agx 子代理2：向 C:\Users\nb\Desktop\agx 请教）

- 生成时间：2026-12-22；通道 webchannel；模型 Neon High（effort=max）；脚本 `_agx_live.ps1`。
- 硬约束已遵守：未改 ps2xRuntime 源码、未删任何已有文件/日志；新文件全部落在 `dx11_work/02_agx/round6/` 下；代码块抽取到 `code_qN/`。
- 完整性字段口径：`ok` 调用成功；`closed` 代码围栏闭合；`stage` 远端阶段 COMPLETED；`bodyIncomplete` 启发式截断；`trunc` 截断标记。
- 优先级：Q2 重发 → D11 重编慢 → D5 镜像增量 → D7 CPU 脏行读侧 → D6 Batcher V2 → D8/D9 → D10 → D12 → D13/D14；新增方向 Q11 VU、Q12 EE、Q13 架构。

## 回执状态总表

| 题号 | 对应 R6-Dx | conversationId | reply 路径 | 完整性字段 | 代码目录 |
|---|---|---|---|---|---|
| Q1 | R6-D1 边覆盖/拓扑/合批（已交子代理3） | c_03fdde57a07b6b2a | live/reply_01_01r.md | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 26219B | code_q1（round5 口径） |
| Q2 | R6-D2 非索引 CT32 镜像 + R6-D3 CT16/CT16S/Z32 swizzle | c_13d6846aea8df2a6 | live/reply_02_02r.md（首截断 reply_02.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 59355B | code_q2/ |
| Q3 | R6-D11 重新编译慢 / sccache 接入 | c_9594d48085e4692a | live/reply_03_03r.md（Helium 初版 reply_03_helium.md、Neon 截断 reply_03_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 13375B | code_q3/ |
| Q4 | R6-D5 镜像增量同步 | c_4731a6e527a30df9 | live/reply_04.md（Helium 初版 reply_04_helium.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 53353B | code_q4/ |
| Q5 | R6-D7 CPU 脏行读侧接线（Q6a） | c_106226de97045fc4 | live/reply_05_05r.md（截断 reply_05_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 58716B | code_q5/ |
| Q6 | R6-D6 Batcher V2 | c_a4a6a1cec7e9bbe3 | live/reply_06_06r.md（截断 reply_06_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 68468B | code_q6/ |
| Q7 | R6-D8 AVX2 内核 + R6-D9 UploadFrame 复核 | c_4899df9d970d21ff | live/reply_07_07r2.md（片段 reply_07_neon_partial.md、reply_07_07r.md 保留于 fragments/） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 30244B | code_q7/ |
| Q8 | R6-D10 glhw 五段 | c_4f7c233525e5dde1 | live/reply_08_08r.md（截断 reply_08_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 20211B | code_q8/ |
| Q9 | R6-D12 IsoDisc 光盘层 + config 桩表注册 | c_67173f0b2c1f9e16 | live/reply_09.md | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 74669B | code_q9/ |
| Q10 | R6-D13 环形上传安全论证 + R6-D14 fence/resolve 六触发点 | c_838c264010cb4e42 | live/reply_10.md | ok/closed/stage=True, **bodyIncomplete=True, trunc=True（启发式标记；章节齐全、围栏闭合，见下注）**, 67301B | code_q10/ |
| Q11 | 新增方向 A：VU 解析/翻译 bug 与性能 | c_dfba34bad5cb09e9 | live/reply_11_11r.md（分析段 reply_11_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 72618B | code_q11/ |
| Q12 | 新增方向 B：EE 调度/翻译/发射热路径性能 | c_dbf6c53e4bb6d114 | live/reply_12_12r.md（Neon 分析段 reply_12_neon_partial.md 保留） | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 23871B；**续段模型为 Helium，需人工复核** | code_q12/ |
| Q13 | 新增方向 C：架构级 recomp→原生执行方案 | c_a732618c57e56f06 | live/reply_13.md | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 29990B | code_q13/ |

> 注 Q10：`bodyIncomplete=True/trunc=True` 由脚本启发式判定（末段代码块后无收尾散文）；核对 `reply_10.md` 章节：D13 清单+补丁、D14 六触发点表、机制裁决、config、独立 resolve 模块、backend 落点补丁、必须同步/可异步区分、trace 开关均已输出，围栏 30 个闭合。落地前仍建议子代理3 通读末尾 `补丁 B` 各段是否完整。

---

## Q2 · R6-D2 非索引 CT32 镜像 / R6-D3 CT16/CT16S/Z32 swizzle

**核心裁决要点**
1. 非索引 CT32/CT24/CT16/CT16S：走 C++ `GSMem` 解 swizzle 上传为行优先 R8G8B8A8，采样侧改整数 `g_texTex.Load(int3(tc,0))` + 4-tap `ClampWrap`；开关 `PS2X_DX11_TEX_MIRROR_LAYOUT` 默认 0。
2. CT16/CT16S/Z32：HLSL 补 `AddrC16Swizzle`/`AddrC16SSwizzle`（64×64 页、16×8 块、掩码 0x3FFFFF）与 `AddrZ32Swizzle`（8×8 块、复用 C32 列表）；16 位按 32 位字内双半字 `shift=(byteAddr&2u)*8u`，与 `WriteVram16Atomic` 对称；开关 `PS2X_DX11_SWIZZLE_C16`、`PS2X_DX11_SWIZZLE_Z32` 默认 0，关时沿用 `AddrLinearBytes`。
3. 自检拆 `edgeDiff=cpuOnly+dxOnly`、`colorDiff=bothDiffColor`、`firstColorDiff`，补 CT16/CT16S/Z32 用例。
4. 准入：M1Uav 当前放行 CT16/CT16S 颜色目标，C16 开关关时仍走线性占位；Z32/Z24 被 B1 深度门控遮蔽。

**落点清单（给子代理3）**
- `shaders/gs_uav_common.hlsl`：`AddrC16Swizzle/AddrC16SSwizzle/AddrZ32Swizzle` + 半字读写辅助（code_q2/ps2xRuntime/.../shaders/）。
- `gs_dx11_backend.cpp`：CB 镜像标志、`DecodeNonIndexedTextureToRgba8`/`UploadDecodedNonIndexedTexture`（code_q2/patches/）。
- `gs_dx11_vram.cpp`：`ComputePixelOffset/ReadVram/WriteVram` 按新开关分派（code_q2/patches/vram_cpp_offset_read_write.cpp）。
- `gs_dx11_config.{h,cpp}`：三开关字段定义、env、默认 0、读取落点（code_q2/patches/）。
- 复核：`gs_dx11_vram.h` 镜像成员；CLUT 校验与 `InvalidateVramCache` 不回退。

## Q3 · R6-D11 重新编译慢 / sccache 接入

**核心裁决要点**
1. 三方案：**A 切 Ninja 生成器（推荐 #1，独立 build 目录重建缓存）**；**B VS 生成器 target 级 `COMPILE_LAUNCHER` 裁决不通**（VS/Xcode 忽略 launcher，不给伪可行片段）；**C VS 保留 + cl shim（次选 #2）**，shim 必须补 `cl.exe` token，`CLToolExe/CLToolPath` 指到 shim。
2. 增量重编：只 `--target ps2EntryRunner`；PCH 与 `/Zi`/`/FS` 对 sccache 不可缓存项的处理（迭代期可 `/Z7` 或关 PCH）；并行 `-j`（2C4T 取值）；Unity 批大小 32 对缓存粒度的影响；LTO/`/GL`/LTCG 迭代期可临时关。
3. 验收：`sccache --show-stats` Compile requests/executed/hits/misses/Non-cacheable 非零；单 TU touch 首编 miss、再触 hit；no-op/单 TU 重编+链接计时对照基线 restore1 10.29s / no-op 4.08s。
4. 回退：`PS2X_ENABLE_SCCACHE=OFF` 不挂 launcher；异常只 `--zero-stats` 清计数，不删缓存文件。

**落点清单**
- `ps2xRuntime/CMakeLists.txt`：`PS2X_ENABLE_SCCACHE`/`PS2X_ENABLE_LTO`/`PS2X_ENABLE_RUNNER_PCH`/`PS2X_ENABLE_RUNNER_UNITY_BUILD`/`PS2X_ENABLE_VS_SCCACHE_SHIM`/`PS2X_DISABLE_SCCACHE`；`PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE`（默认 32）；`CMAKE_MSVC_DEBUG_INFORMATION_FORMAT`（`/Z7` 兼容口径）。
- `cmake/ReleaseMode.cmake`：`PS2X_CPU_BASELINE`/`PS2X_AVX2` 进入 sccache 哈希键。
- 建议落盘 `dx11_work/03_impl/dev_build_ninja.ps1`（脚本草案，不改现有 03_impl 文件）；sccache env `SCCACHE_IDLE_TIMEOUT=3600`、`SCCACHE_BASEDIRS_GIT_ROOT`、`SCCACHE_DIR`。

## Q4 · R6-D5 镜像增量同步

**核心裁决要点**
1. 独立 `mirrorDirty_` + `mirrorNeedsFullSync_`，**不复用** `hostNewer_`/`gpuColor_`/`gpuZ_`（上传/回读即清，会漏拷误清）；`PushGpu` 与 GPU Draw（`NoteGpuWrites`）分别 OR 并入；`CopyTextureMirror()` 只清 `mirrorDirty_`。
2. 增量：连续脏页合并 `MirrorByteRange{startByte,endByte}`，`D3D11_BOX{startByte,0,0,endByte,1,1}` + `DstX=startByte` 走 `CopySubresourceRegion`；回退全量条件：开关关（默认 0）、`mirrorNeedsFullSync_`、`forceFull`、脏页占比 ≥75%、连续段 >32、段越界/非 4B 对齐/越 `alignedSize_`。
3. 物理页口径校正：256B=Block，Page=32 Block=8192B（512 页=4MiB）；`T8H/T4HL/T4HH` 几何 64×32。
4. 屏障：`mtx_` 保护下串行入队 immediate context；拷贝前 `UnbindUav()` 解绑 u0/t0/t1，确保 t1=texSrv_ 绑定前完成；与 Q1 双 staging 异步回读对 gpuBuf_ 均只读，不冲突。
5. 首帧/Reset/设备恢复强制全量；无非索引纹理图元批次跳过镜像并保留脏页。

**落点清单**
- `gs_dx11_vram.h/.cpp`：`mirrorDirty_`/`mirrorNeedsFullSync_`、`buildMirrorCopyRuns()`、`updateMirrorIncremental()`、全量 `CopyResource`；`CopyTextureMirror(bool forceFull=false)`。
- `gs_dx11_pages_estimate.h`（新）：`GetPsmPageGeometry/PageToPixelRect`，覆盖 CT32/CT24/Z32/Z24(64×32)、CT16/CT16S/Z16/Z16S(64×64)、T8(128×64)、T4(128×128)、T8H/T4HL/T4HH(64×32)。
- `gs_dx11_backend.cpp`：`NoteGpuWrites`/PushGpu 并入镜像脏集；`UnbindUav` 落点。
- 开关 `PS2X_DX11_INCREMENTAL_MIRROR` 默认 0。

## Q5 · R6-D7 CPU 脏行读侧接线（Q6a）

**核心裁决要点**
1. 簿记从 `thread_local snapshotBackend` 临时态提升为活后端持久成员 `m_dirtyPresent`；`InitializeNow/ResetNow→ResetUnlocked()` 置全失效并 `InvalidateAll()`；析构先 `SetAsync(false)` 排空 join，持 `m_mutex` 后安全析构。
2. 读侧经 `BeginPresentSlot(key, outRowsToDecode)` 取本次需解码行集，只拷/重绘脏行，未脏行保留上一帧 slot `rgba`；单像素脏与整行脏合并成最小 band `[y0,y1]`；dirtyPages 跨别名投影到行。
3. 清位改解码成功后 `CommitPresentSlot`，失败 `AbortPresentSlot` 回退全帧；`dualCrt!=0` 直接回退全帧。
4. 写侧漏标闭环：`UploadImage`/Local→Local 按矩形 `MarkFrameRowsDirty`，无法界定矩形 `InvalidateAll()`。
5. 隔行场：`interlaceMode==1` 回退全帧口径；双缓冲 FBP A/B、key 不匹配换槽首帧全量兜底。

**落点清单**
- `gs_cpu_dirty_present.h`：`BeginPresentSlot/CommitPresentSlot/AbortPresentSlot`、`ProjectDirtyPagesToRows`、`ComputeDirtyBand`（code_q5/ps2xRuntime/.../）。
- `gs_cpu_backend.{h,cpp}`：`m_dirtyPresentEnabled/m_dirtyPresentReadEnabled/m_dirtyPresent`、`ResetUnlocked/CaptureFrameNow`、`BindSnapshotMemoryView/SnapshotVramAndTakeDirtyNow`；4 处写侧落点（code_q5/patches/）。
- 开关 `PS2X_CPU_DIRTY_PRESENT`（写侧簿记，默认 0）、`PS2X_CPU_DIRTY_PRESENT_READ`（读侧，默认 0；读侧开启要求簿记开启）；pixel_match 自检通过前不翻默认 1。

## Q6 · R6-D6 Batcher V2

**核心裁决要点**
1. 先建对齐布局：48B `GSDx11BatchVertexV2`（对齐 16B，映射 40B `GsHwVertex`/56B `VsInputCpu`）、80B `GSDx11BatchCbV2`（b0）+ 64B `GSDx11TexSampleCbV2`（b1）；SRV/UAV 槽位与现状 t0=CLUT/t1=Tex/t2=IdxTex 隔离，避免 R2-34 冲突；FL11_1/HD4400 布局不满足时退回 56B/416B 判据。
2. BatchKey 全列：fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子 ta0/ta1/aem/tex 配置 tbp0/tbw/psm/tw/th/tcc/tfx/**clutSlot/drawClutEpoch**；缺字段保守拆批；杜绝跨 CLUT 误合批。
3. 提交路径：STRIP/FAN/SPRITE→LIST 展开；独立三角 VB `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`（StartInstanceLocation）；冲突拆批兜底。
4. 既有修复必须保留：R6-1 单位换算、Q1 设备丢失、Q2 CLUT 校验/`InvalidateVramCache`、`nullSrvs[4]={}` 栈越界、`tbw<2` 页宽对齐。
5. FL11_1 实例化可用性核对；不支持回退非实例化路径；HD4400 无 TDR/DeviceLost，WARP+HD4400 双端退出码 0。

**落点清单**
- 新 `gs_dx11_batcher.h/.cpp`：BatchKey 位打包/哈希/相等、batcher 对象、VB/IB/CB、实例化静态 IB、`FlushBatcherV2Locked()`。
- `shaders/gs_v2_common.hlsl`、`gs_v2_vs.hlsl`、`gs_v2_ps.hlsl`：V2 输入布局/CB/槽位。
- `gs_dx11_backend.{h,cpp}`：batcher 挂载、`GSDx11Shaders::InitializeV2()`、分派点。
- 开关 `useBatcherV2`/`useBatcherV2SpriteIb`/`useBatcherV2UavInst`（env 名见 reply_06_06r.md），默认 0；关时走旧提交路径，旧行为零改动。

## Q7 · R6-D8 AVX2 内核 + R6-D9 UploadFrame 复核

**核心裁决要点**
1. AVX2 独立 TU `gs_cpu_opt_avx2.cpp`：仅该文件 per-file `/arch:AVX2`（MSVC）/`-mavx2`（GCC/Clang），其余 TU 维持 x86-64-v2；**禁止** `-march=native`/全局 `/arch:AVX2`；运行时 `ProbeCpuAvx2Support()` + 开关函数指针分派，未命中/未探测走标量不 SIGILL。
2. CLIP 位、vi/q/r 状态不在 AVX2 内更新；AVX2 不堆 256-bit 到 VU 路径；Fast VU 近似边界保留。
3. D9：`smode2_bq` 偏移复核（0x40 疑似 SYNCH1，SMODE2 字段 INT/FFMD/DPMODE/宽高）；窄宽帧行 pitch/清零边界、scratch/uploadBuffer 不足、非满高、alpha；latch 帧与显示源 FBP 双缓冲交替场防错帧。
4. A/B：固定工作集预热后 steady_clock/QPC 采中位数/P95，标量 vs AVX2 对照，不预设加速比。

**落点清单**
- 新 `gs_cpu_opt_avx2.cpp`（片段见 code_q7/fragments/，需与 07r2 分派补丁合并复核）：`FillCt32Span32Avx2`、`BlendLinearRgba8Span32Avx2`。
- `gs_cpu_backend.{h,cpp}`：`FillCt32Span32Fn/BlendLinearRgba8Span32Fn` 别名与成员、分派点、越界保护（code_q7/patches/）。
- 新 `gs_present_upload_helper.h`；`ps2_runtime.cpp` UploadFrame 最小修复补丁（SMODE2 偏移、窄宽清零、latch 帧源切换）。
- 开关：`PS2X_CPU_AVX2`（总闸，既有，默认 1，设 0 强制关）、`PS2X_CPU_AVX2_KERNEL`（新内核，默认 0）；诊断 `PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；正确性修正本身不设关。

## Q8 · R6-D10 glhw 五段

**核心裁决要点**
1. 段 a FBO 深度/host Z：深度脏页与颜色分开；槽复用/换帧前 Z 回读；状态切换/回读/Present/设备丢失附件解绑顺序；整数 Z 归一化/反深度未完成前 GEQUAL/GREATER/NEVER 维持拒绝。开关 `PS2X_GL_FBO_DEPTH` 默认 0。
2. 段 b 纹理增量上传：脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效。开关 `PS2X_GL_TEX_INCREMENTAL` 默认 0。
3. 段 c 非阻塞 PBO 双槽：`glFenceSync`+`GetSynciv` 非阻塞；首帧/槽未就绪回退 CPU 不读空；阻塞/回放比对强制 `glWaitSync`；fence 清理/设备丢失粘性。开关 `PS2X_GL_PBO_NONBLOCKING` 默认 0。
4. 段 d 隐藏 HGLRC+互斥：复用离屏上下文，绑/释放加锁，替代每帧 MakeCurrent；保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；EE/GS/Vif1Worker 锁顺序防持锁 join。开关 `PS2X_GL_HIDDEN_RC` 默认 0。
5. 段 e GPU ABE：`(A,B,C,D)→GL` 支持表；`fix>0x80` 严格回退不静默截断；单源污染 FBO Alpha，可选双源 `o_blendAlpha`（HD4400/GL4.3 支持，需 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS>=1`）；tcc=0 顶点 Alpha / tcc=1 纹理 Alpha + `0x80==1.0`；必须回退 CPU 组合（C=1 Ad、fix>0x80、双倍项、PABE/FBA）。开关 `PS2X_GL_GPU_ABE`、`PS2X_GL_DUAL_SRC_BLEND`、`PS2X_GL_ABE_FORCE_CPU`、`PS2X_GL_FORCE_GL33` 默认 0。

**落点清单**
- `gs_gl_config.{h,cpp}`：五段开关字段/env/默认 0/读取落点。
- `gs_gl_state.{h,cpp}`：`EvaluateGlBatch/MapGsAlphaBlend` 混合映射、双源错配降级。
- `gs_gl_device.{h,cpp}`：离屏上下文绑定守卫/隐藏窗口/DC-RC 释放。
- `gs_gl_hw_backend.cpp`：双 PBO + fence、增量上传、FBO 深度附件。
- 段间依赖与落地顺序见 reply_08_08r.md 总览；每段最小验收用例/回退判据/风险已附。

## Q9 · R6-D12 IsoDisc 光盘层 + config 桩表注册

**核心裁决要点**
1. 阻断根因两层正交：函数地址表层缺口（Dispatcher 仅数值 syscall；未静态链接重编译函数表时表槽为空，缺外部 config 桩表注册通道，命中 missing-target）+ 光盘镜像读取层缺口（CD.cpp 仅 loose 目录索引/伪 LBN，无 ISO9660 解析与真实扇区读）。
2. 新独立 `IsoDisc` 只读层：ISO9660 根目录/路径解析、LBN/扇区大小、文件大小、扇区读到 RDRAM；与 `CdDebugSnapshot`（cdRoot/cdImage/leafIndexRoot/loosePathIndex）衔接；镜像来源（单 ISO 或 loose）选择；失败/未挂载回退现状桩。
3. config 桩表：零依赖 TOML 子集解析器 + `ConfigStubRegistry`，挂 `loadELF()` 后、`run()` 前；桩名→地址/实现/参数口径；表缺失条目兜底对照。
4. 探针：分支目标查表命中/未命中、CD 命令参数/返回、扇区读 LBN/长度/错误码；开关默认关。
5. 验收：挂载镜像→TOC/目录搜索命中→读首文件扇区→RDRAM 校验；桩表解析后 missing-target 计数变化；排查顺序 ELF 加载→函数表→CD 初始化→首帧。

**落点清单**
- 新 `Kernel/Stubs/iso_disc.{h,cpp}`：ISO9660 解析/扇区读。
- 新 `Kernel/Stubs/config_stub_registry.{h,cpp}`：桩表注册/查表。
- 新 `Kernel/Stubs/runtime_probes.{h,cpp}`：missing-target/CD 探针。
- `CD.cpp`/`ps2_runtime.cpp`：底层桥接与启动期挂接（code_q9/patches/）。
- 新 `tests/iso_stub_smoke_test.cpp`；开关 `PS2X_ISO_PATH`、`PS2X_STUB_CONFIG`（别名 `PS2X_VM_CONFIG_PATH`）、`PS2X_STUB_PROBE`、`PS2X_CD_PROBE`、`PS2X_CD_ASYNC_MODE`、`PS2X_CD_INVOKE_CB`，默认 0/未设。

## Q10 · R6-D13 环形上传安全论证 + R6-D14 fence/resolve 六触发点

**核心裁决要点**
1. D13 现状**不可跨帧复用**，保守裁决 `enableRingReuse=false`；未接入基于 `ID3D11Query(EVENT)` 的分段租约围栏前，绝不跨帧持有切片、绝不取消回绕 `DISCARD`。现状 5 处缺口：容量 clamp/`kPrimBytes=320B` 校验缺失；StructuredBuffer 未校验 `allocOffset%elementStride_==0`；Map `DEVICE_REMOVED/RESET` 未 `MarkLost`；`BindAndDrawBatch` Alloc 后才校验 `isIndexed` 泄漏 `mapped_`；`MaybeLogStats` 缺 wrap/discard/mapFail 计数。
2. D14：Q1 双 staging + 双 EVENT 已闭环 UAV(gpuBuf_)→host；**HW_RT(RTV/DSV)→staging→host resolve 在六触发点全部缺失**，严禁从 `hostNewer_` 反推 RTV 脏页。六触发点：BeginTransfer / UploadImage / pushGpu / pullGpu / Present / FBP 切换；UAV 回退分支 `Resolve(sync)→显式 PushGpu()→BindGpuUavState()`；FBP 切换显式 pushGpu（替代脆弱 texOverlap 兜底）。
3. resolve 优先 `CopySubresourceRegion` 仅拷脏包围盒（≥75% 或全屏清屏回退整张 `CopyResource`）；必须同步点=所有 CPU 立即读写 hostVram_ 或交接所有权点；可异步仅 Present（`asyncPull && !enableCompare`）双槽轮换。
4. 诊断 `PS2X_DX11_RESOLVE_TRACE=0` 仅日志；**同步/resolve 纪律本身不设关**，强制生效。

**落点清单**
- 新 `gs_dx11_hwrt_resolve.{h,cpp}`：RTV/DSV resolve、脏包围盒、在途槽剔除、trace 探针。
- `gs_dx11_ring.{h,cpp}`：容量 clamp、对齐校验、设备丢失粘性、诊断字段。
- `gs_dx11_vram.{h,cpp}`：`DiscardInFlightPages` 防旧 UAV 槽倒灌。
- `gs_dx11_backend.cpp`：六触发点统一收口、FBP 切换 pushGpu、UAV 回退纪律、`BindAndDrawBatch` 锁泄漏修复、`MaybeLogStats` 计数。
- 开关 `PS2X_DX11_RING_BYTES`（环形容量）、`PS2X_DX11_RESOLVE_TRACE`（默认 0）。

## Q11 · 新增方向 A：VU 解析/翻译 bug 与性能

**核心裁决要点**
1. 排查面：upper/lower 微指令解码、操作数、寄存器/延迟槽、MAC/PE/Status 旗标、分支回绕、MADD/特殊指令；VU0/VU1 上下校分离；VIF→VU 打包/解包、DMAC 启动/同步接口。
2. 延迟槽/标志位流水语义近似边界；列出必须回退精确路径情形。
3. 优化：O1 懒解码+引用返回+预计算字段（`viWriteReg`/`lowerEffectiveVfLanes`）；O2 活跃管线位掩码 `countr_zero` 遍历去重提交；O3 `viRead/viWrite` 位扫描；O4 Fast FMAC（SSE2 128-bit，FTZ+0/负号提取，跳 long double 重算；CLIP/旗标不经向量化写状态；Inf/NaN/非 SSE2 回退标量）；O5 数据布局 16B 对齐+热区聚集+消除每周期 80B 按值拷贝。
4. 风险：sticky O/U 位中间乘积溢出、float 1 ULP 舍入偏差；默认关，强制回退精确路径开关。

**落点清单**
- `ps2_vu1.h`：状态/成员对齐与声明（code_q11/ps2xRuntime/.../）。
- `ps2_vu1_core.cpp`：O1/O2/O3/O5 函数级替换补丁（code_q11/patches/）。
- `vu_translator.cpp`：Recomp 侧实锤正确性修复（code_q11/patches/）。
- 开关 `PS2X_VU1_OPT_SCHED`、`PS2X_VU1_FAST_FMAC`、`PS2X_VU1_HAS_SSE2`、`PS2X_VU1_NATIVE`、`PS2X_VU1_FORCE_FALLBACK_REPLAY`，默认 0/未设；保留精确解释器回退。

## Q12 · 新增方向 B：EE 调度/翻译/发射热路径性能

**核心裁决要点**
1. 调度热路径：指令/函数分发循环、上下文保存恢复、syscall/中断/异常检查、线程切换、定时器唤醒；可缓存/惰性处理项。
2. 翻译/发射：字段提取/常量构造/寄存器分配/调试校验重复；函数表 miss 回填/重翻译判定；分支延迟槽、链接寄存器、寄存器绕道、溢出恢复的性能与正确性隐患。
3. 优化与回退：新优化 env/配置默认 0；优化前后指令/函数级耗时采样；寄存器/标志/异常路径一致性对照；回退解释器/未优化翻译判据。

**落点清单**
- `ee_scheduler.h`、`EeScheduler.cpp`：分发循环/上下文/中断检查补丁（code_q12/ps2xRuntime/.../）。
- `special_translator.cpp`、`mmi_translator.cpp`、`fpu_translator.cpp`、`cop0_translator.cpp`、`function_table_emitter.cpp`：翻译/发射补丁（code_q12/ps2xRuntime/ps2xRecomp/.../）。
- **复核提示**：`cop0_translator.cpp`、`function_table_emitter.cpp` 两段来自 Helium 续段，落地前需对照 Neon 分析段（reply_12_neon_partial.md）复核正确性；开关名/读取落点以 reply_12_12r.md ③ 节为准。

## Q13 · 新增方向 C：架构级 recomp→原生执行方案

**核心裁决要点**
1. 现状诊断：解释器循环、状态读写、调度/中断检查、翻译发射层、helper/桩调用开销分布；差距清单（函数边界、跨函数/跳转回填、状态原生布局、寄存器映射、异常/异步插入点、自修改代码、库/系统调用边界）。
2. 分阶段路线：阶段 0 基线存档（热路径计时 + missing-target/未翻译函数清单，不改行为）；阶段 1 函数边界与静态函数表闭环；阶段 2 EE 状态原生映射（guest GPR/CP0/FPU/累加器/标志位落原生结构，去每指令 helper 读写）；阶段 3 热路径函数级原生编译；阶段 4 VU 子系统原生映射/编译；阶段 5 异步/中断/异常/自修改/系统调用原生插入点与回退兜底。
3. 每阶段：最小可验证增量、前置依赖、i3-4170/HD4400 收益与风险；新编译路径开关默认关，旧解释/模拟路径零改动。
4. 风险：翻译正确性、时序/中断语义、自修改代码、未识别函数、跨模块调用；检测与回退判据已列。

**落点清单**
- 新 `include/runtime/recomp_native_abi.h`：原生状态/上下文/发射接口结构草案。
- 新 `ps2xRecomp/include/ps2recomp/recomp_pipeline_config.h`：流水线分级/配置草案。
- 补丁：阶段 1 未实现指令软回退解释器；阶段 2 消除 `FAST_WRITE` 热路径无条件 trace 与 128-bit 拆 lane 开销（code_q13/patches/）。
- 开关族：`PS2X_RECOMP_EMIT_TIER`/`PS2X_RECOMP_NATIVE_STATE`/`PS2X_RECOMP_NATIVE_VU`/`PS2X_RECOMP_FAST_DISPATCH`/`PS2X_RECOMP_CLOSED_LOOP`/`PS2X_RECOMP_AUTO_DISCOVER_FUNCS`/`PS2X_RECOMP_SAFEPOINTS`/`PS2X_RECOMP_SLICE_CYCLES`/`PS2X_RECOMP_SHADOW_DIFF`/`PS2X_RECOMP_PROFILE`/`PS2X_RECOMP_FAST_VU`/`PS2X_RECOMP_ALLOW_AVX2`/`PS2X_EMIT_DISABLE_TRACE`/`PS2X_EMIT_FALLBACK_UNHANDLED`，默认 0/未设。

---

## 给子代理3 的优先合入顺序建议

1. **先正确性底座（低风险、独立）**：Q7 D9 UploadFrame 复核（SMODE2 偏移/窄宽清零/latch 帧源）→ Q10 D14 resolve 六触发点（HW_RT 读回闭环）→ Q4 D5 镜像增量（独立脏页集，默认关）。
2. **DX11 图形正确性**：Q2 CT32 镜像布局 + CT16/Z32 swizzle → Q6 Batcher V2（待 R6-D1/D2 覆盖与颜色达标后再开）。
3. **CPU 后端**：Q5 脏行读侧（写侧漏标 R6-6 闭环先行）→ Q7 D8 AVX2 内核（探针+默认关，A/B 对照后再翻默认）。
4. **GL 后端**：Q8 五段按 a→d→e 顺序，每段独立开关验收。
5. **启动/架构**：Q9 IsoDisc + 桩表（解 missing-target 阻断）→ Q12 EE 热路径 → Q13 分阶段 recomp 路线（阶段 0 基线先行）。
6. 工具链：Q3 sccache/Ninja 接入与增量构建口径，独立于运行时补丁，可最先落地以缩短后续编译迭代。

## 未完成 / 需注意

- 无完全失败的题目；Q10 启发式截断标记需人工通读末尾补丁；Q12 续段为 Helium 需复核；Q7 AVX2 TU 为跨片段拼接，落地前需合并复核。
- 所有新开关默认 0/未设；未发现对游戏名/特定 VRAM 地址/特定图元序列的特化。
- 保留文件：各题首次截断/Helium 初版 reply 与 result 均在 `live/`，未删除。
