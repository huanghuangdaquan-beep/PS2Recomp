# round6 审查裁决摘要（agx Neon High，新会话）

## 会话坐标与模型核对

- 会话：`conversationId=c_d4aad6db2668f2b2`；`requestId=r_d331881cea673f95`；`responseId=rc_2a0f7e6a71c5bb0c`
- 回执头：`生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY`；末尾 `实际响应模型: Neon High`；`生成遥测: 出 4.6K tok · 解码 43.6 t/s · 端到端 20.1 t/s · 首字 121.4s · 总 228.3s`
- 核对结果：Neon(pro) 配置命中、实际响应模型 Neon；**无 Hydrogen / Flash-Lite / flash_lite**；围栏闭合、遥测齐全；回执未截断，无需续段（无 `round6_reply_02r.md`）。
- 回执原文：`dx11_work/03_impl/agx_review/round6_reply.md`（11686 字节）；送审材料：`round6_prompt.md`（含 `git diff 83bb8bf..HEAD --stat`、ps2xRuntime 源码 diff、6 份真实自检输出）。
- 送审范围：提交 `16c5419`、`976a2a2`；基线 `83bb8bf`；分支 `feat/dx11-gs-backend`。
- 裁决口径：P0 正确性 bug（黑帧/残影/错色/越界/状态串扰）；P1 风险（特定 PSM/拓扑/边界或回退/生命周期问题）；P2 性能/口径。每条给 文件:行 + agx 原话要点 + 下一步最小修复。

---

## 一、必须改（P0 / 阻断性 P1）

### R6-1（P0，待核口径）fbp/zbp 与 ReadVram/WriteVram `base` 单位在 glhw 与 DX11 间冲突，相差 32 倍
- **位置**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp:1305-1306, 1344-1345`（ReadVram/WriteVram `base * 32u`）
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:433-443`（estimate 直接传 `frame.fbp` / `zbuf.zbp`，未乘 32）
  - `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h:44, 96, 115`（按块单位解释：`basePage=baseBlocks>>5`、`startByte=baseBlocks*256`）
  - 对照：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:2109`（`base` 透传给 GSMem 写函数）
- **agx 原话要点**：estimate 头文件第一参数按块单位（256B/块，32 块=1 页）解释；DX11 把 `fbp/zbp` 原样传入未乘 32；glhw 又把 Read/WriteVram 的 `base` 乘 32。若 GSMem 与 Read/WriteVram 的 `base` 本身已是块单位，glhw 在 `base!=0` 时把页号错算 32 倍，漏拉 GPU 脏页或错标宿主脏页；`selfcheck3/selfcheck_hw` 均用 `fbp==0`，完全掩盖 32 倍错位。
- **我方源码核对（2026-12-21）**：`GSFrameReg::fbp`/`zbuf.zbp` 存的是**页单位**（`gs_frontend.cpp:1383/1393`，9 位掩码）；CPU 侧用 `GSInternal::framePageBaseToBlock(fbp) = fbp << 5u` 转块单位（`ps2_gs_common.h:42-45`）；GSMem `PixelOffset`/`WriteCT32` 的 `bp/block` 为**块单位**（`block>>5` 取页、`block&0x1F` 取页内块，见 `ps2_gs_psmct32.h:30-33`）；CPU `WriteVramUnlocked` 把 `base` 直传 GSMem 块单位函数。即：fbp 必须 ×32 再进 estimate；Read/WriteVram 的 `base` 单位须以后端契约（与 CPU 一致的块单位）为准，再判断 glhw 的 ×32 是补正还是过换算。
- **下一步最小修复**：
  1. 先核实 `GS::ReadVram/WriteVram` 上游调用方传入的 `base` 是页还是块，统一后端契约（建议与 CPU 一致：块单位）。
  2. 口径定了之后两边对齐：块单位路径去掉 glhw Read/WriteVram 的 ×32（或保留并把 DX11 estimate 入口补 `*32u`）；不得一处按页、一处按块。
  3. 补一组 `fbp != 0`（如 `fbp=64`）的 GPU 写 + `ReadVram/WriteVram` 自检用例，消除当前 fbp=0 掩盖。

### R6-2（P1）PBO 收割槽位 `^1u` 修好了阻塞模式，但破坏非阻塞双缓冲流水
- **位置**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp:945-951`（提交侧 `:899` 写 `presentWriteSlot_`、`:929` 翻转）
- **agx 原话要点**：提交写入 `presentWriteSlot_` 后翻转，`^1u` 是本帧刚提交（GPU 未完成）的槽；`presentWriteSlot_` 是上一帧旧槽（流水 1 帧后最可能就绪）。无条件读 `^1u` 后，阻塞模式正确；非阻塞模式每帧只查刚提交的新槽，HD4400 上微秒内未完成即返回 false，旧槽已完成读回永远无人收割（持续回退 CPU，或下一帧覆盖旧槽时被迫同步等待 / fence 泄漏）。
- **下一步最小修复**：按 `allowBlockingWait` 分流——阻塞：收割 `^1u`，旧槽若仍 `inFlight` 释放 fence 清零防泄漏；非阻塞：先查旧槽 `presentWriteSlot_`（fence 已 signaled 则收割），旧槽为空再非阻塞探查 `^1u`。

### R6-3（P1）xyoffset 在 bbox 裁剪与 VS uniform 间存在最高 15/16 像素截断漂移
- **位置**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp:315-316, 394-403`；`gs_gl_hw_backend.cpp:804-805`
- **agx 原话要点**：uniform 用精确 12.4 定点 `float(k.xyOffX)*(1/16.0f)`；准入侧却用整数右移 `ctx.xyoffset.ofx >> 4`，丢低 4 位小数。`ofx/ofy` 带小数（PS2 常见 `.5` 即 `0x8`）时，准入算出的 minX/minY 比 VS 实际光栅化坐标偏大最多 0.9375px，scissor 边缘或 64×32 页边界可能误剔除、或少标最左/最上一页脏页。
- **下一步最小修复**：`gs_gl_state.cpp:315-316` 改为 `float(ctx.xyoffset.ofx)*(1/16.0f)` / `ofy` 同口径；bbox 转整数像素夹紧 scissor 时用 `std::floor`/`std::ceil`，避免向零截断。

### R6-4（P1）`DrawStateSig::dimx` 截成 32 位；`tex1Pack` 缺 `mmin`、掩码与 texa/ta0/ta1 待核
- **位置**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:119, 183-192`
- **agx 原话要点**：PS2 `DIMX` 是完整 64 位（4×4 矩阵 16 个 4-bit 槽，覆盖 bit0..63）；`static_cast<uint32_t>(batch.state.dimx)` 截断后两行（DM20..DM33），开 `dthe` 时仅后两行变化会发生合批串扰。`tex1Pack` 的 `k`（有符号 12 位）移位可区分负值，但 `mxl/l` 未掩码时上游脏高位会污染相邻位；`t1.mmin`（3 位）未入包；还需确认 `texa.ta0/ta1`、`clamp`、tex0 族是否已在签名前文，以及 `LoadClut` 是否先 flush 待绘制批（否则签名须加 `clutGeneration`）。
- **我方核对**：`batch.state.dimx` 源类型为 `uint64_t`（`gs_types.h:241`、`gs_frontend.h:20`），截断属实。
- **下一步最小修复**：`dimx` 改 `uint64_t`；`mxl & 0x7u`、`l & 0x3u`、`k & 0xFFFu` 显式掩码；前文缺 `mmin`/`texa.ta0/ta1` 则一并补入签名或 `tex1Pack`；核对 CLUT 失效序号是否需要入键。

### R6-5（P1）Fast 脏页估计在非页对齐 `baseBlocks` 或奇数 `fbw`（T8/T4）下可能不满足 `Fast ⊇ Precise`
- **位置**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h:95-108`
- **agx 原话要点**：`basePage = baseBlocks>>5` 假设 32 块（1 页）对齐；非对齐 `baseBlocks`（如 31）页内块偏移向 `basePage+1` 进位，瓦片循环与行线性兜底都可能漏标 `basePage+1`（当前 FRAME/ZBUF 天然页对齐暂不触发，公共估计器隐性前提未守卫）。`stridePages = max(1, (fbw*64)/pageW)` 在 T8/T4（pageW=128）且 `fbw` 奇数时向下取整少算 1 页。
- **下一步最小修复**：`stridePages` 向上取整 `(fbw*64 + pageW - 1u)/pageW`；`(baseBlocks & 31u) != 0` 时瓦片循环同时置位 `(page+1u) & (kGSDx11PageCount-1u)`。

### R6-6（P1，前置阻断）CPU 脏行簿记 `SubmitNow` 未扣 xyoffset；`UploadImage`/Local→Local 拷贝未标脏
- **位置**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:1920-1938`；另见 `:2110-2111`、`:4111-4114`
- **agx 原话要点**：`SubmitNow` 直接对 `vertices[vi].y` 取 min/max，未减 `xyoffset.ofy/16.0f`；PS2 实机 `ofy` 多在 ~1900–2048，不扣减会把脏行全标在 `[1900,2400]`，实际帧缓冲 `[0,448]` 全漏标；`yMax<0` 时 `max(0,y)` 误标第 0 行，浮点截断 `int32` 也可能少标 1 行。`UploadImage`（Host→Local 批量传图/FMV）与 Local→Local 拷贝若不走 `WriteVramUnlocked`，目前不对 `m_dirtyPresent` 标脏或 `InvalidateAll()`，切行级复用后立刻出残影。另需确认 `MarkFrameRowsDirty`/`MarkSinglePixelDirty` 的 `fbp/base` 单位与 estimate 一致。
- **下一步最小修复**（切 Present 行级解码复用**之前**必须修完）：先扣 `ofy = float(ofy)*(1/16.0f)`，用 `floor(yMin)/ceil(yMax)` 并按 `scissor.y0..y1` 裁剪（`yMax<scY0 || yMin>scY1` 直接跳过）；`UploadImage` 与 Local→Local 写入路径补 `MarkFrameRowsDirty` 或 `InvalidateAll()`。

### R6-7（P1）自检覆盖缺口中存在已放行 GPU 路径，需核验 SPRITE/纹理采样/ABE 是否真的被拒绝
- **位置**：`dx11_work/03_impl/smoke/gl_selfcheck3.cpp`、`gl_selfcheck_hw.cpp`；对照 `gs_gl_state.cpp:354, 392`、`gs_gl_hw_backend.cpp:807`、`gs_gl_shaders.cpp:351`
- **agx 原话要点**：已安全拒绝回退 CPU 的缺口——ZTST 深度测试/写入（glhw 与 dx11 均拒 `!zmask || ztst!=1`）、DX11 索引纹理 T8/T4/CSM2（§D 默认关）。仍放行或需核验：`gs_gl_state.cpp:392` 存在 `vCount = isSprite ? 2u : 3u`，若准入未拒绝 SPRITE，2 顶点直出会静默丢图元；`u.tme/texPathKind` 已接线、`supportsDualSourceBlend_` 已探测，纹理采样与 ABE 在 glhw 属潜在放行路径，4 套 harness 均未覆盖。
- **下一步最小修复**：核实 `EvaluateGlBatch` 对 SPRITE/带纹理/ABE 的放行开关；已放行则在 `gl_selfcheck3` 增补非零 xyoffset、非零 fbp、CT32 纹理采样与 ABE 混合用例；未实现拓扑维持拒绝回退 CPU。

---

## 二、建议改（P2 性能 / 口径，不阻断当前默认路径）

### R6-8（P2）Fast 无条件附加行线性兜底，脏页过标近 1 倍（UMA 带宽浪费）
- **位置**：`gs_dx11_pages_estimate.h:113-117`；实测 `round3_selfcheck_pages.txt`（precisePages=23426，extraPages=22357，+95.4%）
- **agx 原话要点**：即使 `TargetPixelOffset(psm)!=nullptr`（所有标准 RT/Z 格式），Fast 仍无条件 OR 入整行宽 `fbw*64*bpp` 线性页区间；i3-4170+HD4400+DDR3-1333（~20.8GB/s）口径下 GPU↔CPU 脏页同步量接近翻倍。
- **下一步最小修复**：仅在 `TargetPixelOffset(psm)==nullptr` 时走 113–117 行线性兜底；标准 PSM 走页瓦片网格（配合 R6-5 取整与非对齐 +1 守卫）即可严格 ⊇ Precise 并大幅压低 extraPages。

### R6-9（P2）AVX2 探针默认值与 OSXSAVE 校验提醒
- **位置**：`gs_cpu_backend.cpp:1876-1877`
- **agx 原话要点**：当前 `m_cpuAvx2` 仅做探针存储，未切任何热路径，默认行为不变、无空指针风险。建议确认 `ProbeCpuAvx2Support()` 同时校验 CPUID AVX2 + OSXSAVE + `XGETBV(0) & 0x6 == 0x6`；未来真正启用 AVX2 span 填充时，功能切换开关遵守 §0 红线默认 OFF。

### R6-10（P2）VU1 未来接 native 块前的入口守卫补全清单（当前零开销）
- **位置**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1682-1699`（钩子静态解析 `:29-63`）
- **agx 原话要点**：默认 OFF 时每次 `run()` 仅一次静态布尔分支（不在微指令循环内），零热路径开销。未来真正接 native 块时，除已采样的 `xgkick.active/branchPending/ebit/stopRequested/haltAfterDelaySlot` 与 `!pipelinesPending()` 外，需确认：`pipelinesPending()` 覆盖 FMAC/FDIV(Q)/EFU(P)/MAC/CLIP/Status 全部流水；检查 `pc` 8 字节对齐与 `maxCycles>0`；native 退出/回滚维持 `FE_TOWARDZERO` 舍入模式。

---

## 三、可后置（§D 清单复核，agx 确认降级合理）

- **DX11 batcher / tex_state / 双 staging PBO / CPU↔GPU 回放比对**：默认走旧路径、相关特性开关均 OFF，后置合理。
- **glhw strip/fan/SPRITE 展开、深度脏页、纹理增量上传、430→330 自动重试**：只要准入对未实现拓扑/深度保持拒绝回退 CPU、`PS2X_GL_FORCE_GLSL330=1` kill-switch 可用，后置合理（但 R6-7 要求先核验 SPRITE/纹理/ABE 当前到底是否放行）。
- **CPU 脏行复用解码切换、AVX2 span 填充**：后置合理，切换前须先修 R6-6。
- **VIF1 守卫头落树不接线、禁止无 worker 自旋**：符合单线程同步精确语义，后置合理。

---

## 四、agx 确认通过（本轮已落地且口径正确）

1. **glhw 阻塞模式 Present 兜底 + 设备丢失粘性失活**（`gs_gl_hw_backend.cpp:1148-1159, 1320-1323`）：阻塞模式 PBO 未收割前先 `PullGpuPagesToHost(dispPages)` 再委托 CPU；MakeCurrent 失败统一走 `OnDeviceLostLocked`，闭环正确。
2. **glhw 深度门统一收紧**（`gs_gl_state.cpp:354`）：仅放行 `zmask==true && (!zte || ztst==1u)`，对齐仓库 DX11 eval 极性；反深度归一化前绝不放行 GEQUAL(2)/GREATER(3)/NEVER(0)，保守正确。
3. **glhw `GSGlBatchKey` 补齐 `xyOffX/xyOffY`**（`gs_gl_state.h:113-114`、`gs_gl_state.cpp:222, 445-446`）：防不同 xyoffset 错误合批；与 `FlushPendingLocked` uniform 传值接线正确（仅需同步修 R6-3 的 `>>4` 截断）。
4. **glhw GLSL 330 kill-switch**（`gs_gl_shaders.cpp:355-364`）：`PS2X_GL_FORCE_GLSL330=1` 初始化期生效、零热路径开销，符合保留回退红线。
5. **DX11 `DrawStateSig` 主体字段补齐**（`gs_dx11_backend.cpp:115-119, 177-193`）：补齐 `aref/datm/aem/colclamp/xyOffX/xyOffY/fogPack/ctxt`，`operator==` 与 `MakeDrawStateSig` 同步（仅需按 R6-4 把 `dimx` 升 `uint64_t` 并核对 `mmin`/`texa.ta0/ta1`）。
6. **DX11 脏页估计拆分 + 4000 轮随机自检框架**（`gs_dx11_pages_estimate.h`、`gs_pages_selfcheck.cpp`）：`config_.preciseDirtyPages` 开关切换清晰；自检 `mismatches=0`、`Fast/Precise=0.01x`（82.84ms → 1.09ms）。
7. **CPU AVX2 运行时 CPUID 探针**（`gs_cpu_backend.cpp:1876-1877`）：不用 `-march=native`，保留 `PS2X_CPU_AVX2=0` 关断入口，不改变默认渲染路径。
8. **VU1 入口守卫最小门控钩子**（`ps2_vu1_core.cpp:29-63, 1682-1699`）：默认 OFF（`PS2X_VU1_NATIVE`），一次解析、实时采样权威状态无冗余副本；当前恒落回精确解释器、不引入 UndoLog 开销；16 项自检全过。
9. **HD4400 真机自检闭环**（`round3_selfcheck_gl3.txt` / `round3_selfcheck_hw.txt`）：PureGPU-PBO 与 Mixed-Pull 双 Case 在 GL 4.30（Build 20.19.15.4531）上 `Present` / `ReadVram` / `GSMem::ReadCT32` 三处像素完全一致。

---

## 五、遗留口径疑问（未在本轮闭环，交下一轮按仓库源码裁定）

- **`GSFrameReg::fbp` / `GSZbufReg::zbp` 与 ReadVram/WriteVram `base` 的单位**：glhw 按「fbp 与 base 均页单位，进 `ComputeGsPagesForRect` 前 ×32u 转块」编写；DX11 按「fbp/zbp 已是块单位，直传 estimate 做 `>>5`/`*256`」编写；CPU `WriteVramUnlocked` 直传 `base` 给 GSMem。须以 `GSFrameReg` 解码处、`ComputeGsPagesForRect` 实现、`GSMem::TargetPixelOffset/WriteCT32` 真实定义为准统一口径，避免 fbp≠0 或 base≠0 时 32 倍错位（详见 R6-1）。
