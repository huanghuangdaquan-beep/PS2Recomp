# round8 给子代理2（agx）的优先级问题清单

排序原则：P0 阻塞自检/架构主线 → P1 挂接与遗留 → P2 优化/待验证。每条附证据 file:line。口径：默认关开关 + CPU 回退；未实测数字待回填；禁止游戏名/特定地址特化。

## P0-1  headless 脚手架（对应主报告第 1 项）

- **Q1-1**：`GSRasterBackend` 14 个纯虚（`gs_backend.h:13-33`）在 headless 桩里的返回口径如何定？`ReadVram/WriteVram/SnapshotVram` 直通 host vram；`Submit/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/GetTransferSnapshot` 记计数还是返回空？是否需要一个只读 `GSDebugHistory` 快照接口供自检断言？
- **Q1-2**：VU 位级快照夹具除全零程序外，首批应固化哪些指令族？建议覆盖：FMAC 累加、sticky/红旗、CLIP 24-bit、延迟槽、Q/P/I、VI 分支回绕、上下校同 VF 碰撞、XGKICK 边界。逐 lane 期望值由解释器双跑确定性产生，是否同意该口径？快照比对字段集（vf 4 lane×32、vi 16、acc、q/p/i/r、pc、mac/clip/status、cycles、ebit、分支状态、top/itop）是否齐全？
- **Q1-3**：EE headless 下注入中断/异常/COP0 变更/SMC 脏标记的最小钩子应放在哪一层（`PS2Runtime` 成员 vs `EeScheduler`）？现有 `dispatchGuestBranch` 未命中策略回写（`ee_table_selfcheck.cpp:41-75`）之外，表内注册-回读-回调拿到 `PS2Runtime*` 的用例是否有遗漏的上下文契约？
- **Q1-4**：`PS2Runtime` 不调 `initialize()` 的可用面边界——音频/IO/ROM/VFS/IOP/调度线程哪些不可触？是否同意在 smoke 目录补 `HEADLESS_SCOPE.md` 逐条列可直接调用/必须 initialize 的方法？

## P0-2  Q2 调度 / VU native 补丁合入（对应主报告第 2 项）

- **Q2-1**：q_01 工具链补丁去逐指令 PC 回写后，异常/中断/分支返回路径如何恢复 PC？`emitSafepoints`/`closedLoop`/`sliceCycles` 三个开关独立可关的口径是否满足安全回退？
- **Q2-2**：EE 安全点（q_02/q_03）在哪些事件上必须立刻退出当前重编译函数交还调度器（中断、异常、COP0 变更、SMC 脏标记、强制回退、缺函数）？`accumulatedCycles` 与 `EeScheduler` 切片周期如何对齐？安全点只能在调度检查点、不能在指令中间，该约束在 q_04 闭合循环里如何保证？
- **Q2-3**：闭合循环（q_04）连续最多 8 次相邻/尾调用的 burst 上限与周期检查点是否足够？缺函数/安全点/中断触发时如何立即交还，不残留已执行帧状态？
- **Q2-4**：VU1 native 入口守卫（q_05/q_06）必须覆盖的活跃管线/XGKICK/分支 pending/E-bit/停机/延迟槽/上下校碰撞/vi 回绕/CLIP/sticky 红旗，清单是否完备？守卫拒绝回退解释器后，`m_nativeStats` 计数与 `UndoLog` 写回口径是否正确？
- **Q2-5**：`compileNativeBlockAtPc`（q_07）产物绑定代码代际（`codeGeneration`）的失效时机：SMC/自修改代码、VU 微码重载、函数表替换分别如何触发旧产物淘汰？层级提升可否降级？
- **Q2-6**：q_08 自检熔断接入 `initialize` 末尾，熔断后抬升安全点强制回退基线；是否还需要在运行期周期性复核熔断状态？熔断配置默认关是否正确？

## P0-3  Q3 反馈闭环接线（对应主报告第 3 项）

- **Q3-1**：`feedbackEngine_` 以值成员还是指针入 `PS2Runtime`/GS？q_04_5 在 GS 后端用 `feedbackEngine_->` 指针访问，后端是否持有运行时引用？帧计数器（frameIndex/primCount/drawCount/uploadBytes/readbackBytes/fallbackCount）与帧时间戳目前在后端尚缺，建议补在哪个 Present 生命周期点？
- **Q3-2**：EE 分派查表（q_01_5）快路径签名 `bool (*)(PS2Runtime*, uint32_t)` 与重编译产物 ABI 是否兼容？守卫拒绝记 `GuardReject` 后落回基线的路径是否与现有 `MissingFunctionPolicy` 正交？
- **Q3-3**：VU1 块 Hit/Fallback（q_03_5）的域 `Vu1MicroBlock`、块 key、哈希口径如何与 `ps2_vu1_native_blocks` 对齐？VU 块代际失效与 EE 块是否共用一套 PGO 记录？
- **Q3-4**：白名单热切状态（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull）在帧边界同步；compare 模式强制同步。非白名单动作拒绝并退化回退的判定点放在引擎还是后端？热切是否需要版本号/epoch 防撕裂？
- **Q3-5**：目标机验收数字（收敛帧数、单帧采集+决策 <0.2ms、后台 ≤一核 10%、内存 ≤2MB、PGO CRC 持久化与损坏拒绝、代际失效）——现有离线四链路之外，还需要哪些真机 profiling 夹具？阈值先按配置默认值还是 agx 给经验值？
- **Q3-6**：L2 离线 PGO 导出、L3 按需重编特化缓存是否本轮仅出方案？产物 2MiB 上限 + LRU + 后台线程闭环的边界条件是否还有未覆盖场景？

## P1-1  Q1 FFmpeg 挂接（对应主报告第 4 项）

- **Q4-1**：MPEG 零拷贝池替换 `decodedFrames` 后，GetPicture 帧路径（`MPEG.cpp:2471`）与逐宏块原始 8/Y/Cb/Cr 路径（`:2617-2738`）、ring-fed 出队（`:2558-2566`）各自的挂接顺序？`extractFrontRaw8`/`convertFrontToRgba32` 失败时回退旧 `std::deque` 路径的判定条件？
- **Q4-2**：音频混音/输出回调精确位置在 `ps2_audio_stream.cpp` 哪一行？PS2 采样率→输出采样率转换、声道布局、帧计数如何传给 `Ps2AudioResampler::resampleS16`？A/B 对照 `verifyAb` 误差阈值口径？
- **Q4-3**：recorder `submitVideoFrameRgba` 挂在 Present 成功后；截图 `saveScreenshotRgba` 触发点；音频 `submitAudioPcmS16` 挂在混音点。编码线程 ≤2、目标机默认 1；录像/截图开关默认关，是否同意？
- **Q4-4**：`CopyFfmpegDlls.cmake` 5 核心 DLL 强校验缺失即 `FATAL_ERROR`；`PS2X_ENABLE_FFMPEG=OFF` 时构建是否完全不引用 FFmpeg 导入库？LGPL notice 随包失败仅 WARNING 是否合规？缺 DLL 的运行时降级链（IPU 手写/音频线性/MPEG 旧队列/recorder 不启动）是否齐备？

## P1-2  round6 遗留（对应主报告第 5 项）

- **Q5-1**：CT32/CT24/CT16/CT16S 非索引解码 R8G8B8A8 Texture2D+SRV 缓存，键（tbp0/tbw/psm/w/h/vramWriteEpoch）与失效口径？当前 buffer SRV 直采 + PS 解码的路径在哪些 PSM 下必须保留为回退？B_CT32 colorDiff 降 0 的夹具预期？
- **Q5-2**：I_Z32 硬件深度路径补齐 SV_Depth 与深度比较/掩码生命周期；非 HW_RT 继续 CPU 回退。深度页随 zmask 跟踪现状是否正确？ztst 非 1（只读 Z 测试）在 HW 路径如何处理？
- **Q5-3**：V2 batcher 单批/分组/实例化三路径真机对照顺序？路径间 SRV/Blend/Depth/UAV 解绑口径（`gs_dx11_backend.cpp:1045-1048/:1189-1192/:1483-1485`）是否还有状态粘连风险？
- **Q5-4**：Q7 `PrepareUploadBuffer` helper（直传条件/alpha 全 FF/残余列/尾部清行）落地到 Present 上传规划；`PS2X_UPLOAD_OPTIMIZE=0` 全帧清零回退口径是否保留？对照 cpu_present 基线（6.400ms/帧，pixel_match=PASS）的验收指标？
- **Q5-5**：Ninja/sccache T0 冷 configure 全量 / T1 无 sccache 增量 / T2 sccache 热增量 / T3 清统计重编；记录项是否还需加 PCH/unity 开关矩阵？
- **Q5-6**：ReleaseMode LTO（/GL+/LTCG）对增量迭代耗时的拖累；目标机无 AVX-512，`PS2X_CPU_BASELINE "avx"` 是否合适？fast-math 禁止用于 VU/EE 定点与浮点 sticky 口径如何在编译选项层强制？

## P0-4  GL 后端 bug 审计（对应主报告第 6 项，逐条复核）

- **Q6-1（G1）**：`ResolveRenderTargetToHost` 写回 host 后未 `hostNewer_.UnionWith(rectPages)`（`gs_gl_vram.cpp:1118-1119`），导致纹理 needUpload 条件（`:672/:730`）可能跳过重传。修法选「补标 hostNewer_」还是「放宽仅看 epoch」？是否存在反向同步（host→GPU）漏标场景？
- **Q6-2（G2）**：深度槽复用（`:489-504`）不清空、纹理尺寸固定（`:519-521`）。复用槽是否必须清深度？RT 尺寸变化时复用纹理如何重建？PS2 清屏语义与 GL 深度清空的对应关系？
- **Q6-3（G3）**：Present 双 PBO 槽不记 source fbp（`:991-992`），跨帧/跨源可能收割旧像素。槽内补记 fbp/尺寸并在收割时校验，不一致丢弃——是否同意？非阻塞首帧拿上一帧的已知口径如何在自检里区分预期/异常？
- **Q6-4（G4）**：owning 上下文跨线程未守卫（`gs_gl_device.cpp:452-456`）。runtime 实际是否单线程回调？若多线程，owning 上下文是否也应比对 `ownerThreadId_` 并 `MarkDeviceLost`？
- **Q6-5（G5）**：旧 `gl/` 后端固定 2048 FBO + 阻塞 ReadPixels（`gl/gs_gl_backend.cpp:33/:429-439`）。是并入 glhw 路径还是保留并补 PBO/fence？该后端当前是否仍可被运行时选中？
- **Q6-6（G6）**：自采样 FBO 每帧 Gen/Delete（`gs_gl_vram.cpp:632/:643`）。FBO 随副本纹理复用一份的设计是否与纹理缓存代际冲突？
- **Q6-7（G7）**：paletted 纹理线性滤波在索引域 mix 后查 CLUT（`gs_gl_shaders.cpp:138-146`）。PS2 口径是否应为颜色域插值？需对照 CPU 后端 T4/T8 采样确认；若确认错误，修法影响哪些混合模式？
- **Q6-8（G8）**：GL 深度测试默认关、DepthTest enable/DepthFunc/DepthMask 生命周期未闭环（`gs_gl_config.cpp:125`；`gs_gl_state.cpp:383`；`gs_gl_hw_backend.cpp:862-865/:1268`）。补齐深度路径的先后顺序？与 DX11 I_Z32 遗留是否同批规划？

## 附：本轮待回填的实测项（不阻塞静态评审）

1. Q3 反馈闭环目标机 profiling 全部数字；
2. 音频混音输出回调行号与声道/采样率口径；
3. GL G1–G8 夹具实跑结果；
4. Ninja/sccache T0–T3 与 ReleaseMode LTO 迭代实测；
5. DX11 CT32 槽位 / I_Z32 HW 深度 / Q6 三路径 / Q7 helper 帧时间与像素一致性；
6. FFmpeg DLL 缺失降级与打包随包复测。
