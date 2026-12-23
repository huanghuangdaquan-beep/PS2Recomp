# round10 方向复核与静态审计报告（子代理1，只读源码 + 增量写报告）

- 基线：`C:\Users\nb\Desktop\ps2recomp`，分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；round6/7/8/9 未提交改动沿用，不覆盖、不删除、不改源码。
- 目标机：本机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；GL 4.3/4.4 离屏上下文。
- 纪律：结论带 file:line 或日志行号；未实跑标「待实测」；禁止游戏名/特定地址特化；新路径默认关开关 + CPU 回退贯穿。
- 配套：`round10_coverage_check.md`、`round10_agx_questions.md`。
- 反馈/学习口径：运行时二进制/执行数据 → C++ 自适应改进，**不使用神经网络/LLM**。

---

## 第 1 项（P0）：Z32 深度收尾（DSV 槽生命周期 + host 回读接线 + 夹具落位）

### 1.1 现状（已核对证据）

**模块接口**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h`
- 槽容量/上限：`:63` `kCapacity=8`、`:64` `kMaxDim=2048`。
- 生命周期接口：`:103-105` `AcquireDsvSlot(zbpPages, zbw, zpsm, width, height, vramWriteEpoch, outViews)`；`:108` `ResolveDirtySlotsToHostVram()`。
- 槽结构：`:126-140` `DepthSlot{valid, dirtyOnGpu, key, vramEpoch, lastUseSeq, allocW/H, typelessFmt, tex, dsv, srv, staging}`；统计 `:43-50` `hits/misses/allocs/evictions/resolves`。
- 精度口径（头文件注释 `:4-7`）：Z24 ↔ D24_UNORM_S8_UINT 1:1；Z32 进 D32_FLOAT 超 24 位尾数有损，M1 UAV 路径用精确 32 位整数 Z，DSV 路径默认仅承接 Z24；反深度归一化未完成前仅放行 ZTST==1(ALWAYS)。

**实现**：`gs_dx11_depth_target.cpp`
- `InvalidateVramCache()` `:111`；`ResolveSingleSlot(DepthSlot&)` `:310`（`:312` 门禁 `!dirtyOnGpu || !tex || !Ready()`；`:316` 清脏；`:368-370` staging↔hostVram 4 字节读写；`:376` 清脏）。
- `AcquireDsvSlot(...)` `:381`；`:398` 标 `dirtyOnGpu=true`；`:406` 选槽顺序（同尺寸失效槽 → 空槽 → LRU 淘汰）；`:435` 淘汰前先 `ResolveSingleSlot(*victim)`；`:447` 标脏。
- `ResolveDirtySlotsToHostVram()` `:455`（`:460` 逐槽 `dirtyOnGpu && !ResolveSingleSlot(s)` 即返回 false）。

**Backend 调用链（缺口：Acquire/Resolve 全程未被调用）**：`gs_dx11_backend.cpp`
- 初始化 `:387-390`：`depthTarget_ = make_unique<GSDx11DepthTarget>()`，`Initialize(*device_, vram, vramSize)`；仅在 `config_.enableZ32Depth` 开启时探测。
- 门控透传 `PrepareEvalContext` `:464-471`：`enableZ32Depth`/`depthTargetReady`/`supportsD24S8`；`hasZ = enableZ32Depth ? (!zmask && ztst==1) : (zmask && ztst==1)`。
- 失效回写 `:609`：`depthTarget_->InvalidateVramCache()`（与 `clutState_ :608`、`nonIndexedTex_ :608` 并列）。
- Shutdown `:302`、`:1694`；Reset `:440`。
- 深度状态设置：`:1209`、`:1292`、`:1635` 三处 `shaders_->GetDepthState(mapDepthFunc(test.ztst), !zmask)` 后 `OMSetDepthStencilState(ds, 0)`；**全树 grep 无 `OMSetDepthStencilView` 调用**——DSV 纹理从未绑定到 OM 阶段。
- 遥测热切 `:826` `SampleTelemetryAndSyncHotSwitchLocked()`、`:861` `feedback_->RecordFrameAndTick(...)`、`:940` Present 内调用（Q3 已落地，与本项正交）。

**HLSL UAV 整数 Z 路径**：`shaders/gs_uav_ps.hlsl`
- `DsToUint32(float2 ds)` `:24-37`（双单精度 → 32 位无符号；`:27` 饱和 0xFFFFFFFF；`:37` 溢出饱和）。
- 深度插值 `:233-238`；旧 Z 读取 `:244-246`（Z24 取 `zWord & 0x00FFFFFF`，Z32 整字）；掩码 `:247-248`（Z24 掩 0x00FFFFFF，Z32 掩 0xFFFFFFFF）；比较 `:251`（`ztst==1` ALWAYS；`==2` `zv>=zOld`；`==3` `zv>zOld`）；`!zPassed` `:252` discard。
- 深度写回 `:330-333`（`g_zInfo.w==0` 即 zmask==false 写；Z24 保留高 8 位，Z32 整字）。
- CPU 侧常量：`backend.cpp:236`/`:1121` `cb.zInfo[0] = enableZ32Depth ? (zbp<<5) : zbp`；`:252`/`:1135` `swizzleZ32 = enableSwizzleZ32 || enableZ32Depth`。

### 1.2 实测残留数字（日志 `round9q5_selfcheck_dx11_compare_z32.txt`）

| 用例 | 行号 | 数字 | 首差 | 备注 |
|---|---|---|---|---|
| A_Solid | `:2` | diff=253，edgeDiff=253，colorDiff=0，cpuOnly=253 | (138,102) cpu 0xFF3C3CFF dx 0xFF604020 | 既有边缘残留，非本轮引入 |
| I_Z32_WriteTest | `:21` | diff=253，**zDiff=286**，edgeDiff=253，colorDiff=0，cpuOnly=253 | (138,102) cpu 0xFF3C3CFF dx 0xFF604020；cpuOnlyBbox=[114,102..138,138] | 目标 zDiff 286→0 |
| F_ZWrite | `:15` | diff=506，**edgeDiff=506**，colorDiff=0，**cpuOnly=506**，dxOnly=0 | (160,96) cpu 0x00000000 dx 0xFF604020；cpuOnlyBbox=[82,96..170,154] | fallback=0 开启态行为变化 |

另一组 Q5 夹具日志 `round10q5_selfcheck_q5_compare_off.txt`（深度逐项 zHash）：
- `:7` E_DepthWrite_Z24：colorDiff=17792，**depthDiff=6487**，zHash=`30706dc568b2814c`/`454356350b512d20`。
- `:8` F1_DepthWrite_Z32：colorDiff=17792，**depthDiff=17601**，zHash=`327e510b47d2c64c`/`a2a4b01ab3c33d05`。
- `:9` F2_Z32_DefaultOff：diff=0，accepted=0，**fallback=1**，两 zHash 一致 `327e510b47d2c64c`（默认关口径正确）。

### 1.3 286 像素 Z 差最可能来源（待逐项实测定位）

1. **`zbp<<5` 块/页单位换算**：HLSL `AddrZBufferBytes(g_zInfo.x, ...)` 接收的 zbp 单位（PS2 ZBUF 页 256B）与地址换算口径是否一致；`backend.cpp:236/:1121` 仅在 enableZ32Depth 时左移 5，需对照 CPU 后端同地址计算。
2. **Z32 swizzle 地址映射**：`FLAG_SWIZZLE_Z32` 分派的 Z32/Z24 swizzle 与 CPU 侧 vram epoch/swizzle 是否同布局（参照 R6-D3 颜色 swizzle 既有口径）。
3. **`DsToUint32` 双单精度还原**：>24bit 尾数截断/四舍五入在 Z32 整字上的误差；`hlsl:236-238` 重心插值后 `:238` 取整。
4. **旧 Z 读取/掩码**：`hlsl:244-248` zOld 取值与 `zMaskVal` 极性；Z32 整字是否被误掩成 24 位。
5. **对比方向/反深度**：当前夹具 ztst=1 ALWAYS（`test=0x30000`，`hlsl:251` 不参与拒绝）；若夹具含 GEQUAL/GREATER，反深度未翻转前必须回退（depth_target.h:7 注释口径）。
6. **深度格式 D32F 有损**：DSV 路径头文件已注明默认仅承接 Z24；Z32 不应走 D32F 承接（见 agx 问题 1）。

### 1.4 F_ZWrite 506（cpuOnly=506）来源判断

- `cpuOnly=506` 含义：DX 侧写入了片元、CPU 侧未写入；`cpu=0x00000000`（黑/未写）vs `dx=0xFF604020`（红）。Bbox=[82,96..170,154]，跨宽约 88、高约 58，属三角形覆盖区边缘/内部成片差异，不是单点精度抖动。
- 候选机理（待实测）：
  a. **深度拒绝口径不一致**：CPU 后端按 ztst/zmask 拒绝了这些片元，UAV PS 因 `zOld` 初始/stale 或比较谓词差异未拒绝，直接写色；
  b. **边缘覆盖/光栅化差异**：DX 三角形覆盖比 CPU 多 506 像素（与 A_Solid edgeDiff=253 同源的边缘问题叠加）；
  c. fallback 关闭后 M1 UAV 直写路径与 CPU 回退路径在 depth-write 谓词上的差异。
- 定位手段（待实测）：在 UAV PS 与 CPU 后端对 bbox 内逐像素 dump `zOld/zv/ztst/zmask/zte/date/datm`，先判定是「深度拒绝差」还是「覆盖差」。

### 1.5 DSV 槽生命周期接线建议（最小落点，默认关 + 粘性回退）

1. **Acquire + Bind**：在 `BindAndDrawBatch` `:1044` / `BindAndDrawGroup` `:1228` 内、`OMSetDepthStencilState`（`:1209/:1292/:1635`）之前，按 `zbp/zbw/zpsm` 与显示矩形宽高调 `depthTarget_->AcquireDsvSlot(...)`；成功则 `OMSetDepthStencilView(dsv, 0)`；失败/粘性回退按现有门控落 CPU 路径，不触发 OnDeviceLost。
2. **Resolve 回读**：在 `Present` `:887` 产出帧之前、`ReadVram` `:986`/`SnapshotVram` `:1023` 回读 host 之前，调 `depthTarget_->ResolveDirtySlotsToHostVram()`（staging → hostVram，保留每 32 位字高 8 位，见 depth_target.cpp:368-370）。
3. **失效/复位**：与现有 `:440` Reset、`:609` InvalidateVramCache 对齐；SMC 代码页写/SYNCI 失效时同步清槽（对照 Q3 `NotifyCodeInvalidated`/`markSmcDirty` 口径）。
4. **回读围栏**：槽复用/淘汰前 `ResolveSingleSlot` 已在 depth_target.cpp:435 闭环；跨帧异步读回需确认 fence/staging 生命周期（待实测现有 staging 槽是否每帧复用）。

### 1.6 Q5 比较夹具落位（include 路径 vs CMake PRIVATE include 目录）

- 夹具现状：`dx11_work/03_impl/smoke/gs_dx11_q5_compare_test.cpp`
  - 头文件引用 `:5-9` 走 `runtime/gs/...` 前缀（对应 PUBLIC `include/`）；`:10` `#include "gs_dx11_depth_target.h"` 无前缀。
- 物理位置：`gs_dx11_eval.h`/`gs_dx11_backend.h` 在 `include/runtime/gs/dx11/`；`gs_dx11_depth_target.h` 在 `src/lib/gs/dx11/`。
- CMake（`ps2xRuntime/CMakeLists.txt`）：`:454-457` `target_include_directories(ps2_runtime PUBLIC include/ PRIVATE src/lib/gs/dx11)`。
- 落位方法：若在 HEAD 内新增 `tests/gs_dx11_q5_compare_test.cpp` 作为独立 target，必须同时把 `include/` 与 `src/lib/gs/dx11` 加入该 target 的 include 目录；或将 `:10` 改为与其余头一致的前缀形式（需确认 PUBLIC include 下是否存在对应路径，否则保留 PRIVATE -I）。
- 现有 smoke 编译脚本 `smoke/compile_q5_compare.bat`：`:6-7` 双 `-I`（`%INC%`/`%DX11INC%`），`:20` 编译行带双 include；该脚本路径可作为 HEAD tests target 的 include 口径参照。

---

## 第 2 项（P1）：Q4 FFmpeg 剩余——MPEG 零拷贝池最小子集、音频 swresample、DLL 缺失误导真机降级

### 2.1 MPEG 池现状（HEAD `Kernel/Stubs/MPEG.cpp`，102KB stub）

- 池头文件 `include/runtime/ps2_mpeg_frame_pool.h`：`MpegZeroCopyPipeline` `:26-85`；`kRingCapacity=4` `:29`；`enabled()` `:38`；`resetQueue()` `:41`；`isEmpty/isFull` `:43-45`；`pushDecodedFrame(AVFrame*, pts, dts)` `:49`；`peekFront` `:52`；`extractFrontRaw8(dst, dstBytes, startMbX, startMbY, mbW, mbH)` `:56-58`；`convertFrontToRgba32(dstRgba, stride, w, h, fixedAlpha=0x80)` `:61-62`；`popFront()` `:65`；`perfSample()` `:67`。
- **MPEG.cpp 零引用池**：`:1-22` 头文件清单无 `ps2_mpeg_frame_pool.h`；内部 `MpegDecodedFrame` `:28-34` 持有 `rgba` vector（`:34`）；`convertFrame` `:365`，RGBA resize/sws 写入 `:413-415`；`receiveFrames` `:335`；`writeDecodedFrameToGuest` `:1689`，Guest 写回调用 `:2411`；出队 `:2361-2362`；`decodedFrames.clear()` `:1086`；`sceMpegFlush` `:1852`；`sceMpegClearRefBuff` `:1950`；`sceMpegDelete` `:2065`；`sceMpegReset` `:2502`。
- 池/帧序/清池属深手术（round9 §14.2 口径）。**最小可落子集建议**：
  1. 仅在 `sceMpegGetPicture` 需要 RGBA32 时走 `convertFrontToRgba32`，替代 `convertFrame` 的 rgba resize/sws；RAW8 取画走 `extractFrontRaw8`（局部 mbX/mbY/mbW/mbH）。
  2. 队列背压：`isFull()` 时回退旧路径，不覆盖未消费帧（保持 ref buffer 背压语义，见 pool.h:48 注释）。
  3. `Flush`/`ClearRefBuff`/`Delete`/`Reset` 回调 `resetQueue()` 清未消费槽位（不释放预分配槽）。
  4. 失败/不支持像素格式/边界异常返回 false，调用方回退旧 `MpegDecodedFrame` vector 路径；开关 `PS2X_MPEG_ZERO_COPY` 默认 0（`ps2_ffmpeg_config.cpp:159`）。

### 2.2 音频 swresample 真实混音点（现状：同率同声道直通）

- 源 PCM：`ps2_audio_stream.cpp`：`kSpu2SampleRate=48000` `:117`；环形帧 `:121-124`；宿主流 `LoadAudioStream(48000, 16, 2)` `:182`；交织 S16 双声道 `:30/:40/:92-94`。
- 挂钩点：`Spu2AudioOutput::submit(const int16_t *samples, size_t frames)` `:279`；`:282` `capture.append`；`:287` `g_pushedFrames`；`:289` 注释：宿主流与源同率同声道，remap 为直通 no-op。
- 重采样接口 `include/runtime/ps2_audio_resampler.h`：`resampleS16(srcPcm, srcRate, srcChannels, dstRate, dstChannels, dstPcm)` `:23-26`；手写线性参考 `:29-32`；`verifyAb` 能量/峰值对照 `:35-36`。
- **未接缺口**：swresample 真实重采样路径（当前直通，未按宿主采样率/声道转换）；混音回调声道布局、帧计数、插值精度待真机对照；A/B 校验 `verifyAb` 未接入 submit/宿主流拉取路径。
- 落位建议（默认关）：宿主拉取 `fillHostAudio` `:130-138` 或 `submit` `:279` 处，当 `srcRate≠dstRate` 或 `srcChannels≠dstChannels` 且 `PS2X_AUDIO_SWR_RESAMPLE=1` 时走 `resampleS16`；失败回退手写线性/原始样本；`verifyAb` 仅 A/B 校验开关下调用。

### 2.3 DLL 缺失降级：离线探针 → 真机验证口径

- 探针实现 `ps2_ffmpeg_config.cpp`：`:112` `LoadLibraryExA(name, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`；`:126` `runDllProbeLocked`；`:128-130` `g_probeOverride` 注入；`:138` 环境变量 `PS2X_FFMPEG_FORCE_MISSING_DLL` 强制缺库；`:144` swresample 探测；`:156-172` 各开关门控：
  - `ipuFfmpegDecode = hasCoreIpu() && PS2X_IPU_FFMPEG_DECODE` `:156`；
  - `mpegZeroCopy = hasCoreVideo() && PS2X_MPEG_ZERO_COPY` `:159`；
  - `audioSwrResample = hasCoreAudio() && PS2X_AUDIO_SWR_RESAMPLE` `:162`；
  - `recordEnabled = hasCoreRecord() && PS2X_RECORD_MP4` `:166-169`；
  - `recordBitrate` `:171`；`recordThreads` `:172`（2C4T 默认 1，钳 [1,2]）。
- 测试钩子：`:198-201` `setFfmpegRuntimeProbeOverrideForTesting(optional<FfmpegDllProbeResult>)`。
- **缺口**：当前无 `PS2X_FFMPEG_DIR` 之类目录覆盖键；真机降级验证需要：隔离 PATH（去掉 FFmpeg bin 目录）或新增一个 env 指向不存在目录，跑实机确认——`ipuFfmpegDecode/audioSwrResample/recordEnabled/mpegZeroCopy` 全 false；`recordThreads` 钳 2；截图直存 PNG/BMP 魔数可验（对照离线日志 `round9q4_selfcheck_ffmpeg_degrade_offline.txt`）。
- `CopyFfmpegDlls.cmake`：HEAD 版用 source_dir/dest_dir 变量由父工程 `-Dsource_dir/-Ddest_dir` 调用，5 核心严格校验；权威版 `FFMPEG_BIN_DIR/OUTPUT_DIR` 未直接替换（避免破坏 POST_BUILD 拷贝，round9 §14.3 口径）。

---

## 第 3 项（P1）：Q6 S2 EE 分派层 / S3 VU1 native 成员 / D9 present helper 集成

### 3.1 S2：最小新分派/查表层（不套 EeScheduler OS 线程）

**现有接口**：`include/ps2_runtime.h`
- `RecompiledFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*)` `:316`。
- `replaceFunction(address, func)` `:342`；`registerFunction(address, func)` `:344`；`lookupFunction(address)` `:345`；`hasFunction(address) const` `:346`；`dispatchGuestBranch(rdram, ctx, targetPc, sourcePc, fallthroughPc, kind, debugName)` `:347-353`。

**现有实现**：`src/lib/ps2_runtime.cpp`
- 生成稠密表 `g_ps2RecompiledFunctionTable[SlotCount]`，`generatedFunctionTableSlot` 校验 `:1227-1239`；`replaceFunction` 写表 `:1243-1255`；`hasFunction` `:1264-1267`；`lookupFunction` `:1289-1305`。
- `dispatchGuestBranch` `:1502`：
  - 检查点 `:1516` `m_eeScheduler->checkpointDue(kGuestDispatchCycles)`；
  - 反馈引擎判空 `:1522-1526`；
  - 非调用跳转 `:1528-1553`（无函数 → `RecordBlockFallback` `:1534`；有函数 → `RecordBlockHit` `:1543`，仅采样，由调度主循环分派）；
  - 调用且无函数 `:1555-1581`（fallback/策略分支）；
  - 已提升快路径 `:1583-1621`：`LookupPromoted` `:1590-1591`；入口守卫（延迟槽/EXL/空指针）`:1595-1597`；守卫拒 → `RecordBlockFallback(GuardReject)` `:1606-1608`；未提升 → `RecordBlockHit` `:1614-1619`；
  - `targetFn` 回退 `lookupFunction` `:1623-1626`；调用 `targetFn(rdram, ctx, this)` `:1629`；快路径异常态记录 `:1632-1643`。

**EeScheduler 现状**：`include/runtime/ee_scheduler.h`
- `setFeedbackEngine(engine*)` `:285`；`setPendingFeedbackSliceBudget(budget)` `:286`；`markSmcDirty()` `:287`；`checkpointDue(cycles)` `:291`；`accountCycles(cycles)` `:293`。
- 私有成员 `:449-454`：`m_feedback`、`m_pendingSliceBudget{1024}`、`m_activeSliceBudget`、`m_sliceBudgetRemaining`、`m_sliceEntryCop0Status`、`m_smcDirty`。
- **缺口（round9 §15.3 复核）**：EeScheduler 是 OS 线程/事件调度器，**无** `runSlice`/`lookupRecompiledFunction`/`invokeRecompiledFunction`/`runSliceBaseline`；`ps2xRecomp/src/lib/function_emitter.cpp` 在树但未与 runtime 调度循环接通。
- 配置位（`include/runtime/ee_recomp_config.h`）：`fastDispatch` `:13`（`PS2X_RECOMP_FAST_DISPATCH`）、`nativeState` `:14`、`closedLoop` `:15`、`safepoints` `:16`、`sliceCycles` `:17`；解析 `:63-67`；默认全 0。

**最小新分派层建议**：
1. 新文件 `include/runtime/ee_recomp_dispatch.{h,cpp}`（或挂 `ps2_runtime` 私有成员）：表结构 `address → RecompiledFunction + codeGen/blockHash` 槽；直映或小哈希，默认 `PS2X_RECOMP_FAST_DISPATCH=0`。
2. 调用点：复用现有 `dispatchGuestBranch` call 路径 `:1583-1626`；查询顺序 = 现有 promoted artifact（`LookupPromoted` `:1590`）→ 新分派表 → 生成稠密表 `lookupFunction` `:1625`；不改变默认行为（开关关时表为空，走原路径）。
3. 与 Q3 衔接：分派命中/未命中继续喂 `RecordBlockHit/Fallback`；SMC 代码页写/SYNCI 失效经 `NotifyCodeInvalidated`/`markSmcDirty` 清槽（对照 `ee_scheduler.h:287`、`recomp_feedback.h` 接口）。
4. 红线（待 agx 确认）：不引入 EeScheduler 内的 OS 线程改造；安全点周期与 `checkpointDue` `:291` 对齐；中断/异常态/COP0/延迟槽守卫沿用 `:1595-1597`。

### 3.2 S3：`ps2_vu1_core` 待补成员/函数（native_blocks 脚手架已在树）

**现有成员**：`include/runtime/ps2_vu1.h:226-267`：`m_unit`、`m_state`、`m_decodedCodeCache`、`m_cachedVuCode/Memory/CodeSize/CodeGeneration`、`m_flagPipeline/m_fdiv/m_efu/m_storePipeline/m_vfWritePipeline/m_viWritePipeline/m_accWritePipeline/m_xgkick`、`m_vfReady/viReady/accReady/...LatestWrite`、`m_cycle/...`、`m_activeVuData/Size/Gs/Memory`、`m_stopRequested/m_pendingHaltD/T`、`m_feedback`、`m_feedbackStats`、`m_lastVu1FeedbackCodeGen`。

**脚手架**：`src/lib/vu/ps2_vu1_native_blocks.{h,cpp}`（`:h` 11.4KB / `:cpp` 10.7KB）
- `Vu1NativeTier` `:15-21`；`Vu1LowerStoreKind/Desc` `:24-41`；`Vu1NativeConfig` `:43-48`（`PS2X_VU1_NATIVE`/`_TIER`/safety）；`GetVu1NativeConfigOnce` `:50-73`。
- `Vu1CompiledPairDesc` `:76-93`；`Vu1CompiledBlock` `:96-111`（`kMaxPairsPerBlock=64`）；`Vu1NativeRunStats` `:114-125`。
- `Vu1CompiledBlockCache` `:128-162`（直映 256 槽，`lookup/allocateSlot/invalidateAll`）。
- 辅助：`VuDestFieldToLaneMask` `:165-173`；`WriteVu1Vi16Wrapped` `:176-181`；`ApplyVu1Clip24Bit` `:184-187`；`ApplyVu1FmacStickyFlags` `:191-201`；`WriteVu1DataQwordWithUndo` `:204-222`；`DecodeVu1LowerStoreOp` `:225`；`ComputeAndApplyLowerStoreQwordIndex` `:226`；`ValidateBlockPairsForTier` `:229-232`；`BuildPairFlagsFromRaw` `:234-242`；`Vu1ExecutePairFn` `:245-250`；`Vu1BlockExecOutcome` `:253-257`；`ExecuteVu1NativeBlockWithUndo` `:259-269`。

**core 现状**：`src/lib/vu/ps2_vu1_core.cpp`
- `IsVu1NativeEntryEnabledOnce` `:29-30`（总闸缓存，默认 OFF，热路径不取 getenv）。
- 反馈计数 `:1704-1713`（`m_feedback` 判空、kicks/stalls）。
- native 门控钩子 `:1724-1740`：`IsVu1NativeEntryEnabledOnce() && m_unit==VU1 && !pipelinesPending()` `:1726`；守卫未通过留解释器；`:1735` 待绑定 concurrencyGuard 与 UndoLog；`:1738` `ShouldDeclineNativeEntry`；`:1740` 注释未来接入顺序 `concurrencyGuard.TryEnter → undoLog.BeginRun → nativeBlock(..., &undoLog)`。
- **grep 确认 core 无** `m_nativeBlockCache`/`m_microCodeGeneration`/`m_vuData`/`m_nativeInFlight`/`m_undoLog`/`m_nativeStats`/`ExecuteCompiledPairBridge`/`hasPendingFmacOrDivOrEfuPipeline`/`hasPendingXgkick`（core.cpp 原生成员零命中）。

**待补清单（最小接线点）**：
1. 成员：`Vu1CompiledBlockCache m_nativeBlockCache`；代码代际 `m_microCodeGeneration`；`uint8_t* m_vuData`；`std::atomic<bool> m_nativeInFlight`；`Vu1QwordUndoLog m_undoLog`；`Vu1NativeRunStats m_nativeStats`。
2. 桥接：`ExecuteCompiledPairBridge`（配对 `Vu1ExecutePairFn` 回调）；守卫谓词 `hasPendingFmacOrDivOrEfuPipeline`（复用 `m_flagPipeline/m_fdiv/m_efu`）、`hasPendingXgkick`（复用 `m_xgkick`）。
3. 接入闭环（core.cpp:1740 注释顺序）：并发守卫 TryEnter → `undoLog.BeginRun(reserveEntries)` → `ExecuteVu1NativeBlockWithUndo`；违例/强回放 `RollbackAndReturnFalse(vuMem16KB)` 精确回滚 16KB 数据区与状态后交解释器重跑。
4. UndoLog 方法名以 HEAD 为准：`BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`（非抽取件的 Reset/Rollback）；守卫依赖 `Vu1PairFlags/Vu1TranslateRejectReason/Vu1QwordUndoLog/kVu1DataMemBytes/kVu1DataMemQwords/Vu1SafetyDebugConfig/LoadVu1SafetyDebugConfigFromEnvOnce/AreSpeculatedLanesSatisfied` 均在 guards 头存在（round9 §15.2 口径）。

### 3.3 D9 present helper 集成

- 脚手架 `src/lib/gs/dx11/gs_dx11_present_helper.{h,cpp}`：`GSDx11PresentHelper` `:h47-73`；`Reset` `:52`；`IsFrameAlphaAllOpaque` `:55-58`；`PreparePresent(PresentFrameInput&)` `:60`；`Stats` `:61`。
- `PresentFrameInput` `:16-27`（srcPixels/w/h/stridePixels/surfaceW/H/vramWriteEpoch/displaySignature/isLinearRgba32）；`PresentFrameResult` `:29-36`（pixels/w/h/strideBytes/`PresentPathTaken`）；`PresentHelperStats` `:38-45`。
- **缺口**：backend.cpp 未集成（grep `presentHelper_/usePresentHelper` 零命中）；HEAD DX11 `Present` `:887` 为 CPU-delegate 路径，无线性 RGBA 帧源。
- 落位建议：在 DX11 Present 产出线性 RGBA 帧后，经 `PreparePresent` 做直传/缓存复用/staging 补全 alpha 与收缩残余列/尾行；`PresentPathTaken` 三态（DirectZeroCopy/ReusedCached/StagedConverted）入遥测；默认关，失败回退现有 CPU-delegate 帧。

### 3.4 验收回归集（接线后必须全过）

`vu_headless_selfcheck`（V00–V12b 128 PASS/0 FAIL，EXIT=0）、`ee_table_selfcheck`、`recomp_feedback_selfcheck`（4 chains）、`gl3`、`gl1`、`gl2`、`gl_hw`、`gs_compare`、`cpu_present`、`dx11_compare`、`gl_b1_b8`。

---

## 第 4 项（P1）：GL 余留 FAIL 定位（0xFFFFFFFF 哨兵、PBO fbp 溯源、双源可行性）

### 4.1 哨兵含义（先排除「未初始化/未 flush」误判）

- `smoke/gl_b1_b8_selfcheck.cpp` `CompareFrames` `:76-92`：宽高或 `pixels.size()` 不一致 → 返回 **`0xFFFFFFFFu`**（`:80`）；一致才逐像素 memcmp `:84-89`。
- 结论：`diff=0xFFFFFFFF` **不是**未初始化 sentinel，也不是 ReadVram 读回前未 flush；含义 = GL Present 未产出有效帧（空/默认 `PresentationFrame`），或 PBO 收割帧的宽高/像素数 stale 与 CPU 帧不匹配。需逐例核对走的是路径 A/B/C 与 harvested 状态。

### 4.2 逐例现状与证据

| 用例 | selfcheck 行号 | 日志行 | 实测数字 | 机理/待核 |
|---|---|---|---|---|
| B1_B2 Swizzle/NonZeroFbp | `:97-207`；Present `:198-199`；ReadVram `:203-204`（期望 `pGl==0xFF112233` `:205`） | `:7` | diff=0xFFFFFFFF；readvram 0xFFE04020 vs 0xFF112233 | 非零 fbp=32 回拷部分生效；Present 帧仍哨兵；核路径 C 收割帧尺寸/内容 |
| B3 MixedRtPartialHostSync | `:214-259`；redCenter `:256` | `:10` | diff=0xFFFFFFFF；redPx=0x80282800 | 混合 RT 部分 host 同步后 Present 空帧；核 `SyncHostDirtyToRenderTarget`/PullGpuPagesToHost 后收割 |
| B6 FlatStrip4 | `:306-309` | `:13` | diff=0xFFFFFFFF | 高 383 条纹/三角；核 RT 高度与显示矩形宽高 |
| B5_B8 BlendAlpha | `:366-375`；alphaCheck `:371`；fixPx `:372`；判据 `:373` | `:21` | diff=2500；dstAlpha=0x40；fixR=200；**fallback=1** | FIX>128 已走 CPU 回退；双源路径 HD4400 未开（默认关）；回落口径待核 |
| B7 PboFbpSwitch | `:383-425`；f2 `:414` 期望 sourceFbp=16；f4 `:421` 期望 0 | `:25` | **f2_fbp=0 f4_fbp=0**；hwActive=1 | 跨源 fbp 源标记未命中 16；见 4.3 |
| B4 RuntimeLossNoUaf | `:455` 附近；日志 `:29-40` | `:40` | deviceLost=1 hwActive=0 PASS | 无 UAF，保留 |

### 4.3 B7 PBO 槽 fbp 记录/回收溯源

**Backend Present 路径**：`src/lib/gs/glhw/gs_gl_hw_backend.cpp` `Present` `:1059`
- Fallback 检查 `:1066/:1072`；`FlushPendingLocked` `:1071`；显示矩形解析 `:1077-1084`；GPU/host 脏页判定 `:1086-1087`。
- 路径 A（无 GPU 脏页）`:1090-1095` → `cpu_->Present`。
- 路径 B（hostDirty / 非 PBO / 非 CT32/CT24）`:1099-1114` → `PullGpuPagesToHost` 后 `cpu_->Present`。
- 路径 C（GPU FBO 持有，双 PBO + FenceSync）`:1116-1156`：`AcquireRenderTarget` `:1127`；`TryHarvestPresentReadback(false, fbp, outW, outH, pixels)` `:1139`；`SubmitAsyncPresentReadback(*rt, w, h)` `:1140`；阻塞模式 `!harvested && submitted && !pboNonBlocking` → 阻塞收割 `:1143-1146`；收割成功填 `frame.width/height/displayFbp/sourceFbp/usedPreferred` `:1148-1155`；未收割回退 `cpu_->Present` `:1184`。

**PBO 槽实现**：`src/lib/gs/glhw/gs_gl_vram.cpp`
- `SubmitAsyncPresentReadback(rt, w, h)` `:953`；容量/缓冲 `:977-982`；`ReadPixels` `:984-985`；`:989-991` 写 `slot.width/height/sourceFbp=rt.key.fbp`；围栏 `:992-993`；翻转 `presentWriteSlot_ ^= 1` `:996`。
- `TryHarvestPresentReadback(allowBlockingWait, sourceFbp, outW, outH, outPixels)` `:1028`；`harvestSlot` lambda `:1045`；未飞行 `:1047-1050`；**跨源拒绝**：`slot.sourceFbp != sourceFbp` → 删 fence、清 `inFlight/sourceFbp=0xFFFFFFFF`、返回 false `:1052-1058`；围栏等待 `:1060-1073`；字节数 `:1075`；`MapBufferRange` `:1077-1083`。
- 槽结构 `src/lib/gs/glhw/gs_gl_vram.h` `PresentPboSlot` `:247-256`：`capacityBytes/width/height/fence/inFlight/sourceFbp=0xFFFFFFFF`。

**B7 f2_fbp=0 根因判断（待实测）**：
- fbp=0 → 16 切换时，旧槽 `sourceFbp=0` 与新请求 16 不匹配被拒（`:1052`）；本帧提交槽要下一帧才就绪。阻塞模式 `pboNonBlocking=false` 虽在 `:1143-1146` 等待当前槽，但首帧/跨源切换仍可能落空 → 回退 `cpu_->Present`，`frame.sourceFbp` 保持默认 0。
- f4（fbp=0 回切）同理：上一帧槽 sourceFbp=16 与请求 0 不匹配被拒。
- 待核：双槽流水是否不足以覆盖 0→16→0 三次切换；跨源收割是否需要允许「按请求 fbp 重新提交后再收割」而非直接拒旧槽；收割帧宽高是否与显示矩形一致（对应 4.1 哨兵）。

### 4.4 双源混合 HD4400 可行性

- 配置 `gs_gl_config.cpp:128`：`enableDualSourceBlend = GetEnvBool("PS2X_GL_DUAL_SRC_BLEND", false)`（默认关）。
- 能力探测 `gs_gl_shaders.cpp:375-376`：`glGetIntegerv(kGlMaxDualSourceDrawBuffers=0x88FC, &maxDualSrc)`，`supportsDualSourceBlend_ = (maxDualSrc >= 1)`；FS 选用 `:407` `useDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_`。
- 混合状态 `gs_gl_state.cpp:159-160`：双源 `kGlSrc1Alpha/kGlOneMinusSrc1Alpha`，否则 `kGlSrcAlpha/...`；`:397` `MapGsAlphaBlend(abe, alpha, config.enableDualSourceBlend)`；`:407` 写 Alpha 且未开双源 → 回退。
- 日志 `round9_selfcheck_gl_b1_b8.txt:2`：HD4400，GL 4.3.0 Build 20.19.15.4531，caps 列 `imageStore/persistentMap/texBarrier/sRGB/resetStatus/maxTex/maxTBO`，**未列** `GL_ARB_blend_func_extended`。
- 待实测：双源混合在 GL 4.3 核心中属可选特性，需跑 `PS2X_GL_DUAL_SRC_BLEND=1` 复核 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS` 是否 ≥1；不支持则记录 CPU 回退 fallback=1 原因（B5_B8 现状即回退），修复后再评估默认开条件。

---

## 第 5 项（P2）：Q3 真机/真实 trace 复核方案与默认开条件

### 5.1 现状数字（日志 `round9_profiling_feedback.txt`）

- `:2` frames=3600，window=60，promoted=12，cache_bytes=49152（上限 2097152）。
- `:3` convergence_frame=300，switches_per_3600=0，rollbacks=0。
- `:4` frame_overhead avg=3.31µs，p95=4.30，max=120.70（目标 <200µs）。
- `:5` worker_idle_cpu_pct=0.00%（目标 ~0%）。
- `:6` hash_run1=hash_run2=`0x0ED5AC82BA236A75`，match=YES。
- `:7` policy_guards=PASS，status=PASS。

### 5.2 现有 trace 构造（`smoke/recomp_feedback_profiling.cpp`）

- `kTotalFrames=3600` `:31`；`kWindowFrames=60` `:32`；`maxSwitchesPer3600Frames=6` `:100`。
- 热点采样 `:154` `LookupPromoted`；`:155` `RecordBlockHit(...1200, true, ...)`；`:160` 另一域 RecordBlockHit；`:168` `frameTimeMs`（前 600 帧 19.2，之后 15.8）。
- 收敛判定 `:202` `LookupPromoted`；`:218-219` `stableWindows>=2` 记 `convergenceFrame`；`:248-250` `promotedBytes/Count/RollbackCount`；`:324-325` 双跑哈希比对；`:336-340` 输出指标行。

### 5.3 不足与复核方案（待实测）

- **不足**：离线合成 smoke；热点块集合小；无多窗口/多策略切换；无退化注入（高频 fallback、异常态、回边热点迁移）；300 帧收敛、3.31µs 是否足以判断默认开条件未验证。
- **长 trace 复核建议**：
  1. 帧数提到 36000；热点块 ≥20 个，覆盖直跳/调用/回边/延迟槽。
  2. 策略切换注入：promote → demote → repromote，统计 switches/rollbacks 与收敛帧数回弹。
  3. 退化注入：高频 RecordBlockFallback、异常态(EXL)回退、代码代际失效，观察回滚与缓存清理。
  4. 指标口径：单帧开销 avg/p95/p99/max（<200µs/帧）；worker CPU（≤一核 10%）；缓存字节（≤2MB）；收敛帧数稳定；双跑哈希一致。
  5. 真机/真实 trace 复核列为待实测；默认开条件需长 trace 5 项指标稳定达标后再评估（当前合成 trace 不作默认开依据）。

---

## 第 6 项（P3，有余力）：既有 DIFF 观察（C16/CT16S 等）

### 6.1 round9q5 z32.txt 既有残留（非本轮引入）

- `:4` B_Textured_CT32：colorDiff=547（`PS2X_DX11_TEX_MIRROR_LAYOUT=1` 下已 0）；edgeDiff=253。
- `:17` G_Solid_CT16：colorDiff=1126，firstDiff(162,70) cpu 0x0000B000 dx 0x00009CFF。
- `:19` H_Solid_CT16S：edgeDiff=1168，cpuOnly=795，dxOnly=373；dxOnlyBbox=[128,70..191,121]，cpuOnlyBbox=[100,100..139,138]。
- `:2` A_Solid：edgeDiff=253（与 I_Z32 edgeDiff 同源边缘问题）。

### 6.2 round10q5 compare off.txt 既有残留

- `:3` A_Solid_ABE_MultiFBP：colorDiff=25699，depthDiff=0，accepted=3。
- `:4` B_Textured_CT32：colorDiff=25。
- `:5` C_Textured_CT16_TexaSwitch：colorDiff=215。
- `:6` D_Indexed_T8_MultiClut：colorDiff=136。

- 优先级：低于第 1–4 项；有余力时核 C16/CT16S swizzle 地址映射与边缘覆盖，参照 R6-D2/R6-D3 既有口径。
