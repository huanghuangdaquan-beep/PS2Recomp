# round6 送审裁决修复报告（round3_fix_report）

- 基线：`83bb8bf`；上两轮提交 `16c5419`、`976a2a2`；本轮在其工作树之上修复，未覆盖 `round3_report.md`。
- 裁决来源：agx Neon High 会话 `c_d4aad6db2668f2b2`（request `r_d331881cea673f95` / response `rc_2a0f7e6a71c5bb0c`）；摘要 `agx_review/round6_verdict.md`，原文 `agx_review/round6_reply.md`。
- 构建：复用 `dx11_work/baseline_build`（不清缓存、不 `--clean-first`、不动 `_deps`）。四配置 A DX11=ON/GL=OFF、B DX11=OFF/GL=ON、C ON/ON、D OFF/OFF 均 EXIT=0，新增 `warning C` 计数=0（链接器 LNK4006/LNK4088 为既有 raylib/user32 符号重定义，非本轮引入）。
- 删除审计：本轮 `git diff --diff-filter=D` 为空（=0），未删除/覆盖任何既有源码、产物或报告。

## 一、必须改 R6-1 .. R6-7

### R6-1（P0）fbp/zbp 与 Read/WriteVram `base` 单位口径 —— 已修

**口径裁定（按仓库源码）**
- `GSFrameReg::fbp`、`GSZbufReg::zbp` 为**页单位**（`gs_frontend.cpp:1383/1393`，9 位掩码）。
- CPU 侧 `GSInternal::framePageBaseToBlock(fbp) = fbp << 5u`（`ps2_gs_common.h:42-45`）转**块单位**（256B/块，32 块=1 页）后再入 pageSpan/GSMem。
- `GSMem::ReadCT32/WriteCT32` 及估计器第一参数 `baseBlocks` 为**块单位**（`ps2_gs_psmct32.h:27-33`：`page=block>>5`、`block&0x1F`）。CPU `WriteVramUnlocked`（`gs_cpu_backend.cpp:2101-2112`）把 `base` 直传 GSMem 写函数。
- 结论：后端 Read/WriteVram 的 `base` 契约 = **块单位**（与 CPU 一致）；fbp/zbp 的页→块换算只在帧缓冲/深度寄存器进页集/估计器路径做。

**修改点**
- `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`
  - `ReadVram`（≈1306）：去掉上轮误加的 `base * 32u`，`base` 直传 `ComputeGsPagesForRect`（内部 `basePage=base>>5`），注释标明 base=块单位。
  - `WriteVram`（≈1346）：同样去掉 `*32u`。
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（estimate 入口 ≈431-446）
  - `estimateColorPages`：先 `fbpBlocks = frame.fbp << 5u`；`estimateZPages`：先 `zbpBlocks = zbuf.zbp << 5u`，再传入 `EstimateTargetPagesPrecise/Fast`。
- 脏行簿记单位核对（见 R6-6）：`SubmitNow`、`ClearFramebufferNow`、`UploadImageNow` 传入 `MarkFrameRowsDirty` 的 base 均为块单位；`MarkSinglePixelDirty` 经 `WriteVramUnlocked` 的 base 已是块单位，口径一致。
- glhw 进 `ComputeGsPagesForRect` 前对 fbp/zbp 的 `*32u` 换算保留（帧缓冲寄存器路径，`gs_gl_hw_backend.cpp:105/1054/1191`、`gs_gl_state.cpp:429`、`gs_gl_vram.cpp:349/1033`）。

**自检证据**：`round3_selfcheck_gl3.txt` CASE3(NonZero-Base)
- `ReadVram` base=fbp=64 页 → 块单位 `64<<5=2048`，宿主像素 `(10,10)` 与三角色像素 `(120,120)` 经 `backend.ReadVram` 与 `GSMem::ReadCT32` 交叉核对一致：
  - host：`(153,102,51,255)=0xFF336699`，readvram==gsmem；
  - tri：`(255,60,60,255)=0xFF3C3CFF`，readvram==gsmem。
- 状态：PASS（EXIT=0）。

**遗留**：非零 fbp 的 GPU RT 端到端回写（Present → host 镜像在 fbp≠0 时的双向同步）本轮未在自检中闭环；见“三、后置项”。

### R6-2（P1）PBO 收割槽位按阻塞/非阻塞分流 —— 已修

**位置**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` `TryHarvestPresentReadback`（≈934-1000）。

**修改点**
- 抽出 `harvestSlot(slot, blocking)` 内部 lambda：先非阻塞 `ClientWaitSync(fence,0,0)`；阻塞模式未就绪再带 `SYNC_FLUSH_COMMANDS_BIT` 等一次；就绪则映射拷贝、删 fence、清 `inFlight`。
- 阻塞（`allowBlockingWait==true`）：收割本帧刚提交槽 `presentWriteSlot_ ^ 1u`；旧槽 `presentWriteSlot_` 若仍 `inFlight`，释放 fence 并清零，防泄漏。
- 非阻塞：先查旧槽 `presentWriteSlot_`（fence 已 signaled 即收割）；旧槽空再非阻塞探 `^1u`。

**自检证据**：`round3_selfcheck_gl3.txt` CASE1(PureGPU-PBO)、CASE2(Mixed-Pull) 与 `round3_selfcheck_hw.txt` CASE1/CASE2 全部 PASS，`pboReadbacks=1/Case`；阻塞路径 `pboWaits` 计数正常。

### R6-3（P1）xyoffset bbox 与 VS uniform 同口径（去 >>4 截断）—— 已修

**位置**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp:315-318`。

**修改点**
- `ofxPx = float(ctx.xyoffset.ofx) * (1.0f/16.0f)`、`ofyPx` 同口径，与 VS uniform（`gs_gl_hw_backend.cpp:804-805`，精确 12.4 定点）一致，不再 `>>4` 丢低 4 位小数。
- bbox 转整数像素处（`gs_gl_state.cpp:411-414`）沿用 `std::floor(minX)/std::ceil(maxX)` 后夹紧 scissor，不做向零截断。

**自检证据**：`round3_selfcheck_gl3.txt` CASE1/CASE2 PASS（xyoffset=0 基线不回归）；非零 xyoffset 的 GPU 端到端用例列入下一轮。

### R6-4（P1）`DrawStateSig` 位数/掩码/字段核对 —— 已修

**位置**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:119, 127, 157-158, 183-193`。

**修改点**
- `dimx` 由 `uint32_t` 改为 **`uint64_t`**（PS2 DIMX 完整 64 位，16 个 4-bit 槽），`operator==` 同步比较。
- `tex1Pack` 显式掩码：`mxl & 0x7u`、`l & 0x3u`、`k & 0xFFFu`（k 有符号 12 位），防上游脏高位污染相邻位。
- `t1.mmin`（3 位）已单独存 `tex1Mmin` 并入 `operator==`（≈127/158），本轮复核确认在键。
- 复核已在签名/打包的字段：`texa.ta0/ta1`（`texaPack = ta0|(ta1<<8)`，≈157）、`clamp`（`clampPack`，≈154-156）、tex0 族（`tex0Tbp0/Tbw/Psm/Tw/Th/Csa/Tfx/Tcc/Cbp/Cpsm/Cou/Cld/Csm`，≈149-153）均在键。
- `LoadClut`（`gs_dx11_backend.cpp:477`）在轮换 CLUT 槽环前先 `FlushPending()`，待绘制批已带旧 CLUT 提交；故签名**无需**额外 `clutGeneration`（CLUT 身份由 tex0.cbp/cpsm/cou/cld/csm + texa 族覆盖）。

**自检证据**：`round3_selfcheck_dx11.txt` PASS（HARDWARE 0xb100，VS/PS 编译通过）；签名合批串扰回归由既有 DX11 自检覆盖。

### R6-5（P1）Fast 估计上界：向上取整 + 非对齐 +1 守卫 —— 已修

**位置**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h` `EstimateTargetPagesFast`（≈88-120）。

**修改点**
- `stridePages = max(1, (fbw*64 + pageW - 1u)/pageW)`，向上取整，消除 T8/T4（pageW=128）奇数 fbw 向下取整少算 1 页。
- `(baseBlocks & 31u) != 0u` 时，瓦片循环内额外置位 `(page+1u) & (kGSDx11PageCount-1u)`，覆盖页内块偏移向相邻页进位。
- 保证 Fast ⊇ Precise（见 R6-8 实测：4000 轮 0 漏标）。

### R6-6（P1，前置阻断）CPU 脏行簿记扣 ofy / scissor 裁剪 / 上传路径标脏 —— 已修

**位置**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`。

**修改点**
- `SubmitNow`（≈1920-1945）：
  - 先扣 `ofyPx = float(ofy) * (1.0f/16.0f)`；`yMin=floor(minY)`、`yMax=ceil(maxY)`。
  - 按 `scissor.y0..y1` 裁剪：`yMax<scY0 || yMin>scY1` 直接跳过；相交后 `yMin=max(yMin,scY0)`、`yMax=min(yMax,scY1)`；`yMin<0` 不标。
  - 传 `MarkFrameRowsDirty` 的 base = `frame.fbp << 5u`（块单位）。
- `ClearFramebufferNow`（≈4112）：改用上方已 `framePageBaseToBlock` 换算后的 `fbp`（块单位），不再把页单位 `context.frame.fbp` 直传。
- `UploadImageNow`（Host→Local，≈3906）：进入像素写循环前，对目的矩形 `[dsay, dsay+rrh-1]` 补 `MarkFrameRowsDirty(dbp<<5, dbw, dpsm, …)`；逐像素路径另经 `WriteVramUnlocked` 的 `MarkSinglePixelDirty` 兜底。
- Local→Local 拷贝（`PerformLocalToLocalTransfer`，≈3978-4016）：逐像素走 `WriteVramUnlocked`，已按像素标脏；未额外整帧 `InvalidateAll()`，避免抵消行级复用。
- `MarkFrameRowsDirty/MarkSinglePixelDirty` 的 base 单位与 estimate 核对一致（块单位，见 R6-1）。

**状态**：前置阻断项已清；行级复用解码切换与 AVX2 span 填充本身仍后置（默认 OFF，见下）。

### R6-7（P1）SPRITE / 纹理 / ABE 放行核验 —— 已核验，部分用例后置

**核验结论（读 `gs_gl_state.cpp` / `gs_gl_hw_backend.cpp` / `gs_gl_shaders.cpp`）**
- **SPRITE**：准入 `:303` `if (!isTri) return UnsupportedPrimType`；`isSprite`（SPRITE 类型）≠ TRIANGLE，**确被拒绝**回退 CPU。`:392` 的 `vCount = isSprite?2:3` 在 SPRITE 被拒后为死路径，不静默丢图元。
- **带纹理**：`u_tex0`/`u_clutTex` sampler2D、`texture(u_tex0,…)`（`gs_gl_shaders.cpp:101-102,155`）、`ResolveAndBindTexture`（`gs_gl_vram.cpp:566+`）已接线；纹理 PSM/clamp 准入在 `gs_gl_state.cpp:370-389`。
- **ABE 混合**：`MapGsAlphaBlend(st.prim.abe, alpha)`，返回 `Unsupported` 即拒绝（`gs_gl_state.cpp:362-367`）；支持的混合种类走 GL blend 路径。

**自检覆盖**
- 已补：非零 base 交叉核对（R6-1 CASE3）；基线纯色三角双 Case（CASE1/CASE2）。
- 未补（本轮余力不足，列入下一轮）：非零 xyoffset GPU 端到端、CT32 纹理采样像素比对、ABE 混合像素比对。未实现/未证明的拓扑当前维持拒绝回退 CPU，不在 GL 路径静默输出错误结果。

## 二、建议改 R6-8 .. R6-10

### R6-8（P2）Fast 行线性兜底仅在寻址表缺失时启用 —— 已修

**位置**：`gs_dx11_pages_estimate.h` `EstimateTargetPagesFast`（≈113-117）。

**修改点**：行线性兜底（整行宽 `fbw*64*bpp` 区间）改为仅当 `GSMem::TargetPixelOffset(psm)==nullptr` 时执行；标准 RT/Z 格式（寻址表非空）走页瓦片网格，配合 R6-5 取整与非对齐 +1 守卫，严格 ⊇ Precise。

**实测证据**（`round3_selfcheck_pages.txt`，4000 轮随机）
- 修复前（上轮记录）：`precisePages=23426 extraPages=22357`（+95.4%）。
- 修复后：`precisePages=23426 extraPages=8113`（+34.6%）；`mismatches(Fast 漏标)=0`；`Precise=79.24ms / Fast=0.95ms`，Fast/Precise=0.01x。

### R6-9（P2）AVX2 探针 OSXSAVE + XGETBV 校验 —— 已具备（复核确认）

**位置**：`ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h:60-103`；调用点 `gs_cpu_backend.cpp:1876-1877`。

**核对结论**：探针在 MSVC/GCC 两分支均已校验 CPUID.7 EBX bit5（AVX2）+ CPUID.1 ECX bit27（OSXSAVE）+ `XGETBV(0) & 0x6 == 0x6`（XMM/YMM 状态已由 OS 保存）。探针结果仅存 `m_cpuAvx2`，**未切任何热路径**；`PS2X_CPU_AVX2=0` 可强制关；默认渲染路径不变。本轮无需追加改动。

### R6-10（P2）VU1 未来接 native 块前的入口守卫补全清单 —— 记录，未改代码

**位置**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:29-63, 1682-1699`。

**本轮状态**：维持既有最小门控钩子（默认 `PS2X_VU1_NATIVE=OFF`，每次 `run()` 一次静态布尔分支，零微指令循环开销）。未来真正接 native 块时需复核：
1. `pipelinesPending()` 覆盖 FMAC/FDIV(Q)/EFU(P)/MAC/CLIP/Status 全部流水；
2. `pc` 8 字节对齐、`maxCycles>0`；
3. native 退出/回滚维持 `FE_TOWARDZERO` 舍入模式。

**自检证据**：`round3_selfcheck_vu1.txt` PASS（16/16 OK，failures=0）。

## 三、后置项（本轮未做，留待下一轮）

> 均保持旧路径 / 默认 OFF，相关特性开关未闭合，不影响当前默认渲染。

1. **DX11 batcher V2**：`PS2X_DX11_BATCHER_V2` 开关，STRIP→LIST 合入；默认仍走现有 `FlushPending`/`BindAndDrawGroup`。
2. **tex_state / HLSL 闭式 swizzle + CLUT 512×1 R32_UINT**：DX11 纹理/CLUT 路径增强。
3. **Q6 双 staging + 双 EVENT 查询非阻塞收割**：Sync/ReadVram/WriteVram/Snapshot/回放比对强制同步。
4. **glhw 后置**：strip/fan/SPRITE 几何展开、深度脏页、纹理增量上传、430→330 自动重试（`PS2X_GL_FORCE_GLSL330` kill-switch 已可用）。
5. **CPU 行级复用解码切换 + AVX2 span 填充**：前置 R6-6 已清；切换与微基准（转换耗时/字节数对比）下一轮做。
6. **CPU↔GPU 回放对比自检**：`gs_compare_selfcheck.cpp`，同一组 GSBatch 逐像素对比 CPU / DX11 / glhw。
7. **非零 fbp 的 GPU RT 双向同步端到端用例**（R6-1 遗留）。
8. **VIF1 path2 / arbiter 守卫头**：落树预留，本轮不接线（FLUSH no-op 即精确语义）。

## 四、本轮自检结果汇总

| 自检 | 产物 | 结果 |
|---|---|---|
| gl_selfcheck3（双 PBO + Mixed-Pull + 非零 base） | `round3_selfcheck_gl3.txt` | PASS（EXIT=0，CASE1/2/3） |
| gl_selfcheck_hw（agx 双 Case） | `round3_selfcheck_hw.txt` | PASS（EXIT=0，CASE1/2） |
| gs_pages_selfcheck（4000 轮） | `round3_selfcheck_pages.txt` | PASS（漏标 0，extraPages 8113） |
| vu1_guards_selfcheck | `round3_selfcheck_vu1.txt` | PASS（16/16） |
| dx11_selfcheck | `round3_selfcheck_dx11.txt` | PASS（HARDWARE 0xb100） |
| gl_selfcheck（WGL 直绘 FBO 回读） | `round3_selfcheck_gl1.txt` | PASS（EXIT=0） |
| ps2EntryRunner `--help` | 终端输出 | EXIT=0（raylib 初始化正常，无崩溃） |

## 五、构建与删除审计

- 四配置 EXIT：A=0、B=0（首次 EXIT=1 为 `rrh` 未声明，修复后增量 0）、C=0、D=0；新增 `warning C` = 0。
- 耗时记录：`round3_rebuild_timing.txt`（round6 段）。
- 删除审计：`git diff --diff-filter=D` 为空，删除文件数 = 0。
- 入库范围：仅本轮明确源码 + 自检源/脚本 + 报告/计时/自检 txt；未跟踪杂物（`01_experience/`、`02_agx/round3|round4/`、`*.obj`、`smoke/shaders/`、`vu1_min.cpp` 等）不纳入提交。
