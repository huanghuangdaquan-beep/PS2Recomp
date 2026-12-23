生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 审查 DX11 后端异步回读与 CLUT 实现
[Agent 状态] 评估 982 差异像素根因与优化
[Agent 状态] 验证异步回读竞态处理一致性
[Agent 状态] 复核 CLUT 寄存器解码口径
[Agent 状态] 补充 harness 覆盖测试用例
[思考] 审阅代码审查日志以进行技术审计
模型输出:
### 逐条裁决（R7-1 ~ R7-11）

#### R7-1 [P0] `Present()` 异步回读后无条件清 `gpuWroteSinceSync_ = false`，导致后续 `Sync()` 跳过排干在途异步槽与离屏脏页
- **判定**：P0 正确性 bug；`asyncPull=1`（或 `regionPresentPull=1` 留有离屏脏页）下，`Present()` 之后的 `Sync()` 会漏拉在途槽与未回拷脏页。
- **证据**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:667-681`（`Present` 走 `PullGpuMaskedAsync`/`PullGpuAsync` 后直接执行 `gpuWroteSinceSync_ = false;`）；`gs_dx11_backend.cpp:644-650`（`Sync` 仅在 `gpuWroteSinceSync_` 为真时才调用 `vram_->PullGpu()`）。
- **建议改动**：
  1. `Sync()` 同步拉取条件改为 `gpuWroteSinceSync_ || vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()`；
  2. `Present()` 仅在 `!useAsyncPull && !config_.regionPresentPull`（或确认 `!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty()`）时才清 `gpuWroteSinceSync_ = false`。
- **优先级**：P0

#### R7-2 [P0] `BeginTransfer(dir=0)` / `UploadImage` 未先 `PullGpu()` 即 `HostNewer().setAll()`，`asyncPull=1` 下 `PushGpu()` 会用旧 `hostVram_` 覆写并作废在途显示页
- **判定**：P0 正确性 bug；Host→Local 传输标全盘 `hostNewer_` 并在随后 `PushGpu()` 推整块 4MiB 兼剔除所有在途槽页位，会静默擦除上一帧尚未收割的 GPU 显示页（以及 `regionPresentPull=1` 保留的离屏 GPU 脏页）。
- **证据**：`gs_dx11_backend.cpp:584-596`（`BeginTransfer` 仅对 `direction == 1u || 2u` 调 `PullGpu()`，对 `direction == 0u` 直接 `HostNewer().setAll()`）；`gs_dx11_backend.cpp:601-608`（`UploadImage` 直接 `HostNewer().setAll()`）；`gs_dx11_vram.cpp:225-236`（`PushGpu()` 按 `hostNewer_` 整块上传并执行 `slots_[i].pages.clearBits(hostNewer_)`）。
- **建议改动**：在 `BeginTransfer(dir == 0u)` 与 `UploadImage` 执行 `HostNewer().setAll()` 前，若 `vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()`，先调用 `vram_->PullGpu()` 并补 `!device_->Ready() → OnDeviceLost` 检查；后续可改为按传输矩形精确标脏 `hostNewer_` 页集（前置条件：确认 `GSTransferCommand` 传输矩形与 swizzle 页估计复用同一口径）。
- **优先级**：P0

#### R7-3 [P0] CSM2 与 CSM1 共用 `currentSlot_` / `clutSlotCursor_`，CSM2 绘制后切回 CSM1（`CLD=0` 或 `CLD=4/5` 缓存命中）会错采 CSM2 临时槽
- **判定**：P0 正确性 bug；一次 CSM2 绘制推进 `currentSlot_` 与 `clutSlotCursor_` 后，后续未重发 CLUT 加载的 CSM1 图元会读到 CSM2 临时行而非持久化 `shadowClut_`。
- **证据**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp:248-262`（`!shouldLoad` 返回 `currentSlot_`）；`gs_dx11_clut_state.cpp:347-349`（`EnsureCsm2ForDraw` 推进 `currentSlot_` 上传 CSM2 临时行）；`gs_dx11_backend.cpp:461-480`（CSM2 写回 `clutSlotCursor_ = drawClutSlot`，后续 CSM1 `Submit` 直接取 `clutSlotCursor_`）。
- **建议改动**：在 `GSDx11ClutState` 内独立维护 `csm1Slot_` / `csm1Epoch_`（仅 CSM1 `LoadClut` 上传时更新），`LoadClut` 在 `!shouldLoad` 时返回 `csm1Slot_` / `csm1Epoch_`；`Submit` 对 `gs.tex0.csm == 0u` 的索引图元显式绑定 `clutState_->Csm1Slot()` / `Csm1Epoch()`；并在 `UploadClutRow(slot, ...)` 发生回绕覆写 `csm1Slot_` 时将 `csm1Slot_` 重传至新槽（避免被大量 CSM2 覆写）。
- **优先级**：P0

#### R7-4 [P0] DX11 GPU 放行用例（A/B/C）均出现 982/65536 像素差异且首差异 `(76,100)` 位于三角形外部
- **判定**：P0 正确性 bug；首差异偏离三角形左边界 24 像素且差异数大于三角形面积（≈800），明确排除“边覆盖规则差异”与“纹理/CLUT 差异”，属 DX11 UAV 路径坐标映射或 CT32 VRAM swizzle 寻址缺陷（完整分析见“982 像素专项判定”）。
- **证据**：§C.1/C.2/C.3 中 `A_Solid`、`B_Textured_CT32`、`C_T8_CLUT`（开启 CLUT 开关时）均为 `accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF`，而 §C.4 同几何 GL 对照为 `diff=0/65536 -> PASS`。
- **建议改动**：保持所有新默认开关为 0；按专项节 (d) 先加坐标分布与像素原值探针定位 VS/VP 变换与 PS CT32 地址计算偏差后再修复。
- **优先级**：P0

#### R7-5 [P1] CSM2 备忘录未处理 `clutTex_` 环形槽回绕覆写
- **判定**：P1 风险；同 `vramWriteEpoch` 内若连续执行 `clutSlots_` 次 CSM1 加载导致 `currentSlot_` 回绕覆写 `csm2MemoSlot_`，下一次同参数 CSM2 绘制会命中过期备忘录并采到 CSM1 调色板。
- **证据**：`gs_dx11_clut_state.cpp:318-331`（`EnsureCsm2ForDraw` 命中仅比对 `vramWriteEpoch` 与寄存器字段）；`gs_dx11_clut_state.cpp:204-220`（`UploadClutRow` 写 `slot` 时未失效指向同槽的 `csm2MemoValid_`）。
- **建议改动**：在 `UploadClutRow(uint32_t slot, ...)` 顶部加入 `if (csm2MemoValid_ && slot == csm2MemoSlot_) csm2MemoValid_ = false;`。
- **优先级**：P1

#### R7-6 [P1] `Submit` 内两处 `PullGpu()` 漏检设备粘性丢失；`ConsumeLocalToHostBytes` / `ReadVram` / `SnapshotVram` 回拷前未先 `FlushPending()`
- **判定**：P1 风险；CSM2 预检与 CLUT 失败回退路径发生设备丢失时不会即时触发 `OnDeviceLost`；若调用方在未显式 `Flush()` 时调用 `ConsumeLocalToHostBytes` / `ReadVram` / `SnapshotVram`，队列中未提交的 `pending_` 图元会漏出结果。
- **证据**：`gs_dx11_backend.cpp:473-475`（CSM2 预检 `vram_->PullGpu()` 后缺 `!device_->Ready()` 检查）；`gs_dx11_backend.cpp:490-491`（CLUT 回退 `vram_->PullGpu()` 后缺检查）；`gs_dx11_backend.cpp:712, 725, 760`（三处均无 `FlushPending()`）。
- **建议改动**：在 `gs_dx11_backend.cpp:474` 与 `491` 后补 `if (device_ && !device_->Ready()) OnDeviceLost(...);`；在 `ConsumeLocalToHostBytes` 入口补 `FlushPending()`；对 `const` 方法 `ReadVram`/`SnapshotVram`，若接口契约不保证上游先 `Flush`，通过内部可写辅助或将 `pending_` 刷新纳入锁内逻辑。
- **优先级**：P1

#### R7-7 [P1] `asyncPull=1` 与 `EnsureIndexedTexSrv` 存在在途槽读竞态
- **判定**：P1 风险；`submitCopyToSlot` 入队即清 `gpuColor_/gpuZ_`，若随后索引纹理恰好采样该在途页，`hwEvaluate` 不会报 `TexHwOwnedOverlap`，`EnsureIndexedTexSrv` 将从 `hostVram_` 读到尚未收割的旧数据。
- **证据**：`gs_dx11_vram.cpp:293-294`（入队清 `gpuColor_/gpuZ_`）；`gs_dx11_eval.cpp:289-291`（仅检查 `ctx.gpuColorPages.unionWith(ctx.gpuZPages)`）；`gs_dx11_clut_state.cpp:458-466`（直接读 `hostVram_`）。
- **建议改动**：在 `GSDx11Vram` 增加 `InFlightPages()` 返回所有 `inFlight` 槽的页集并集；在 `Submit` 索引纹理分支调用 `EnsureIndexedTexSrv` 前，若 `EstimateTexPages(...)` 与 `vram_->InFlightPages()` 相交则先同步 `vram_->PullGpu()`（并检查设备丢失）。
- **优先级**：P1

#### R7-8 [P1] `dx11_compare_selfcheck.cpp` 初态全 0、未校验 `SnapshotVram`、未区分 `FALLBACK` 与 `PASS` 且未强制 `enableCompare=true`
- **判定**：P1 风险（测试覆盖与口径缺口）；当前 harness 的 B/C 纹理与 CLUT 采样全读 0，C 用例未调 `LoadClut`，C/D/E/F 全回退却打印 `PASS`，且 C.2 诊断异步模式被 `ReadVram(0,0)` 首像素同步排干掩盖。
- **证据**：`dx11_compare_selfcheck.cpp:95-115`（两份 VRAM 全 0、未预填纹理/CLUT/底色、未调 `LoadClut`、未设 `dxCfg.enableCompare = true`）；`dx11_compare_selfcheck.cpp:125`（仅调 `ReadVram`，未比 `SnapshotVram`）；`dx11_compare_selfcheck.cpp:137-140, 219-227`（回退用例打印 `PASS`，退出码仅 `0/4`，无 Q7 要求的 `totalGpuAccepted==0 → exit 3`）。
- **建议改动**（按下一轮必补 vs 可后置分级）：
  - **下一轮必须补**：
    1. 经参考 `GSCpuBackend::WriteVram` 预填非零底色、非零彩色纹理（CT32）与非零 T8 索引纹理 + 256 色 CT32/CT16 CLUT，并在 Case C 显式调用双方 `LoadClut(tex0, texclut)`；
    2. 同时校验 `dxBackend.ReadVram(...)` 与 `dxBackend.SnapshotVram(...)` 经 `GSMem::ReadCT32` 解码结果；
    3. 常规比对用例强制 `dxCfg.enableCompare = true; dxCfg.asyncPull = false;`；另单列异步专项用例验证“双模式快照一致 + 写入防旧槽覆写”；
    4. 按 `accepted > 0` 与 `accepted == 0 && fallback > 0` 分别标注 `PASS/DIFF` 与 `FALLBACK`，整轮 `totalGpuAccepted == 0` 返回退出码 `3`，且单用例区分 `RejectCount`（准入拒绝）与资源粘性回退。
  - **可后置**（前置条件：982 差异清零且对应开关进入验收阶段）：`fbp != 0` 离屏渲染、ABE（`PS2X_DX11_HW_BLEND=1`）GPU 路径、非零 `xyoffset` GPU 路径、CSM2 专项用例。
- **优先级**：P1

#### R7-9 [P2] `GetData` 标志字面量 `1u` 与 `Present` 忽略 `pullGpuAsyncInternal` 返回值
- **判定**：P2 口径；`D3D11_ASYNC_GETDATA_DONOTWAIT` 在 D3D11 ABI 中确为枚举值 `0x1`（`D3D11_ASYNC_GETDATA_FLAG` 非宏），数值正确；`Present` 忽略 `harvestedAny` 符合 Q1“未就绪保留上帧 `hostVram_` 不黑帧、不回拷 4MiB”口径；双槽全忙 `asyncBusySkips` 仅在连续多帧 GPU 阻塞时跳过本次提交并保留脏页，不破正确性。
- **证据**：`gs_dx11_vram.cpp:329-332`、`gs_dx11_vram.cpp:477-487`、`gs_dx11_backend.cpp:671-677`。
- **建议改动**：将字面量 `1u` 具名为 `static constexpr UINT kAsyncGetDataDoNotWait = 0x1u;`（可后置，无功能影响）；在 `Present` 处补一行注释说明忽略 `harvestedAny` 是有意保留上一帧 `hostVram_` 画面。
- **优先级**：P2

#### R7-10 [P2] `EnsureIndexedTexSrv` LRU 淘汰顺序、`vramWriteEpoch_` 64→32 位截断与 `const_cast` 卫生
- **判定**：P2 性能或口径；两处 `const_cast` 在当前非 const 实例与只读 `GSMem::Read*` 语义下均无 UB，但存在微小缓存效率与类型卫生隐患。
- **证据**：`gs_dx11_clut_state.cpp:400-414`（Pass 2 未优先淘汰 `!valid && tex != nullptr` 异尺寸失效槽，可能先淘汰 `valid` 槽）；`gs_dx11_backend.cpp:476, 486, 563, 816, 937`（`uint64_t` 截断 `uint32_t`）；`gs_dx11_backend.cpp:728, 763`（`const_cast<GSDx11Backend*>`）；`gs_dx11_clut_state.cpp:171, 192`（`const_cast<uint8_t*>`）。
- **建议改动**：`EnsureIndexedTexSrv` 淘汰优先级改为“同尺寸失效槽 → 空槽 → 异尺寸失效槽 → 最旧有效槽”；`IdxTexKey::vramEpoch` 与 `csm2MemoEpoch_` 升为 `uint64_t`；后续独立重构将 `GSMem::Read*` 形参改为 `const uint8_t*`（可后置）。
- **优先级**：P2

#### R7-11 [P2] `BeginTransfer` 内 `cpu_->BeginTransfer` 后移顺序与 `clutSlots_` 范围收敛
- **判定**：P2 口径；`BeginTransfer` 在 `mtx_` 锁内执行，将 `cpu_->BeginTransfer` 移至 `HostNewer().setAll()` 之后不影响线程安全与状态一致性（真正缺口为 R7-2 的 `dir=0` 缺 `PullGpu()`）；`clutSlots_` 钳位至 `[8, 256]` 满足 D3D11 Texture2D 高度与 HLSL `g_flags.y` 索引安全。
- **证据**：`gs_dx11_backend.cpp:584-596`、`gs_dx11_clut_state.cpp:52`。
- **建议改动**：无需针对顺序或钳位本身改动，随 R7-2 一并修复 `dir=0` 同步排干即可。
- **优先级**：P2

---

### agx 确认通过

1. **双槽异步回读核心状态机（A①）**：`slots_[2]` 含 `staging/eventQuery/pages/inFlight/seq`；`submitCopyToSlot` 入队按连续脏页段 `CopySubresourceRegion`（满页走 `CopyResource`）、末尾 `End(eventQuery)` + 显式 `Flush()`、入队仅清本次实际拷贝的 `dirty`（保留未命中 `mask` 的离屏脏页）、`seq` 单调递增与 `writeSlot_` 翻转均符合 Q1 裁决。
2. **有序收割与同步排干（A①）**：`harvestInOrder` 按 `seq` 升序收割，非阻塞遇 `Pending` 即停防止逆序落盘；同步路径 `pullGpuInternal` 先 `harvestInOrder(wait=true)`（用 `YieldProcessor()` 不睡眠）排干全部在途槽，再按 `dirty ∩ mask` 同步回拷剩余页，两步之间无重复回拷、无页位丢失、无在途槽被覆写。
3. **设备丢失与非阻塞未就绪区分（A①）**：`GetData` 返回 `S_FALSE`/`done==FALSE` 与非阻塞 `Map` 返回 `DXGI_ERROR_WAS_STILL_DRAWING` 均记 `Pending` 不误判丢失；其余 `FAILED` 统一走 `handleDeviceLost → releaseStagingSlots → MarkLost` 且 COM 零泄漏；`Ready()` 校验双槽 `staging/eventQuery` 齐备；`Reset`/`Shutdown` 清理到位。
4. **512×clutSlots `R32_UINT` 环形 CLUT 与 `t2 R8_UINT` 索引纹理架构（B②）**：`CheckFormatSupport` 探测 `R32_UINT`/`R8_UINT` 的 `TEXTURE2D | SHADER_LOAD`，失败仅粘性关闭 CLUT 不触发整卡 `OnDeviceLost`；索引像素经仓库 `GSMem::ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH` 解 swizzle 上传 `t2`，不在 HLSL 重复 swizzle；`InvalidateVramCache` 仅清索引缓存与 CSM2 备忘录、保留 CSM1 `shadowClut_`。
5. **CLD(0..5) / CSM1 / CSM2 布局与 TEXA 展开（B②）**：CLD 0..5 与 `cbp0_/cbp1_` 镜像口径正确（CSM1 独立使用场景下）；CSM1 T8 16×16 交换 bit3/bit4 `(i&0xE7)|((i&8)<<1)|((i&16)>>1)`、T4 8×2 排列、16-bit 512 项掩码 `0x1FF` 与 32-bit 256 项掩码 `0xFF`、CSM2 `baseX=cou*16 / baseY=cov / bw=cbw` 及 HLSL CSM2 跳过 `csa` 偏移均准确；`PackClut16ToR32` 移位与 bit24 原始 1-bit Alpha 保留、HLSL CT16/CT16S/CT24（含非索引路径）实时按 `ta0/ta1/aem/rgbZero` 展开无错位。
6. **合批签名、CB 布局与 SRV 解绑修复（B②）**：`DrawStateSig` 补齐 `texClutCbw/texClutCov/clutSlot/clutEpoch` 且 `MakeDrawStateSig` 与 `operator==` 同步；`PendingBatch` 锁定提交时刻槽号/代次；`flags[2]` bit0=CSM2 / bit1=USE_IDXTEX、`flags[3]=0` 与 HLSL `CLUT_FLAG_*` 位号一致，`sizeof(GsDrawCbCpu)==416` 不变；`nullSrv` 单指针越界已修复为 `nullSrvs[4] = {}`；eval 准入校验 `IsSupportedClutPsm`、CSM2 `enableCsm2Clut && cbw!=0`、宽高 ≤1024 与 `clutState_->Ready()` 门控正确。
7. **默认保守开关保持**：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0` 均未翻 1，原有 `PS2X_DX11_TEXTURE_SAMPLE=1` 未改动。

---

### 982 像素专项判定

#### (a) 几何与寻址根因排序
先明确三个硬数学事实：
- 三角形 `(100,100)-(140,100)-(120,140)` 解析面积仅 $\frac{1}{2}\times 40\times 40 = 800$ 像素，包围盒 `x ∈ [100, 140], y ∈ [100, 140]`。
- 首差异 `(76, 100)` 的 `y = 100` 恰好等于三角形顶边 `y`，但 `x = 76` 位于三角形最左顶点 `x = 100` 之外 **24 像素**（页内坐标 `pageX=1, pageY=3, xInPage=12(blockX=1), yInPage=4(blockY=0)`；而 `(100,100)` 在同一页 `pageX=1, pageY=3` 的 `xInPage=36(blockX=4), yInPage=4(blockY=0)`）。
- `A_Solid`（纯色）、`B_Textured_CT32`（全 0 VRAM，`tfx=0, tcc=0` → 写 `0xFF000000`）、`C_T8_CLUT`（全 0 VRAM+CLUT → 写 `0xFF000000`）三者差异像素数与首差异坐标**完全一致**（均为 `982` 与 `(76,100)`），而同几何 GL 路径（§C.4）为 `0/65536`。

按可能性排序的根因：
1. **最可能（#1）：DX11 UAV PS 中 CT32 VRAM 块级 swizzle 地址计算与 `GSMem::ReadCT32` 不一致**。`(100,100)` 与 `(76,100)` 位于同一 64×32 页（page 13），`yInBlock=4, xInBlock=4` 完全相同，仅 `blockX` 从 `4` 变为 `1`。若 PS 侧 64×32 页内 32 块查找表（或 `fbw`/页步长、`block` 索引位拼接）有错，会把三角形落在 page 13 的像素分散写到同页的 `blockX=1`（即 `x=72..79`）等三角形外区域，同时三角形内未重合区域漏写，对称差自然超过 800（例如 CPU 800 + DX11 800 - 2×重合 309 = 982）。
2. **次可能（#2）：DX11 VS / Viewport / NDC 坐标变换偏移或缩放错误**（例如视口宽度/高度与 `bbox`/scissor 坐标映射错位，或 `SV_Position` 换算屏幕坐标时 X 方向发生平移/缩放）。但若仅为单纯 X 平移 `-24`，两三角形重合面积仅 128 像素，对称差应为 `800+800-256 = 1344` 而非 `982`，因此若是坐标变换问题，需伴随 X 缩放或剪裁。
3. **可排除项**：
   - **排除“像素中心 vs 左上边覆盖规则”**：边覆盖偏差仅发生在三角形边界（约 ≤120 像素），且绝不可能在 `x=76`（距离边界 24 像素）处产生差异；
   - **排除纹理/CLUT 采样问题**：`A_Solid` 未开纹理（`tme=0`）就已出现完全相同的 `982` 与 `(76,100)`；
   - **排除 `asyncPull` 回拷或清屏残留**：每用例新建独立全 0 VRAM，且同步/异步/CLUT 三种配置结果字节级一致。

#### (b) 性质判定
- **明确 P0 bug**，不是可接受的边覆盖规则偏差。
- **判定依据**：
  1. 若仅为像素中心/左上规则差异，差异必严格局限在 `x ∈ [99, 141], y ∈ [99, 141]` 的 1px 边带上，总数在几十到约 120 像素量级；
  2. 实测首差异 `(76, 100)` 在三角形外 24 像素，且总数 `982` 超过整个三角形面积 `800`；
  3. 同一套 `GSCpuBackend` 参考下，GL 后端（§C.4）同几何达到 `0/65536`，证明参考后端与 `GSMem::ReadCT32` 口径无歧义。

#### (c) 启用建议
- **维持当前保守默认姿态完全正确**：在 982 像素差异根因定位并清零之前，`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0` 必须继续保持默认 0；既有 `PS2X_DX11_TEXTURE_SAMPLE=1` 因 DX11 后端整体仍属受控演进分支可暂维持原状（不新增放开任何开关），但在 982 问题解决前不得扩大默认启用面。

#### (d) 最小诊断办法（探针设计，无需改动生产路径逻辑）
当前送审 diff 不含 `gs_uav_vs.hlsl` 与 `gs_uav_ps.hlsl` 的像素写入/CT32 swizzle 段落，建议在 `dx11_compare_selfcheck.cpp` 的 `CompareCase` 内加 15 行只读统计打印（单次诊断，不改后端默认行为）：
1. **像素集合分类统计**：统计四类计数——`cpuOnly`（CPU 非 0、DX11 为 0）、`dxOnly`（CPU 为 0、DX11 非 0）、`bothDiffColor`（双非 0 但色值不同）、`bothSame`（双非 0 且同色），以及 `cpuBbox` vs `dxBbox`（各自非 0 像素的 `minX..maxX, minY..maxY`）。
   - 若 `dxBbox` 的 `minX=76` 而 `y` 范围仍是 `100..139` 且 `dxOnly ≈ cpuOnly ≈ 491`：立即锁定是 **X 方向坐标或页内 CT32 block swizzle 错位**；
   - 若 `bothDiffColor > 0`：打印首差异点 `(x,y)` 的 `cpuPx` 与 `dxPx` 原始十六进制 RGBA。
2. **8×8 块直方图 / 非 0 像素散点**：对 `A_Solid` 打印 `dxOnly` 与 `cpuOnly` 命中的前 16 个 `(x, y)` 坐标及对应 `(pageX, pageY, blockX, blockY)`；如果 `dxOnly` 呈 8×8 块状跳跃（例如 `blockX=1` 整块有像素而 `blockX=4` 整块缺失），即可 100% 锁定 `gs_uav_ps.hlsl` 的 CT32 swizzle 表。
3. **隔离“栅格化 vs 回拷/swizzle”**：在 `dx11_compare_selfcheck.cpp` 末尾对 `A_Solid` 增加一次 `dxBackend.SnapshotVram(snap)`，将 `snap` 中非 0 的原始字节偏移反查对应 `GSMem::ReadCT32` 坐标，并与 `gs_uav_vs.hlsl` / `gs_uav_ps.hlsl` 中 `StoreCT32`（或等效写 VRAM 函数）逐行对照 GL 后端实现，即可一次定位。

---

### 仓库既有口径疑问

- **`gs.zbuf.zmask` 极性与注释命名冲突**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp:407` 注释写为 `ZMSK=1 且 ZTST==1(Always) 才算使用深度` 并赋值给 `ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;`（而在 `dx11_compare_selfcheck.cpp:44` 中 `A_Solid` 设 `zmask = true` 被放行，`dx11_compare_selfcheck.cpp:209` `F_ZWrite` 注释写 `zmask=0 禁写 Z` 并设 `zmask = false` 被拒绝回退）。在真实 PS2 GS 硬件中 `ZMSK=1` 表示**禁止写深度**（因此 `zmask=true && ztst==1` 实际表示“完全不依赖深度缓冲，可安全放行到无 Z 的 M1 UAV 路径”）。当前 eval 放行逻辑本身与硬件 `ZMSK=1` 禁写语义一致，但 `hasZ` 命名及两处注释互为反向，建议核对 `gs_dx11_eval.cpp` 上下文后统一注释与命名，避免后续二期 HW_RT 写 Z 接入时踩反极性坑。
WebChannel 会话已建立并关闭 (SID=7GaALn...ZUgA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_b4e75f11d6ed1578 requestId=r_50077a71b127a6f5 responseId=rc_1c1c662877e3fe7b
生成遥测: 出 5.9K tok · 解码 115.4 t/s (峰值 298) · 端到端 27.0 t/s · 首字 162.6s · 总 219.0s
