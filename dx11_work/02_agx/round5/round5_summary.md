# round5 总结（agx Neon High，7 问取码）

- 范围：HEAD=`dd71039`，分支 `feat/dx11-gs-backend`；目标硬件 i3-4170 + HD4400（DDR3-1333 UMA ≈20.8GB/s，无独显）；通用无游戏特化。
- 模型核对：7 问全部 `Neon (pro)` 配置 + 实际 `Neon High`，无 Hydrogen/Flash-Lite/flash_lite；会话坐标见 `conversation.md`。
- 红线遵守：未改 `ps2xRuntime/` 源码、未覆盖 round3/round4/round5 既有回执、未删文件、未 git commit。
- 代码抽取：`code/` 树 + `code/manifest_extract.txt`；Q4 定稿与 Q5 补丁以内联代码块落盘（无独立 FILE 文件）。

## 逐问裁决要点

### Q1 DX11 staging + QUERY_EVENT 异步回读（c_251b0d722198a7f9）
- **唯一可非阻塞路径**：`Present`，且 `asyncPull=1 && !enableCompare`；双 staging + 双 `ID3D11Query(EVENT)` 槽轮换；提交后必须显式 `Flush()`（DONOTWAIT 不隐式刷命令缓冲）；`WAS_STILL_DRAWING` 视为未就绪保槽下帧再探，不算设备丢失。
- **必须同步收割**：`Sync(Finish/LocalToHost/Presentation/DebugReadback)`、`ReadVram`、`WriteVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`BeginTransfer(dir=1|2)`、`LoadClut`、`ClearFramebuffer`、`Submit` 拒绝回退、回放比对路径。
- 跨帧防旧槽覆写：异步提交即刻清本次入队脏页、槽带单调 seq 按序收割；`PushGpu/WriteVram` 改主机侧新页时同步清 inFlight 槽页位；失败粘性 `MarkLost` + `OnDeviceLost`，零 COM 泄漏。
- 新开关 `PS2X_DX11_ASYNC_PULL` 默认 0（旧同步路径不变）。
- 抽取：`code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.{h,cpp}`；backend.cpp 函数级落点在 reply_01.md（Submit/LoadClut/BeginTransfer/Sync/Present/ClearFramebuffer/Consume/Read/Write/Snapshot）。

### Q2 DX11 CLUT 采样打通（c_399d0cc15672fa19；首段截断，续问补齐）
- **槽宽 512×1 `R32_UINT`**（非 256）：CT16/CT16S 下 512 项，T4 `(idx&0xF)+csa*16` 上界 511，T8 在 csa≥16 可访后半区；现有 `idx&=0xFF` 会回绕错位。格式禁 UNORM 浮点往返。
- 资源：`Texture2D(512, clutSlots, R32_UINT)`（t0）+ 索引纹理缓存 `Texture2D(texW,texH,R8_UINT)`（t2）；索引纹理由 C++ 经 GSMem 解 swizzle 上传，HLSL 不重复发明 T4/T8/T8H/T4HL/T4HH 寻址。
- 6 处失败点：HLSL 半字节/高位通道、256..511 截断、TEXA(ta0/ta1/aem) 未展开；C++ 签名补 `cbw/cov/clutSlot/clutEpoch`、shadow CLUT + CLD 语义、`nullSrv` NumViews=4 栈越界（改 `nullSrvs[4]={}`）。
- 位口径：CSM1 256 色块内交换 bit3/bit4；CSM2 读 `(cou*16+i, cov)` 步长 cbw；新开关 `PS2X_DX11_CLUT_CSM2` 默认 0；资源失败仅粘性关 CLUT 路径，不整卡 OnDeviceLost。
- 抽取：`gs_dx11_clut_state.{h,cpp}`、`shaders/gs_uav_ps.hlsl`、`gs_uav_common.hlsl`、`tests/smoke/gs_dx11_clut_smoke.cpp`。

### Q3 DX11 纹理镜像增量拷贝（c_68c2c4b5fe916c5b；首段截断，续问补齐）
- gpuBuf/texBuf 均为 4MiB 1D StructuredBuffer；增量走连续脏页合并 `CopySubresourceRegion`（BOX 按字节，`DstX=startByte`），与 PushGpu/pullGpuInternal 口径一致、拷贝期 PSM 无关；另补 PSM 页↔像素几何换算函数。
- **独立 `mirrorDirty_` + `mirrorNeedsFullSync_`**：不复用 hostNewer/gpuColor（前者上传后即清、后者回拷后即清，会漏拷/误清）；首帧/Reset/设备恢复强制全量；GPU Draw、PushGpu 分别 OR 并入。
- 回退全量条件：开关关、需全量标记、脏页占比 ≥75%、连续段 >32、区间越界/未按 4B 对齐；PSM 切换不强制全量（字节等价）；无纹理图元时保留脏页给下一次。
- 开关 `PS2X_DX11_INCREMENTAL_MIRROR` 默认 0；带宽账：整块 4MiB/帧 vs 典型脏页占比（HD4400/UMA 口径见 reply_03_03r.md）。
- 抽取：`gs_dx11_vram.{h,cpp}`（.r03 碰撞副本）。

### Q4 DX11 batcher V2 合入对照（定稿 c_a86f339ff524c956；废稿 c_809d68a6 保留 reply_04a.md）
- **V2 不可原样合入**，6 处硬冲突：
  1. VB 48B / CB 80B 与现有着色器 56B `VsInputCpu` + 416B `GsDrawCbCpu` 失配（InputLayout 错位/全黑/崩溃）；
  2. 文件截断缺符号（`staticUavQuadIb_`、`SampleGsTexture`），tex_state 引用仓库不存在的 `PixelStorageTraits/PageTableC32/GSDx11PageMask`、`BlendMapping::kind`；
  3. BatchKey 漏 `clutSlot`、用 `clutMemoEpoch_` 代 `drawClutEpoch`，违反禁跨 CLUT 合批；V2 Submit 补丁丢 R6-1 单位换算、Q1 设备丢失、Q2 CLUT 校验与 `InvalidateVramCache`；
  4. `nullSrv` 单指针 + NumViews=4 栈越界；
  5. HLSL `tbw<2` 寻址未对齐 `pagesPerRow=max(1,...)`，tbw=1 时 T8/T4 跨页行回绕覆写第 0 页；
  6. 槽位冲突：现状 t0=CLUT/t1=Tex/t2=IdxTex，V2 tex_sample 用 t0=vramRead/t1=CLUT/b1=TexSampleCB，须着色器层隔离。
- 处置：`gs_dx11_batcher.{h,cpp}` 修复后直接新增（合并两文件、清截断日志/Markdown、补 IB 创建销毁）；`gs_dx11_tex_state.{h,cpp}` 弃用整文件，按函数吸收（脏页区段镜像同步进 vram、TexSampleCB 构建进 batcher/小头）；config 追加 `useBatcherV2/useBatcherV2SpriteIb/useBatcherV2UavInst`；backend 共存 `batcherV2_`，开关=0 旧 `FlushPending` 零改动；前置需新建对齐 48B/80B 的 v2 VS/PS，或退回复用现状 56B/416B 布局。
- UAV 软路径：STRIP/FAN/SPRITE→LIST 展开；独立三角 VB `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`；冲突拆批用 tile 位图或现状全对 bbox（见 reply_04_04b.md §3/§5）。

### Q5 glhw 五项（c_ff4ece6494ecc750）
- **a) FBO 深度附件与 host Z**：深度脏页与颜色页集分开追踪；槽复用/换帧前把 Z 回读 host；深度测试/附件在状态切换、回读、Present、设备丢失路径按序解绑；未完成整数 Z 归一化/反深度前，GEQUAL/GREATER/NEVER 维持拒绝。
- **b) 纹理增量上传**：脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效；页集来源/清位不破坏现有非索引镜像路径。
- **c) 非阻塞 PBO 双槽流水**：`glFenceSync` + `GetSynciv` 非阻塞探测；首帧/槽未就绪回退 CPU 不读空；阻塞与回放比对路径强制同步（`glWaitSync`）；fence 清理/设备丢失粘性；`pboNonBlocking` 口径。
- **d) 隐藏窗口 HGLRC + 互斥**：保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；上下文属性与 device 初始化对齐。
- **e) ABE 走 GPU**：现状已部分支持（5 种组合映射 + tcc=0 顶点 Alpha / tcc=1 纹理 Alpha + `0x80==1.0`）；3 处缺陷：`fix>0x80` 静默截断（须 Unsupported 回退）、单源混合污染 FBO Alpha（可选双源 `o_blendAlpha` 根治）、可精确硬件化组合覆盖不足；给出完整 `(A,B,C,D)→GL eq/src/dst` 支持表与回退表（C=1 Ad、fix>0x80、双倍项、PABE/FBA 回退）。
- 公共 config 增补（`gs_gl_config.h`）：`replayCompareMode/enableIncrementalTexUpload/strictOwnerThread/forceGl33Context/enableGpuAlphaBlend/enableDualSourceBlend` 等，默认口径保守（见 reply_05.md §公共配置）。

### Q6 CPU 三项（c_5af0cd49cff36b32）
- **a) 脏行簿记跨帧保留**：簿记移持久状态（活后端成员/独立持久对象），`PresentFromLocalMemory` 只读簿记做行级解码，不随 snapshotBackend 重建清空；`PS2X_CPU_DIRTY_PRESENT=0` 旧全帧解码路径不变；pixel_match 自检通过后再改默认 1；给 i3-4170 帧解码行数/耗时采样对照口径。
- **b) AVX2 独立编译单元**：新增 `gs_cpu_opt_avx2.cpp`，CMake 仅对该文件 `/arch:AVX2`（GCC/Clang `-mavx2`），其余文件不加；运行时 `ProbeCpuAvx2Support()`（OSXSAVE+AVX+XCR0 0x6+CPUID.7 EBX bit5）分派，未命中标量回退；`PS2X_CPU_AVX2=0` 强制关；禁全局 `-march=native`/全局 `/arch:AVX2`；含 CMake 片段与函数指针分派。
- **c) UploadFrame 残影回归**：列 4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 尺寸不足、alpha 通道）；给 `ps2_runtime.cpp:535-590` 最小修复片段与离线 smoke harness 设计。
- 抽取：`gs_cpu_dirty_present.h`、`gs_cpu_opt_avx2.cpp`；ps2_runtime.cpp 补丁片段在 reply_06.md §c。

### Q7 DX11 渲染级逐像素自检 / 回放设计（c_161f7b1c197bfe80）
- 双独立 4MiB vram，同一 batch/request 分别喂 `GSCpuBackend` / `GSDx11Backend`：`Initialize→Submit→LoadClut→Flush→Sync(Finish)→Present`；记录 Accepted/Fallback/Reject；帧矩形按 PSM 经 GSMem 读回逐像素比对，输出 diff/总数/首差异；拒绝回退用例标 FALLBACK，不计入 GPU 一致率。
- 用例矩阵：A 纯色三角 CT32；B CT32 纹理；C T8+CLUT；D ABE（顶点/纹理 alpha）；E xyoffset 非零（当前回退 CPU，标注）；F Z 写/测（Z32 Always，未解锁项如实标注）。
- **默认翻 1 门槛（分开关独立验收，不捆绑）**：
  - `PS2X_DX11_SAME_STATE_BATCH`：A/A2/B/F1 全 GPU_PASS、准入率 100%（fallback=0）；`compareTolerance=0` 逐像素 100.000%（diff=0）、snapMismatch=0；`--frames 30` 连续多 bbox 同态批无回退、无跨 CLUT 误合批；preciseDirtyPages 1/0 两次结果一致；WARP + HD4400 双端退出码 0、无 TDR/DeviceLost。
  - `PS2X_DX11_HW_BLEND`：D1/D2 全 GPU_PASS；2 的幂次 alpha 100.000%；非 2 的幂次仅允许 UNORM8 舍入 vs PS2 `>>7` 定点差 ≤1 LSB 且差异占比 <0.1%，超 1 LSB 像素必须为 0；不支持因子/PABE/FBA 保持 FALLBACK 且 fallbackDiff=0；在合批开关 0/1 下分别通过。
- 抽取：`smoke/dx11_compare_selfcheck.cpp`（36953B，完整 harness）+ 构建脚本口径 + env 清单（reply_07.md §构建/§风险）。

## 未验证风险 / 后置（交 round7 送审核对）

- Q1–Q3、Q5–Q7 补丁均未编译/真机验证；所有 GPU 路径默认关或回退 CPU，旧行为不变。
- Q2 CLUT 16bit、CSM2 双通道、T4 半字节对齐、FMV 调色板切换时序未验；Q4 V2 shader 布局未新建；Q6 CPU 脏行复用解码切换、AVX2 span 填充未接栅格热路径。
- 准入仍拒绝：非三角拓扑、索引纹理（未解锁）、CSM2、深度测试/非 Always、xyoffset 非零、DATE/ATE/AFAIL/PABE/FBA/FBMSK/SCANMSK。
- 待第 3 棒 round5 提交 + `round5_report.md` 后，按主控指令做 round7 送审（回执落 `03_impl/agx_review/round7_reply.md`）。

## 过程备注

- Q1/Q2 首段 prompt 中 `r4code/...` 参考补丁因路径解析 bug 显示 `[MISSING FILE]`（Q3 无该引用）；对应裁决基于现状仓库源码给出。Q4 定稿起路径已修正，round4 抽取补丁正常贴入。
- 本轮 `ps2xRuntime/` 下的 Modified/Untracked 文件为第 3 棒并行实现产物，本 agent 未修改运行时源码。
