生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 审视 Round6 改动并核查 PS2 运行时逻辑
[Agent 状态] 核对 vram 块单位换算逻辑
[Agent 状态] 评估 PBO 槽位收割稳定性
[Agent 状态] 校验 xyoffset 状态键与 bbox 扣减一致性
[Agent 状态] 确认深度测试与反深度拒绝规则
[Agent 状态] 审核 DrawStateSig 打包完整性
[Agent 状态] 验证 Fast 脏页估计与 Precise 覆盖关系
[Agent 状态] 检查 CPU 脏行簿记与 AVX2 探测逻辑
[Agent 状态] 评估 VU1 守卫钩子安全性与热路径影响
[思考] 正在审阅分支代码差异以评估更改
模型输出:
### P0 正确性 bug

#### 1. `glhw` 与 `dx11` 对 `fbp`/`zbp` 及 `ReadVram`/`WriteVram` `base` 单位口径直接冲突（相差 32 倍）
- **位置**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp:1305-1306, 1344-1345`
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:433-443`
  - `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h:44, 96, 115`
  - 对照：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:2109`
- **要点**：
  1. `gs_dx11_pages_estimate.h` 的 `EstimateTargetPagesPrecise/Fast` 明确把第一参数按**块单位（256B/块，32 块 = 1 页）**解释（`basePage = baseBlocks >> 5u`、`startByte = baseBlocks * 256u`、直接传给 `GSMem::TargetPixelOffset`）。而 `gs_dx11_backend.cpp:433, 440` 把 `frame.fbp` / `zbuf.zbp` **原样传入未乘 32**。
  2. 反观 `gs_gl_hw_backend.cpp:1303, 1343`，注释称 `EvaluateGlBatch/Present/Clear` 传的是 `fbp * 32u`，并因此把 `ReadVram`/`WriteVram` 的 `base` 也改成了 `base * 32u`。
  3. 但 `GSCpuBackend::WriteVramUnlocked`（`gs_cpu_backend.cpp:2109`）直接把 `base` 传给 `m_writeVramFuncs[psm](m_vram, base, bw, x, y, value)`（即 `GSMem::WriteCT32` 等）。如果 `GSMem` 与 `ReadVram/WriteVram` 的 `base` 本身是**块单位**，那 `glhw` 在 `ReadVram/WriteVram` 乘 `32u` 会在 `base != 0` 时把页号错算 32 倍，导致漏拉 GPU 脏页或错标宿主脏页；同时 `frame.fbp` 若是页单位则 DX11 少乘了 32，若是块单位则 `glhw` 多乘了 32。当前 `selfcheck3`/`selfcheck_hw` 均用 `fbp == 0`，完全掩盖了 32 倍错位。
- **下一步最小修复**：
  1. 核对 `GSFrameReg::fbp` 解码与 `GSMem::TargetPixelOffset`/`ReadCT32` 的入参单位（见文末「仓库既有口径疑问」）。
  2. 统一两处：若 `ReadVram/WriteVram` 的 `base` 已是块单位，回退 `gs_gl_hw_backend.cpp:1306, 1345` 的 `* 32u`（直接传 `base`）；若 `frame.fbp`/`zbuf.zbp` 是页单位，在 `gs_dx11_backend.cpp:433-443` 补乘 `* 32u`（或反之去掉 `glhw` 的 `* 32u`）。
  3. 在 `gl_selfcheck3` 增加一组 `fbp != 0`（如 `fbp = 64` 或 `base != 0`）的 GPU 写 + `ReadVram`/`WriteVram` 校验。

---

### P1 风险

#### 2. PBO 收割槽位 `presentWriteSlot_ ^ 1u` 修复了阻塞模式，但破坏了非阻塞双缓冲流水
- **位置**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp:945-951`
- **要点**：
  - 提交时写入 `presentWriteSlot_` 后翻转，因此：
    - `presentWriteSlot_ ^ 1u` = **本帧刚提交的槽**（GPU 尚未完成）；
    - `presentWriteSlot_` = **上一帧提交的旧槽**（经过 1 帧流水，最可能已就绪）。
  - 改为无条件读 `presentWriteSlot_ ^ 1u` 后：
    - **阻塞模式**（`allowBlockingWait == true`）：正确收割刚提交帧，解决首帧黑屏。
    - **非阻塞模式**（`allowBlockingWait == false`）：每帧只查刚提交的新槽，HD4400 上微秒内未完成即返回 `false`，导致旧槽 `presentWriteSlot_` 的已完成读回永远无人收割（持续回退 CPU 或在下一帧覆盖旧槽时被迫同步等待/泄漏 fence）。
- **下一步最小修复**：
  - 在 `GSGlVram::TryHarvestPresentReadback` 中按 `allowBlockingWait` 分流：
    - `allowBlockingWait == true`：收割最新槽 `presentWriteSlot_ ^ 1u`；若旧槽 `presentWriteSlot_` 仍 `inFlight`，释放其 `fence` 并清零 `inFlight` 避免泄漏。
    - `allowBlockingWait == false`：优先检查旧槽 `presentWriteSlot_`（若 `inFlight` 且 fence 已 signaled 则收割）；仅当旧槽为空时再非阻塞探查 `presentWriteSlot_ ^ 1u`。

#### 3. `glhw` xyoffset 在 bbox 裁剪与 VS uniform 间存在最高 15/16 像素的截断漂移
- **位置**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp:315-316, 394-403`
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp:804-805`
- **要点**：
  - `FlushPendingLocked` 用精确 12.4 定点 `static_cast<float>(k.xyOffX) * (1.0f / 16.0f)`，而 `EvaluateGlBatch` 用了整数右移 `static_cast<float>(ctx.xyoffset.ofx >> 4)`，丢弃了低 4 位小数。
  - 当 `ofx`/`ofy` 带小数（PS2 常见的 `.5` 即 `0x8` 偏移）时，`EvaluateGlBatch` 算出的 `minX`/`minY` 比 VS 实际光栅化坐标偏大最多 `0.9375px`，在 scissor 边缘或 64×32 页边界可能出现**误剔除**或**少标最左/最上一页脏页**。
- **下一步最小修复**：
  - 将 `gs_gl_state.cpp:315-316` 改为 `static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f)` 与 `static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f)`，并在将 `minX/maxX/minY/maxY` 转为整数像素夹紧 scissor 时确认使用 `std::floor`/`std::ceil`（避免向零截断误差）。

#### 4. `DrawStateSig::dimx` 截断为 32 位导致高 32 位抖动矩阵变化漏检；`tex1Pack` 需核对 `mmin` 与 `texa.ta0/ta1`
- **位置**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:119, 183-192`
- **要点**：
  1. PS2 `DIMX` 寄存器是完整的 **64 位**（4×4 矩阵共 16 个 4-bit 槽位，覆盖 bit 0..63）。`s.dimx = static_cast<uint32_t>(batch.state.dimx)` 截断了后两行（DM20..DM33），开启 `dthe` 时若仅后两行变化会发生合批串扰。
  2. `tex1Pack` 打包了 `lcm|mxl|mmag|mtba|l|k`，其中 `k`（有符号 12 位）经 `static_cast<uint16_t>(t1.k)` 再 `uint32_t` 左移 8 位无 UB 且可区分负值，但若 `t1.mxl`/`t1.l` 未掩码且上游带脏高位会污染相邻位；同时 **`t1.mmin`（3 位）未在 `tex1Pack` 中**（需确认 `DrawStateSig` 前文是否已单独存 `mmin`）。
  3. 本轮补了 `texa.aem`，需同步确认 `texa.ta0/ta1`、`clamp`、`tex0` 族是否已在 `DrawStateSig` 前文；以及 `LoadClut` 是否保证先 flush 待绘制批（若不 flush，则 `DrawStateSig` 必须加入 `clutGeneration`）。
- **下一步最小修复**：
  - `gs_dx11_backend.cpp:119, 192` 将 `dimx` 改为 `uint64_t`；对 `mxl & 0x7u`、`l & 0x3u`、`k & 0xFFFu` 显式掩码；核对若 `DrawStateSig` 前文缺 `mmin` 或 `texa.ta0/ta1`，一并补入 `tex1Pack` / `DrawStateSig`。

#### 5. `EstimateTargetPagesFast` 在非页对齐 `baseBlocks`（`baseBlocks % 32 != 0`）或奇数 `fbw`（T8/T4）下不满足 `Fast ⊇ Precise`
- **位置**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h:95-108`
- **要点**：
  1. `basePage = (baseBlocks >> 5u)` 假设 `baseBlocks` 是 32 块（1 页）对齐。若传入非对齐 `baseBlocks`（如 `31`），页内块偏移加 `blockInPage` 会向 `basePage + 1` 进位，此时瓦片循环与行线性兜底都可能漏标 `basePage + 1`。当前 `FRAME`/`ZBUF` 天然页对齐，所以 RT/Z 路径暂不触发，但头文件作为公共估计器存在隐性前提未守卫。
  2. `stridePages = std::max<uint32_t>(1u, (fbw * 64u) / pageW)` 在 T8/T4（`pageW = 128`）且 `fbw` 为奇数时向下取整少算 1 页。
- **下一步最小修复**：
  - 向上取整 `stridePages = std::max<uint32_t>(1u, (fbw * 64u + pageW - 1u) / pageW)`；若 `(baseBlocks & 31u) != 0u`，在瓦片循环里同时置位 `(page + 1u) & (kGSDx11PageCount - 1u)`。

#### 6. CPU 脏行簿记 `SubmitNow` 未扣减 `xyoffset.ofy`，且 `UploadImage` 未标脏（切行级 Present 前的阻断项）
- **位置**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:1920-1938`
- **要点**：
  1. `SubmitNow` 直接对 `batch.vertices[vi].y` 取 min/max，**未减去 `batch.state.context.xyoffset.ofy / 16.0f`**。PS2 实机几乎所有绘制的 `xyoffset.ofy` 都在 ~1900–2048 附近，不扣减会导致脏行全标在 `[1900, 2400]`，实际帧缓冲 `[0, 448]` 全部漏标；此外 `yMax < 0` 时 `std::max(0, y)` 会误标第 0 行，浮点截断 `static_cast<int32_t>` 对 `yMax` 也可能少标 1 行。
  2. `UploadImage`（Host→Local 批量传图/FMV）与 Local→Local 拷贝若不走 `WriteVramUnlocked`，目前没有对 `m_dirtyPresent` 标脏或 `InvalidateAll()`，切换 Present 行级复用后会立刻出残影。
  3. 需确认 `GSCpuDirtyPresentCache` 内部对 `MarkFrameRowsDirty(fbp, ...)` 与 `MarkSinglePixelDirty(psm, base, ...)` 的 `fbp`/`base` 单位换算一致。
- **下一步最小修复**（可后置，**前置条件**：必须在切换 Present 行级解码复用之前修完）：
  - 在 `SubmitNow` 中先扣减 `ofy = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f)`，用 `floor(yMin)`/`ceil(yMax)` 并按 `scissor.y0..y1` 裁剪（`yMax < scY0 || yMin > scY1` 直接跳过）；在 `UploadImage` 与 Local→Local 写入路径补 `MarkFrameRowsDirty` 或 `InvalidateAll()`。

#### 7. 自检覆盖缺口中存在已放行 GPU 路径（纹理采样/ABE/SPRITE 需确认）
- **位置**：`dx11_work/03_impl/smoke/gl_selfcheck3.cpp`, `gl_selfcheck_hw.cpp`；对照 `gs_gl_state.cpp:354, 392`, `gs_gl_hw_backend.cpp:807`
- **要点**：
  - **已安全拒绝回退 CPU 的缺口**：ZTST 深度测试与深度写入（`glhw` 与 `dx11` 均拒绝 `!zmask || ztst != 1`）、DX11 索引纹理 T8/T4/CSM2（§D 明确默认关）。
  - **仍放行或需核验的缺口**：
    1. `gs_gl_state.cpp:392` 存在 `const uint32_t vCount = isSprite ? 2u : 3u`，而 §D 称 glhw 的 strip/fan/SPRITE 顶点展开未合入——若 `EvaluateGlBatch` 当前未拒绝 `SPRITE`，2 顶点直出会导致静默丢图元（需核实 `EvaluateGlBatch` 开头是否仍拒绝 `SPRITE`）。
    2. `gs_gl_hw_backend.cpp:807` 已接线 `u.tme` / `u.texPathKind`，`gs_gl_shaders.cpp:351` 探测了 `supportsDualSourceBlend_`，说明纹理采样与 ABE 混合在 glhw 属于潜在放行路径，但现有 4 套 harness 均未覆盖。
- **下一步最小修复**：
  - 核实 `EvaluateGlBatch` 对 `SPRITE`/带纹理/ABE 的放行开关，若已放行则在 `gl_selfcheck3` 增补非零 `xyoffset`、非零 `fbp`、CT32 纹理采样与 ABE 混合用例。

---

### P2 性能或口径

#### 8. `EstimateTargetPagesFast` 无条件附加行线性兜底导致脏页过标近 1 倍（HD4400 UMA 带宽浪费）
- **位置**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h:113-117`；实测 `round3_selfcheck_pages.txt`
- **要点**：
  - 自测显示 `precisePages=23426, extraPages=22357`（过标 **+95.4%**）。根因是即使 `GSMem::TargetPixelOffset(psm) != nullptr`（所有标准 RT/Z 格式），`Fast` 仍无条件 OR 入整行宽 `fbw * 64 * bpp` 的线性页区间。在 i3-4170 + HD4400 + DDR3-1333（~20.8GB/s UMA）口径下，这会让 GPU↔CPU 脏页同步量接近翻倍。
- **下一步最小修复**：
  - 仅在 `GSMem::TargetPixelOffset(psm) == nullptr` 时执行 113–117 行的行线性兜底；标准 PSM 走页瓦片网格（配合 #5 的向上取整与非页对齐 `+1` 守卫）即可严格满足 `Fast ⊇ Precise` 且大幅压低 `extraPages`。

#### 9. `PS2X_CPU_AVX2` 探测默认值与 OSXSAVE 校验提醒
- **位置**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:1876-1877`
- **要点**：
  - 当前 `m_cpuAvx2` 仅做探针存储，尚未切换任何热路径，默认行为不变且无空指针风险。
  - 建议确认 `ProbeCpuAvx2Support()` 同时校验了 CPUID AVX2 + OSXSAVE + `XGETBV(0) & 0x6 == 0x6`；未来真正启用 AVX2 span 填充时，功能切换开关需遵守 §0 红线默认 OFF。

#### 10. VU1 未来接 native 块前的入口守卫补全清单（当前无开销）
- **位置**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1682-1699`
- **要点**：
  - 当前默认 OFF 时每次 `run()` 仅一次静态布尔分支（不在微指令内循环），零热路径开销。
  - 未来真正接 native 块时，除已采样的 `xgkick.active / branchPending / ebit / stopRequested / haltAfterDelaySlot` 与 `!pipelinesPending()` 外，需确认：`pipelinesPending()` 覆盖 FMAC/FDIV(Q)/EFU(P)/MAC/CLIP/Status 全部流水；检查 `pc` 8 字节对齐与 `maxCycles > 0`；native 块退出/回滚时维持 `FE_TOWARDZERO` 舍入模式。

---

### 仓库既有口径疑问

- **`GSFrameReg::fbp` / `GSZbufReg::zbp` 与 `ReadVram`/`WriteVram` `base` 的单位**：
  - 本轮 diff 中，`glhw` 明确按「`fbp` 与 `base` 均为页单位，传入 `ComputeGsPagesForRect` 前乘 `32u` 转块单位」编写（`gs_gl_hw_backend.cpp:1306, 1345`）；
  - 同仓库 `dx11` 则按「`frame.fbp` / `zbuf.zbp` 已是块单位，直接传入 `EstimateTargetPagesPrecise/Fast(baseBlocks, ...)` 做 `>> 5u` 和 `* 256u`」编写（`gs_dx11_backend.cpp:433-443`、`gs_dx11_pages_estimate.h:96, 115`）；
  - `gs_cpu_backend.cpp:2109` 直接将 `WriteVram` 的 `base` 透传给 `m_writeVramFuncs[psm]`。
  - 请以仓库 `GSFrameReg` 解码处、`ComputeGsPagesForRect` 实现以及 `GSMem::TargetPixelOffset`/`WriteCT32` 的真实定义为准统一口径，避免 `fbp != 0` 或 `base != 0` 时出现 32 倍错位。

---

### §D 可后置清单复核

§D 所列后置项整体合理，未发现被误降级的 P0 阻断：
- **DX11 batcher / tex_state / 双 staging PBO / CPU↔GPU 回放比对**：默认走旧路径且相关特性开关均 OFF，后置合理。
- **glhw strip/fan/SPRITE 展开、深度脏页、纹理增量上传、430→330 自动重试**：只要 `EvaluateGlBatch` 对未实现拓扑/深度保持拒绝回退 CPU、且 `PS2X_GL_FORCE_GLSL330=1` kill-switch 可用，后置合理。
- **CPU 脏行复用解码切换、AVX2 span 填充**：后置合理（切换前须先修 #6）。
- **VIF1 守卫头落树不接线、禁止无 worker 自旋**：符合单线程同步精确语义，后置合理。

---

### agx 确认通过

- **glhw 阻塞模式 Present 兜底与设备丢失粘性失活**（`gs_gl_hw_backend.cpp:1148-1159, 1320-1323`）：阻塞模式 PBO 未收割前先 `PullGpuPagesToHost(dispPages)` 再委托 CPU，MakeCurrent 失败统一走 `OnDeviceLostLocked`，闭环正确。
- **glhw 深度门统一收紧**（`gs_gl_state.cpp:354`）：仅放行 `zmask == true && (!zte || ztst == 1u)`，对齐仓库 DX11 eval 极性，反深度归一化前绝不放行 `GEQUAL(2)/GREATER(3)/NEVER(0)`，保守正确。
- **glhw `GSGlBatchKey` 补齐 `xyOffX/xyOffY`**（`gs_gl_state.h:113-114`, `gs_gl_state.cpp:222, 445-446`）：防不同 xyoffset 错误合批，与 `FlushPendingLocked` uniform 传值接线正确（仅需同步修正 `EvaluateGlBatch` 的 `>> 4` 截断）。
- **glhw GLSL 330 kill-switch**（`gs_gl_shaders.cpp:355-364`）：`PS2X_GL_FORCE_GLSL330=1` 初始化期生效、零热路径开销，符合保留回退红线。
- **DX11 `DrawStateSig` 主体字段补齐**（`gs_dx11_backend.cpp:115-119, 177-193`）：补齐 `aref/datm/aem/colclamp/xyOffX/xyOffY/fogPack/ctxt` 且 `operator==` 与 `MakeDrawStateSig` 同步（仅需将 `dimx` 升为 `uint64_t` 并核对 `mmin`/`texa.ta0/ta1`）。
- **DX11 脏页估计拆分与 4000 轮随机自检框架**（`gs_dx11_pages_estimate.h`, `gs_pages_selfcheck.cpp`）：`config_.preciseDirtyPages` 开关切换清晰，自检实测 `mismatches=0`、`Fast/Precise=0.01x`（82.84ms → 1.09ms）。
- **CPU AVX2 运行时 CPUID 探针**（`gs_cpu_backend.cpp:1876-1877`）：不使用 `-march=native`，保留 `PS2X_CPU_AVX2=0` 关断入口，不改变默认渲染路径。
- **VU1 入口守卫最小门控钩子**（`ps2_vu1_core.cpp:29-63, 1682-1699`）：默认 OFF（`PS2X_VU1_NATIVE`），一次解析、实时采样权威状态无冗余副本、当前恒落回精确解释器且不引入 UndoLog 开销，16 项自检全过。
- **HD4400 真机自检闭环**（`round3_selfcheck_gl3.txt` / `round3_selfcheck_hw.txt`）：PureGPU-PBO 与 Mixed-Pull 双 Case 在 GL 4.30（Build 20.19.15.4531）上 `Present` / `ReadVram` / `GSMem::ReadCT32` 三处像素完全一致。
WebChannel 会话已建立并关闭 (SID=lfm_Lj...s3Kw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d4aad6db2668f2b2 requestId=r_d331881cea673f95 responseId=rc_2a0f7e6a71c5bb0c
生成遥测: 出 4.6K tok · 解码 43.6 t/s (峰值 150) · 端到端 20.1 t/s · 首字 121.4s · 总 228.3s
