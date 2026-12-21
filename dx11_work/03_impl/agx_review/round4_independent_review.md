# round4 独立代码审查报告（commit 2b2814b）

- 审查方式：**只读**。未修改任何源码、未 git commit、未删除/清空/覆盖任何既有文件；仅读取 `git diff ad1f68c..2b2814b` 与当前工作区源码。
- 审查对象：`ps2xRuntime/` 19 个变更文件（+1935/−42），覆盖 DX11 后端、新增 GL 后端、GS 前端接线、VIF1 解释器、`UploadFrame` 上传优化、CMake。
- 对照基准：`dx11_work/01_experience/round2_incremental_digest.md` §9 共 24 条验收 checklist（下文逐条核对）。
- 审查时间：2026-12-21。agx 通道本轮仍返回 1060，本报告全部结论来自本地源码逐行核对；未真机出帧验证的条目均标注"待实测"。
- 严重级定义：**P0** 默认路径下可导致错画面/丢图元/崩溃；**P1** 功能缺口或口径风险，当前多被准入回退 CPU 掩盖；**P2** 轻微/观察项/口径偏差。

---

## 一、P0 问题（必须修）

### P0-1 GL GPU 路径绘制的图元不回写 host VRAM，Present 取 CPU 帧 → GPU 图元丢失

- 文件:行：
  - `ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp:265-273`（`Submit`：放行后只 `AppendQuad`，**没有** `cpu_->Submit(batch)`）
  - `gs_gl_backend.cpp:248-263`（`FlushPendingGl`：`BufferData` + `DrawArrays` 画到**默认帧缓冲**；未绑定 FBO 纹理、无 `glReadPixels`/PBO 回写、无 host VRAM 写回）
  - `gs_gl_backend.cpp:310-314`（`Present`：`FlushPendingGl()` 后直接 `cpu_->Present(request)`）
- 证据链：可放行图元进 GL 顶点累积器 → 画到隐藏窗口默认帧缓冲 → 该缓冲既不被呈现也不读回；CPU 后端从未收到这批图元；最终 `Present` 产出的是 CPU 帧。
- 后果：`PS2X_GL_GPU_RASTER=1` 时，所有 `AcceptableForGl` 放行的纯色三角在画面上**整体缺失**（GPU 画了但没人取）。当前 `gpuRasterEnabled_` 默认关（`gs_gl_backend.cpp:75`），默认配置不受影响；一旦解锁即丢图元。
- 修法建议（最小闭环二选一）：
  1. **FBO 离屏纹理 → 读回**：建 FBO 颜色附件，flush 时渲染到 FBO；按显示矩形/脏区域 `glReadPixels` 或双 PBO + `GL_SYNC_FENCE` 延迟收割，写回 host VRAM 对应区，再由 CPU Present 合成；
  2. **imageStore 直写 host 映射 buffer**：在 GL 端把片元写入与 host VRAM 对应的存储缓冲。
  - 闭环落地前的保险：GPU 放行的同时把同一份图元也 `cpu_->Submit`（双画，正确性优先于性能），或在文档/注释中明确"GPU 路径为占位，不产出画面"，禁止把它当可用光栅后端宣传。

### P0-2 DX11 合批 `TRIANGLESTRIP` 跨图元产生跨接三角形，顶点布局/拓扑与逐图元路径不一致

- 文件:行：
  - 准入：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp:185-187`（只放行 `vertexCount==3` 的 TRIANGLE/TRISTRIP/TRIFAN）
  - 顶点打包：`gs_dx11_backend.cpp:179-187`（`FillVertsFromBatch`：每图元写 **4 个槽**，第 4 槽复制第 3 顶点）
  - 旧路径：`gs_dx11_backend.cpp:652`（`TRIANGLESTRIP`）、`:687`（`Draw(4u,0u)`，单图元 4 顶点 strip，第二三角形退化）
  - 合批路径：`gs_dx11_backend.cpp:704`（`vertCount=4*count`）、`:729`（`TRIANGLESTRIP`）、`:764`（`Draw(vertCount,0u)`）
- 证据链：strip 把连续 4n 顶点视为一条带；第 k 个图元占 4k..4k+3，跨接三角形为 `(4k+2, 4k+3, 4k+4)`、`(4k+3, 4k+4, 4k+5)`，顶点分别属于前一图元尾部和下一图元首部。
- 后果：两个不相交/相邻图元之间会生成几何跨接的杂散三角形，在重叠区可能撒出错片元；strip 退化连接点（复制顶点）只在单图元内有效，跨图元边界不会自动产生退化连接。
- 修法建议：
  - 改 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST`，按每 3 顶点一三角（或索引缓冲）展开；或
  - 保留 strip 但在图元边界插入退化连接顶点（重复上一图元末顶点 + 下一图元首顶点）；
  - 合批路径与 `BindAndDrawBatch` 旧路径的顶点槽数/拓扑口径必须统一，补一个同状态双图元的几何对比用例。

### P0-3 UAV 软路径合批未做 bbox 冲突拆批，同 Draw 内重叠图元写序不保证

- 文件:行：
  - `gs_dx11_backend.cpp:796-816`（`FlushPending` 分组只比较 `MakeDrawStateSig`，无相邻 bbox 相交判断）
  - `gs_dx11_backend.cpp:301`（`ctx.mode = enableHwRt ? HwRtExperimental : UavM1`；`enableHwRt` 默认关，`gs_dx11_config.h:29`）
- 依据：digest checklist 14 / R2-29：**HW_RT** 路径由 ROP/Early-Z 保序、不必按 bbox 拆批；**仅 UAV 软路径**保留冲突拆批。当前是 UAV 软路径。
- 后果：同一 Draw 内两个重叠图元写 UAV 的先后顺序由光栅器实现决定，不保证按 PS2 提交序；PS2 要求后者覆盖前者，重叠区可能出现覆盖顺序错误。准入层已拒混合/纹理/透明，但不透明重叠三角仍受影响。
- 修法建议：UAV 路径分组时对相邻图元 bbox 求交（`bboxIntersects` 已有，`gs_dx11_eval.h:138`），相交即拆批；跨图元合批保序能力留到 HW_RT 落地后再放开。
- 级别说明：待真机/`PS2X_GS_COMPARE` 确认杂散片元是否可见；在确认前按 P0 处理（保序是软路径硬约束）。

---

## 二、P1 问题（功能缺口 / 口径风险）

### P1-1 纹理采样根因未修：t0/t1 SRV 恒空，CLUT 纹理未上传，PS 采样代码无资源可绑

- 文件:行：
  - 解绑：`gs_dx11_backend.cpp:669-670`、`:745-746`（`PSSetShaderResources(0,4,&nullSrv)`，注释明确 t1 不绑真实纹理）
  - CLUT：`gs_dx11_backend.cpp:387-413`（`LoadClut` 只做备忘录比较 + 槽位轮转，注释"GPU CLUT 纹理上传待后续纹理路径解锁"）
  - 着色器资源：`gs_dx11_shaders.cpp` 全文无 `CreateShaderResourceView`/CLUT 纹理创建（grep 0 命中）
  - 准入：`gs_dx11_eval.cpp:191-192`（`tme && !enableTextureSample` 早拒）
  - 开关：`gs_dx11_config.h:77`、`gs_dx11_config.cpp:142`（`enableTextureSampling` 默认 0）
- 现状判定：用户报告的根因"绝大多数图元由 GSCpuBackend 绘制"在 DX11 侧**未实际消除**——所有带纹理图元继续回退 CPU；PS 着色器里 `SampleTex`/`FetchIndexedTexel`（`shaders/gs_uav_ps.hlsl:18-77`、`:126-155`）代码在位，但 `g_texTex`/`g_clutTex`（`shaders/gs_uav_common.hlsl:47-48`）没有真实资源绑定。
- 最小可行改法：
  1. 建只读 StructuredBuffer SRV 镜像：每次 flush 前 `CopyResource`（或双 buffer 轮换）把 host VRAM 复制到只读 GPU 缓冲；
  2. PS 侧把 `g_texTex` 改为 `StructuredBuffer<uint>` 按 swizzle/线性地址读纹素（现有 `AddrLinearBytes` 口径可复用）；
  3. CLUT 256×1 查找表单独上传为 t0；`csa/cou/cov/cld`、T4/T8 索引换算与 CPU 后端对齐；
  4. 放开门控前用 `PS2X_GS_COMPARE` 逐像素对比 CT32/CT24/CT16/T8/T4 典型样例。
- 着色器现存缺口（放开前需补）：`tfx` 投影/HIGHLIGHT 已在准入拒（`eval.cpp:246`）；`tcc` 色钳位、`texa` ta0/ta1 选择（`ps.hlsl:72-74`、`:144-153`）口径需与 CPU 核对；线性过滤 `mmin` 档位（`ps.hlsl:37`）待实测。

### P1-2 混合门默认关，ABE 图元全部回退 CPU（覆盖率缺口，非正确性 bug）

- 文件:行：`gs_dx11_eval.cpp:226-238`；`gs_dx11_config.h:79`、`gs_dx11_config.cpp:143`（`hwBlendOpen` 默认 0）。
- 现状：`abe=1` 一律 `AbeUnsupported` 回退；`mapBlend`/双源映射既有。
- 风险点：默认打开前需补齐双源混合（`supportsDualSourceBlend`）、alpha>128 路径、`INV_SRC_ALPHA` 与翻倍 alpha 非线性偏差（`ps.hlsl` 头注风险项）实测；不得为提覆盖率一刀切放混合（digest R2-18 已证伪"一刀切滤透明混合"方向）。

### P1-3 合批状态签名不完备：多个影响 OM/纹理/混合的字段未入键

- 文件:行：`gs_dx11_backend.cpp:109-131`（`MakeDrawStateSig`）；对照打包 `:134-177`（`FillCbFromBatch`）。
- 签名已有：fbp/fbw/psm/zbp/zpsm/tex0(tbp0/tbw/psm/tw/th/csa)/tex1.mmin/alpha(a/b/c/d/fix)/prim(abe/iip/tme/fge/aem/fst)/scissor/ztst/zmask/ate/atst/afail。
- **签名缺失、但 CB 已打入或着色器会读**的字段：
  - `frame.fbmsk`（CB `fbInfo[3]`，`:144`；准入 `eval.cpp:199` 拒非零，当前被掩盖）
  - `tex0.tfx`（CB `texInfo[3]`，`:147`）、`tex0.tcc`（CB `alphaState[3]`，`:157`）
  - CLUT 族：`cbp/cpsm/cou/cld/csm`（CB `texClut[0..3]`，`:149`；签名只含 csa）
  - `clamp`：`wms/wmt/minu/maxu/minv/maxv`（CB `texClamp[0..2]`，`:150-152`）
  - `texa.ta0/ta1`（CB `alphaState[2]`，`:156`）
  - 测试/状态族：`date`、`pabe`、`fba`、`dthe`、`fge`、`aa1`、`scanmsk`（准入已拒，当前被掩盖）
- 现状缓解：上述字段在准入层已被拒（`eval.cpp:194-223`），accepted 批次内取值恒定，**当前误并批风险低**；`primWord` 与 `flagsWord` 重复编码 abe/iip/tme/fge/aem/fst，`flagsWord` 多带 `linearFilter`，口径冗余但不算错。
- 风险：将来放宽任一准入门而未同步扩签名，会把两套 OM/纹理状态塞进同一 Draw（违反 checklist 13）。
- 修法：以 CB 实际使用字段为准回填签名（clamp、texa、tex0 CLUT 族、tfx/tcc、fbmsk）；签名与 CB 打包共用同一字段列表，避免两份口径漂移。

### P1-4 合批开关接线不一致：默认配置下 pending_ 不累积，R2-28 的 avgBatch 目标未达成

- 文件:行：`gs_dx11_backend.cpp:341`（`if (!config_.enableBatching && !pending_.empty()) FlushPending();`）；`gs_dx11_config.h:30`、`gs_dx11_config.cpp:86`（`enableBatching` 默认 false）。
- 证据链：`sameStateBatching` 默认 true（`config.h:75`），但 `FlushPending` 只能合批 `pending_` 内已有图元；而 `enableBatching=false` 时每来一个新图元就先把 `pending_` 排空，队列长度恒为 1。
- 后果：默认配置下实际仍是一图元一 Draw；digest R2-28 目标 `avgBatch 1.044 → 15~50+` 未生效，需同时开 `PS2X_GS_DX11_BATCH=1` 才进入累积路径。报告 §3.3 的描述（同状态键默认合批）与实际默认行为不一致。
- 修法：明确两个开关的层级——Submit 累积只受 `sameStateBatching` 控制（`enableBatching` 仅作总开关），或在文档/env 表中标注"合批需 `PS2X_GS_DX11_BATCH=1`"；并在默认配置下实测 `avgBatch`/Draw 数。

### P1-5 Present 回拷是脏页子集而非显示区域子集；阻塞 Map 未做异步收割

- 文件:行：`gs_dx11_backend.cpp:488-502`（Present 跳过/触发 PullGpu）；`gs_dx11_vram.cpp:151-212`（`pullGpuInternal`：脏页 `gpuColor∪gpuZ` 逐页 `CopySubresourceRegion`，再 `Map(READ,0)` 阻塞 memcpy）；`gs_dx11_backend.cpp:839`（置 `gpuWroteSinceSync_`）、`:478`（Sync 清零）。
- 现状判定（对应用户需求"不再整块 4 MiB×2"）：
  - 已满足：自上次回拷以来无 GPU 写入时跳过 `PullGpu`（`:495-499`）；有写入时按 GPU 脏页集逐页回拷，不是无条件 `CopyResource` 整块 4 MiB。
  - **未满足**：回拷页集是 GPU 写过的脏页（由 bbox 估算，可能超覆盖），**未与显示矩形（fbp/fbw/psm + display1/display2 区域）求交**；`Map(READ,0)` 仍是阻塞同步映射；无 PBO/FenceSync 异步收割（digest checklist 11 / R2-25）。
- 修法：显示前用显示矩形换算页集，与脏页集求交，仅回拷交集；后续改 staging + fence/事件异步收割，避免帧墙时间戳错位（R2-27）。

### P1-6 精确脏页公式沿用线性占位地址，未走 PS2 块 swizzle，存在漏标脏页理论风险

- 文件:行：`gs_dx11_backend.cpp:66-86`（`EstimateTargetPagesPrecise`：`rowByte=baseByte+y*strideBytes`，`lo/hi` 按线性字节区间求页）；`gs_dx11_vram.cpp:214-237`（`ComputePixelOffset` 自注"线性地址占位；完整 swizzle 以 GSCpuBackend 为准"）。
- 分析：PS2 帧缓冲为 8×8 块 swizzle，行内像素字节不连续；线性行区间是保守上界还是可能漏掉真实块，取决于 swizzle 映射落点。**漏标脏页 = 回拷缺块 = 画面错**；旧 `EstimateTargetPages`（`:53-61`）整行标脏，新版本缩小了覆盖但口径仍不是真实 bbox/页交集（checklist 10）。
- 修法：对照 GSCpuBackend 的 swizzle 地址函数逐块求页交集；`PS2X_GS_COMPARE` 真机对比确认无漏标、无大块超覆盖；Z 页估算同理（`:371-383`）。

### P1-7 GL 上下文 MakeCurrent/ReleaseCurrent 无线程互斥，上下文创建线程与 flush 线程可能不同

- 文件:行：`gs_gl_context.cpp:243-265`（保存/恢复 prev HDC/HGLRC，无锁）；`gs_gl_backend.cpp:251`/`:261`（flush 束内 MakeCurrent/ReleaseCurrent）；`ps2_runtime.cpp:2506-2514`（`PS2X_GS_ASYNC` 默认开，GS 可在独立线程跑后端）。
- 风险：WGL 上下文同一时刻只能在一个线程 current；若 GS 异步线程与 raylib 主线程并发切换上下文，`prevHdc_/prevHglrc_` 的保存-恢复可能串线程（上下文被另一线程持有/释放）。
- 修法：GL 后端内部加互斥锁保护 MakeCurrent→GL 调用→ReleaseCurrent 整段；或把所有 GL 操作固定到同一线程；真机验证异步模式下长期共存（反复 MakeCurrent/恢复）无崩溃/上下文丢失。

### P1-8 GL `AcceptableForGl` 未校验图元类型/顶点数，非三角拓扑会被错误展开

- 文件:行：`gs_gl_backend.cpp:205-228`（只查 tme/abe/fge/aa1/pabe/fst/dthe/colclamp/PSM/scissor/ztst，未查 `prim.type`/`vertexCount`）；`:233-239`（`AppendQuad` 只读 `v[0..2]`）。
- 后果：POINT/LINE/SPRITE 批次进入 GPU 路径会被按三角顶点取用，几何错误。
- 修法：准入层拒非 TRIANGLE/TRISTRIP/TRIFAN（对齐 DX11 `eval.cpp:185-187`），或补齐各拓扑展开。

---

## 三、P2 问题（轻微 / 观察项 / 口径偏差）

### P2-1 GLSL 版本口径偏差：着色器为 `#version 330 core`，checklist 15 口径为 GLSL 430
- 证据：`gs_gl_backend.cpp:22-38`；`gs_gl_context.cpp:108`（逐级 4.6/4.3/3.3）。330 在 3.3 core 上可编译，不影响功能；若后续用 430 特性需按实际能力分级。

### P2-2 GL 未应用 scissor 与 xyoffset/视口校正
- 证据：`gs_gl_backend.cpp:219`（校验 scissor 有效）、`:232`（NDC 直接 `px/2048*2-1`）；`fns_.Scissor` 已加载（`gs_gl_context.cpp:220`）但 flush 未调用，未 `Enable(GL_SCISSOR_TEST)`。待补。

### P2-3 部分读回路径 PullGpu 后未清 `gpuWroteSinceSync_`，Present 可能重复回拷
- 证据：`gs_dx11_backend.cpp:529-550`（ReadVram/WriteVram）、`:552-558`（SnapshotVram）；`:478` 仅 `Sync` 清零。重复拷贝为性能冗余，不影响正确性。

### P2-4 GL VBO 每 flush `BufferData` 全量重传，无实例化/环形复用
- 证据：`gs_gl_backend.cpp:167`（初始 64 顶点）、`:257-258`。占位路径可接受；后续批量阶段再优化。

### P2-5 `UploadFrame` 直传条件严密性（建议真机验残影）
- 证据：`ps2_runtime.cpp:540-542`（要求 `width==FB_WIDTH && height==FB_HEIGHT && scratch.size()>=640*512*4`）；纹理创建 `:2500-2501`（`GenImageColor(FB_WIDTH,FB_HEIGHT)`，640×512），口径一致；`s_uploadBufferZeroed`（`:538`）在直传帧后不刷新，非直传分支按宽度/高度条件补整帧或尾部行清零（`:557-581`）。代码路径未见留旧像素分支；宽高切换/帧源切换帧建议真机确认无右侧/尾部残影。

### P2-6 VIF1 settle 合成包 EOP 位与截断容错
- 证据：`ps2_vif1_interpreter.cpp:534-537`（`pending==settleQw` 时置 EOP）；`pendingGifImageQwc:50-98`（解析 NLOOP/FLG，截断时返回欠账 qw）。部分欠账跨多包时中间包无 EOP，符合直觉；多包 IMAGE/截断/非法 tag 序列建议补单测回归。

---

## 四、digest §9 24 条 checklist 逐条核对

| # | 条目 | 结论 | 证据 / 缺口 |
|---|---|---|---|
| 1 | 不得卡死在 VIF1 DMA；禁解释循环内自旋忙等 | ✅ 通过 | 未新增等待/自旋；FLUSHE/FLUSH/FLUSHA `continue`（`ps2_vif1_interpreter.cpp:422-428`）；无 `g_waitTicks`/异步 worker 调用 |
| 2 | IMAGE 欠账只在 DIRECT/DIRECTHL 记账兑现 | ✅ 通过 | 顶块吞包包进 `LegacyPendingImageEnabled()` 门（`:330`，默认 false）；DIRECT 分支 `settleQw/remainQw` 结算（`:527-561`）；两次 DIRECT 间 UNPACK/MSCAL/FLUSH/NOP 照常 |
| 3 | FLUSH 三命令语义不混用 | ✅ 通过 | 三命令统一 `continue` no-op（`:422-428`）；注释说明本仓库无异步 worker；未引入 PATH/PATH3 等待 |
| 4 | 停机顺序（封入口→排空→join→释放，禁持锁 join） | ➖ 未触碰 | 本轮未改停机/join 路径；`ps2_memory.cpp:344-345`、`:1262-1263` 复位 pending 状态 |
| 5 | VU1 不支持 block 回退精确引擎；入口守卫 decline(0) | ➖ 未触碰 | diff 无 VU1 文件修改；本轮为审计结论，未做强推 native |
| 6 | VU1 回退闭环（UndoLog 全量回滚/快照/无线程竞争） | ➖ 未触碰 | 同上；VU1 风险项报告 §4.2 已标"待单测" |
| 7 | 未证明安全状态保序回退；禁常数 z=0 冒充深度 | ✅ 通过 | 深度门 `!zmask || ztst!=1` 拒回 CPU（`eval.cpp:206-209`）；混合/纹理默认关；未见常数 z 冒充 |
| 8 | 跨后端/跨路径显式解绑 | ✅ 通过 | 绘制结束清 t0..t3 SRV + `UnbindUav`（`backend.cpp:670-671`、`:690-691`、`:745-746`、`:767-768`） |
| 9 | 同一资源禁同绑 SRV+UAV；HW_RT 读回走 fence/staging | ⚠️ 部分 | `gpuBuf_` 同时带 SRV+UAV 绑标志（`vram.cpp:35`，既有）；绘制时只绑 UAV、SRV 置空，未同帧同绑；当前 srv_ 无绘制路径使用。HW_RT 未落地；RTV→staging→host resolve 未实现（R2-25） |
| 10 | 脏页按真实 bbox/页交集；禁空转 512 实例/32k 线程组 | ⚠️ 部分 | 逐行 bbox 区间估页（`backend.cpp:66-86`），未与 gpu 页集/swizzle 求交（见 P1-6）；未见空转实例派发 |
| 11 | 减少双向拷贝；读回优先 PBO/FenceSync；上传环形 NO_OVERWRITE | ⚠️ 部分 | 无 GPU 写跳过 PullGpu（`backend.cpp:495-499`）；阻塞 Map 保留，无 PBO/Fence（`vram.cpp:182`）；环默认 DISCARD，未做环形上传复用 |
| 12 | 环形缓冲安全论证（范围/对齐/回绕/NO_OVERWRITE/设备丢失） | ✅ 基本通过 | `ring.cpp:126-192`：超限拒、2 的幂对齐、回绕 DISCARD；NO_OVERWRITE 仅 caps+reuse 开；`EndFrame` 复位 usedBytes；无 fence 但不跨帧持有切片 |
| 13 | 合批状态键完整（深度/混合/alpha/FBMSK/DATE/PABE/FBA/FOG/DTHE/纹理） | ⚠️ 缺口 | 见 P1-3；准入拒掉的字段当前被掩盖，签名仍需补齐 |
| 14 | HW 光栅不受 bbox 重叠拆批限制；UAV 软路径保留冲突拆批 | ❌ 未满足 | UAV 路径分组无 bbox 相交判断（见 P0-3） |
| 15 | GL 能力分级 4.6→4.3；GLSL430；无硬件渲染器降级软件光栅 | ✅ 基本通过 | 逐级尝试 `{4,6},{4,3},{3,3}`（`context.cpp:108`）；GDI Generic/<3.3/着色器失败 `ready_=false` 委托 CPU（`:129-133`、`backend.cpp:105-119`）；偏差：GLSL 330 非 430（P2-1） |
| 16 | 便携基线 x86-64-v2；AVX2 opt-in + CPUID；禁 `-march=native` | ✅ 通过 | 本轮 diff 无新架构指令/编译选项；未堆砌 AVX2；`ps2_runtime.cpp` 上传优化未引入 SIMD |
| 17 | 状态去重仅参数级；不做整条管线状态缓存跳过 setter | ✅ 通过 | 未见管线状态缓存；每批仍走绑定/绘制路径 |
| 18 | 被证伪实验不重做（std140 UBO 替 glUniform/跨 CLUT 合批/TEXFLUSH no-op/一刀切滤混合） | ✅ 通过 | `enableDynamicRing` 默认关（`config.h:48`）；未做 UBO 替代；CLUT 未跨槽合批；TEXFLUSH 仍走 `TextureFlush`；混合未一刀切放开 |
| 19 | 诊断开关默认关；关闭时热路径只留 bool 读 | ✅ 通过 | `statsLogging/glDebug/perfProbe` 默认 false（`config.h:36,83`、`backend.cpp:76`）；周期日志仅开关开启后打印 |
| 20 | 设备移除 sticky；Map/设备失败置 `dxReady_=false`；错误码覆盖 DEVICE_HUNG/DRIVER_INTERNAL_ERROR | ✅ 通过 | `OnDeviceLost` 置 `deviceLost_/dxReady_=false` 并关停环/着色器/vram/device（`backend.cpp:867-877`）；`vram.cpp:185` Map 失败 `MarkLost` |
| 21 | 编译器生成代码纪律（vu1n_gen 同次移植；Fast VU 近似须 fallback+replay） | ➖ 未触碰 | 未改 VU 生成/翻译代码 |
| 22 | 帧率口径：guest p95/p99；guest/host hz 分开 | ✅ 通过 | 未改帧率统计；perf 日志区分 vsync tick 与 host frames（`ps2_runtime.cpp:394-441`） |
| 23 | 只读约束；新改动默认开关 0/关；未编译验证标"待实测" | ✅ 通过 | 新 env 中纹理/混合/GL GPU/诊断默认关；DX11 新行为（排空/精确页/合批/区域回拷）默认 ON 但均有 env 回退旧路径；本报告未真机项已标注 |
| 24 | 证据纪律：结论可追溯到文件；无依据写"资料中未见"；失败数字保留 | ✅ 本报告执行 | 每条结论标 `文件:行`；未真机项标"待实测" |

---

## 五、给第 3 棒的修复任务单（按优先级排序）

### 必须修（P0，解锁 GPU 路径前或合批默认启用前）

1. **GL 结果回写闭环**（P0-1）：FBO 离屏纹理 → 按显示/脏区域读回 host VRAM（或 imageStore 直写）；闭环前 GPU 放行图元同时交 CPU 双画，禁止"画了不取"。
2. **DX11 合批拓扑/顶点布局对齐**（P0-2）：group 路径改 TRIANGLELIST（或退化连接点），与 legacy 路径口径统一；补双图元几何对比用例。
3. **UAV 软路径 bbox 冲突拆批**（P0-3）：同状态签名分组后，相邻图元 bbox 相交即拆批；保序合批留到 HW_RT。

### 建议修（P1，覆盖率/口径/性能）

4. **纹理采样最小闭环**（P1-1）：只读 StructuredBuffer SRV 镜像 + flush 前 CopyResource/双缓冲轮换；PS 改 StructuredBuffer<uint> 读 VRAM；CLUT 256×1 上传；CT32/CT24/CT16/T8/T4 对比验证后再开门。
5. **状态签名补齐**（P1-3）：clamp、texa(ta0/ta1)、tex0 CLUT 族(cbp/cpsm/cou/cld/csm)、tfx/tcc、fbmsk 入键；签名与 CB 打包共用字段表。
6. **合批开关接线对齐**（P1-4）：明确 `enableBatching` 与 `sameStateBatching` 层级；默认行为与文档/报告一致；实测 avgBatch 与 Draw 数。
7. **Present 区域回拷 + 异步收割**（P1-5）：显示矩形页集 ∩ 脏页集再回拷；staging + fence 异步；帧墙时间戳移到 pull 之后。
8. **脏页 swizzle 口径对齐**（P1-6）：对照 CPU 后端 swizzle 地址求页交集，COMPARE 验证无漏标。
9. **GL 线程安全**（P1-7）：GL 操作段加锁/固定线程；异步模式长期共存验证。
10. **GL 准入拓扑校验**（P1-8）：拒非三角拓扑；补 scissor/xyoffset（P2-2 一并）。

### 可后置（P2）

11. GLSL 版本/视口/scissor 口径（P2-1、P2-2）；读回后清 `gpuWroteSinceSync_`（P2-3）；VBO 复用（P2-4）；UploadFrame 宽高切换残影真机验证（P2-5）；VIF1 多包截断单测（P2-6）。

### 本轮未验证（需真机 / 单测闭环）

- DX11/GL 出帧正确性、逐像素对比（`PS2X_GS_COMPARE`）；
- 混合/双源/alpha>128、深度只读测试、反深度归一化；
- GL 独立 HGLRC 与 raylib 长期共存；PBO+Fence 取帧；
- 真实游戏 VIF1 DIRECT/DIRECTHL 欠账结算、VU1 程序上传执行；
- `UploadFrame` 直传路径带宽收益与残影；CPU 后端脏行缓存转换、AVX2 opt-in 尚未实现。
