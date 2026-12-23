# round10 六项覆盖核对表（子代理1）

口径：已核对文件/行号来自本轮只读源码；「待实测」标待验证。round6/7/8/9 产物未改动。基线日志前缀 `round10_reg_*` / `round10q*`（`dx11_work/03_impl/`）。

## 回归集基线（本轮已读日志）

| 回归项 | 日志 | 状态 | 证据 |
|---|---|---|---|
| vu_headless_selfcheck | `round10_reg_vu_headless_selfcheck.txt` | PASS failures=0 | `STATUS: PASS (failures=0)`；V00–V12b 全过 |
| ee_table_selfcheck | `round10_reg_ee_table_selfcheck.txt` | PASS | `STATUS: PASS (failures=0)`；missing/ policy/ContinueToTarget/SkipCallDebug 全 OK |
| recomp_feedback_selfcheck | `round10_reg_recomp_feedback_selfcheck.txt` | PASS | `all 4 chains verified` |
| gl1（context/VS/FS/FBO/readback） | `round10_reg_gl_selfcheck.txt` | PASS | `STATUS: PASS` |
| gl2（backend ready/prim） | `round10_reg_gl_selfcheck2.txt` | 待复核 | 日志尾部未含 STATUS 行，待重跑回填 |
| gl3（Sprite-2v） | `round10_reg_gl_selfcheck3.txt` | PASS | `CASE5(Sprite-2v) accepted=1 pixel_match=1 -> PASS` |
| gl_hw（PureGPU-PBO / Mixed-Pull） | `round10_reg_gl_selfcheck_hw.txt` | PASS | CASE1/CASE2 均 PASS；pboReadbacks=1 pboWaits=1 |
| gs_compare（C_ABE / D_xyOffset） | `round10_reg_gs_compare_selfcheck.txt` | PASS | `STATUS: PASS` |
| cpu_present（30 帧整帧 Present） | `round10_reg_cpu_present_selfcheck.txt` | PASS | `pixel_match=PASS`；ms/frame 5.415 |
| dx11_compare | `round10_reg_dx11_compare_selfcheck.txt` | DIFF（既有残留） | H_Solid_CT16S edgeDiff=1168；I_Z32 fallback=1 zDiff=0 PASS（默认关口径） |
| gl_b1_b8 | `round10q47_selfcheck_gl_b1_b8.txt` | FAIL | B1_B2/B3/B6 哨兵 0xFFFFFFFF；B5_B8 diff=2500 fallback=1；B7 f2/f4 sourceFbp=0；B4 PASS |

## 第 1 项：Z32 深度收尾

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 深度模块接口 | `depth_target.h:103-105` AcquireDsvSlot；`:108` ResolveDirtySlotsToHostVram；`:126-140` DepthSlot；`:43-50` Stats | 已核对 | — |
| 深度模块实现 | `depth_target.cpp:310` ResolveSingleSlot；`:381` AcquireDsvSlot；`:435` 淘汰前回读；`:455` ResolveDirtySlotsToHostVram；`:111` InvalidateVramCache | 已核对 | 槽/staging 跨帧复用与围栏生命周期待实测 |
| Backend 调用链 | `backend.cpp:387-390` 初始化；`:464-471` 门控透传；`:609` 失效；OMSetDepthStencilState `:1209/:1292/:1635`；**无 OMSetDepthStencilView** | 已核对 | Acquire/Resolve 接线落点（BindAndDrawBatch/Group、Present/ReadVram/SnapshotVram）待子代理2 落地 |
| HLSL 整数 Z 路径 | `gs_uav_ps.hlsl:24-37` DsToUint32；`:244-248` zOld/掩码；`:251` 比较；`:330-333` 深度写回 | 已核对 | 286 zDiff 来源（swizzle 地址/尾数/掩码/比较方向）待逐像素 dump |
| zbp<<5 换算 | `backend.cpp:236/:1121`；swizzle flag `:252/:1135` | 已核对 | 页/块单位口径待 agx 拍板 |
| 实测残留 | `round9q5...z32.txt:21` I_Z32 zDiff=286；`:15` F_ZWrite edgeDiff=506 cpuOnly=506；`round10q5...q5_compare_off.txt:7` Z24 depthDiff=6487；`:8` Z32 depthDiff=17601；`:9` 默认关 PASS | 已核对 | 506 是深度拒绝差还是覆盖差待实测 |
| 夹具落位 | `smoke/gs_dx11_q5_compare_test.cpp:5-10`；`CMakeLists.txt:454-457` PUBLIC include/ PRIVATE src/lib/gs/dx11；`compile_q5_compare.bat:6-7/:20` 双 -I | 已核对 | HEAD tests target include 目录口径待 agx 确认 |

## 第 2 项：Q4 FFmpeg 剩余

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| MPEG 池接口 | `ps2_mpeg_frame_pool.h:26-85`；`pushDecodedFrame:49`；`extractFrontRaw8:56-58`；`convertFrontToRgba32:61-62`；`popFront:65`；`resetQueue:41`；`kRingCapacity=4:29` | 已核对 | 最小子集接线点（GetPicture/RGBA/RAW8/Flush/ClearRefBuff/Delete/Reset）待落地 |
| MPEG.cpp 现状 | `MPEG.cpp:1-22` 未 include 池；`MpegDecodedFrame:28-34` rgba；`convertFrame:365/:413-415`；`receiveFrames:335`；`writeDecodedFrameToGuest:1689` 调用 `:2411`；出队 `:2361-2362`；clear `:1086`；Flush `:1852`；ClearRefBuff `:1950`；Delete `:2065`；Reset `:2502` | 已核对 | 帧序/背压/清池深手术口径待联调 |
| 音频挂钩点 | `ps2_audio_stream.cpp:279` submit；`:282` append；`:287` g_pushedFrames；源 48000/2ch S16 `:117/:122/:182`；直通 no-op `:289` | 已核对 | swresample 真实重采样未接；声道布局/帧计数待真机对照 |
| 重采样接口 | `ps2_audio_resampler.h:23-26` resampleS16；`:29-32` 线性参考；`:35-36` verifyAb | 已核对 | 挂 submit 还是 fillHostAudio(`:130-138`) 待 agx 拍板 |
| 探针/降级门控 | `ps2_ffmpeg_config.cpp:112` LoadLibraryExA；`:138` FORCE_MISSING_DLL；`:156-172` 各开关 hasCore* 门控；`:198-201` override 钩子 | 已核对 | 无 FFMPEG_DIR 键；真机缺库隔离方式（PATH 去 bin / 新增目录键）待确认 |
| 离线降级日志 | `round9q4_selfcheck_ffmpeg_degrade_offline.txt`（缺库后核心全 false、线程钳 2、截图魔数） | 已核对 | 实机降级验证待实测 |

## 第 3 项：Q6 S2 / S3 / D9

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| EE 分派接口 | `ps2_runtime.h:316` RecompiledFunction；`:342` replaceFunction；`:345` lookupFunction；`:346` hasFunction；`:347-353` dispatchGuestBranch | 已核对 | — |
| EE 分派实现 | `ps2_runtime.cpp:1227-1267` 稠密表；`dispatchGuestBranch:1502`；检查点 `:1516`；非调用采样 `:1528-1553`；promoted 守卫 `:1583-1621`；LookupPromoted `:1590-1591`；lookupFunction 回退 `:1625`；调用 `:1629`；异常态记录 `:1632-1643` | 已核对 | 新分派表与稠密表/promoted 边界待 agx 确认 |
| EeScheduler 现状 | `ee_scheduler.h:285-287` 反馈绑定/切片预算/标脏；`:449-454` 私有成员；`:291` checkpointDue；`:293` accountCycles | 已核对 | 无 runSlice/lookupRecompiled/invokeRecompiled/runSliceBaseline；不套 OS 线程改造 |
| 配置位 | `ee_recomp_config.h:13-17` fastDispatch/nativeState/closedLoop/safepoints/sliceCycles；解析 `:63-67`；默认全 0 | 已核对 | 安全点/闭合循环周期与 checkpointDue 对齐方式待联调 |
| VU1 现有成员 | `ps2_vu1.h:226-267`（管线/Ready/最新写/反馈统计/代码代际） | 已核对 | 缺 native 缓存/undoLog/stats/inFlight/桥接/守卫谓词 |
| VU1 脚手架 | `ps2_vu1_native_blocks.h:15-21` Tier；`:43-48` Config；`:76-93` PairDesc；`:96-111` CompiledBlock；`:114-125` RunStats；`:128-162` BlockCache；`:191-201` FmacSticky；`:204-222` Undo 写；`:229-242` 校验/标志；`:245-250` PairFn；`:259-269` ExecuteWithUndo | 已核对 | 核心接入闭环（TryEnter→BeginRun→Execute→Rollback）待落地 |
| VU1 core 钩子 | `ps2_vu1_core.cpp:29-30` 总闸缓存；`:1704-1713` 反馈计数；`:1724-1740` native 门控钩子；`:1735` 待绑守卫/UndoLog；`:1738` ShouldDeclineNativeEntry；`:1740` 接入顺序注释 | 已核对 | UndoLog 方法名以 HEAD `BeginRun/RollbackAndReturnFalse` 为准 |
| D9 helper | `gs_dx11_present_helper.h:47-73`；`PreparePresent:60`；Input `:16-27`；Result `:29-36`；Stats `:38-45` | 已核对 | backend 未集成；DX11 Present `:887` 为 CPU-delegate 无线性 RGBA 源 |
| 验收回归 | 见上表 11 项 | 已核对 | S2/S3/D9 落地后须全量重跑 |

## 第 4 项：GL 余留 FAIL

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 哨兵定义 | `gl_b1_b8_selfcheck.cpp:76-92` CompareFrames；宽高/像素数不一致 → `0xFFFFFFFF` `:80` | 已核对 | 非未初始化 sentinel/非 flush 问题；含义=GL Present 空帧或 PBO 帧尺寸 stale |
| B1_B2 | `:97-207`；Present `:198-199`；ReadVram `:203-205`；日志 `:7` readvram 0xFFE04020 vs 0xFF112233 | 已核对 | 路径 C 收割帧尺寸/内容待核 |
| B3 | `:214-259`；redCenter `:256`；日志 `:10` redPx=0x80282800 | 已核对 | 混合 RT host 同步后 Present 空帧待核 |
| B6 | `:306-309`；日志 `:12` | 已核对 | RT 高度/显示矩形截断待核 |
| B5_B8 | `:366-375`；alphaCheck `:371`；fixPx `:372`；判据 `:373`；日志 `:21` diff=2500 dstAlpha=0x40 fixR=200 fallback=1 | 已核对 | 双源路径未开；HD4400 能力待实测 |
| B7 | `:383-425`；f2 `:414` 期望 16；f4 `:421` 期望 0；日志 `:25` f2_fbp=0 f4_fbp=0 hwActive=1 | 已核对 | 跨源拒旧槽 `gl_vram.cpp:1052-1058`；双槽流水/三槽或重提交方案待 agx |
| B4 | 日志 `:29-40`；`:40` deviceLost=1 hwActive=0 PASS | 已核对 | 无 UAF，保留 |
| Backend Present 路径 | `gs_gl_hw_backend.cpp:1059`；Fallback `:1066/:1072`；路径 A `:1090-1095`；路径 B `:1099-1114`；路径 C `:1116-1156`；Harvest `:1139`；Submit `:1140`；阻塞收割 `:1143-1146`；sourceFbp 填充 `:1148-1155`；回退 `:1184` | 已核对 | 需补路径标号/harvested/outW/outH/pixels.size 日志定位 |
| PBO 槽 | `gs_gl_vram.cpp:953` Submit；`:989-991` 槽宽高/fbp；`:1028` Harvest；`:1052-1058` 跨源拒绝；`:1075` 字节数；`:1077-1083` MapBufferRange；槽结构 `gl_vram.h:247-256` | 已核对 | 跨源 fbp 回收/复用语义待联调 |
| 双源能力 | `gs_gl_config.cpp:128` env 默认关；`gs_gl_shaders.cpp:375-376` maxDualSource≥1 判定；`:407` useDualSrcFs；`gs_gl_state.cpp:159-160` Src1Alpha；`:397` MapGsAlphaBlend；`:407` 写 Alpha 未开双源回退 | 已核对 | HD4400 GL4.3 是否支持 `GL_ARB_blend_func_extended` 待实测；不支持则记 CPU 回退原因 |

## 第 5 项：Q3 反馈引擎长 trace 复核

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 合成 trace 结果 | `round9_profiling_feedback.txt:2-7`：3600 帧/60 窗/promoted=12/49152B；收敛 300；switches=0 rollbacks=0；avg 3.31µs p95 4.30 max 120.70；worker 0.00%；哈希 match；guards PASS | 已核对 | 离线合成，不作默认开依据 |
| 短 trace 源码 | `recomp_feedback_profiling.cpp:31/:32` 3600/60；`:100` maxSwitches=6；`:154/:155` Lookup/Hit；`:168` frameTime；`:218-219` 收敛；`:248-250` 统计；`:324-325` 双跑哈希 | 已核对 | 无多窗口/多策略切换/退化注入 |
| 长 trace 源码 | `recomp_feedback_profiling_long.cpp:31` 36000；`:32` 60；`:33` 12000/24000 退化注入（fallback 抖动+冷块 churn）；`:105` maxSwitches=6；`:192-193` fallbackCount 注入；`:236-237` 收敛；`:268` rollback；`:273` switch；`:348` switch≤6；`:355-358` 输出 | 已核对 | 长 trace 无结果日志（`round10q5_build_profiling_long.log:1` 仅源码名），待实跑回填 5 项指标 |
| 默认开阈值 | <200µs/帧、≤一核 10%、≤2MB、收敛帧数稳定、双跑哈希一致 | 静态口径 | 真机/真实 trace 复核待实测；是否作为硬性默认开条件待 agx 拍板 |

## 第 6 项：既有 DIFF（C16/CT16S 等，P3）

| 用例 | 日志证据 | 状态 | 待验证 |
|---|---|---|---|
| B_CT32 colorDiff=547 | `round9q5...z32.txt:4`（镜像开关下已 0） | 已核对 | 镜像开关外残留口径待核 |
| G_Solid_CT16 colorDiff=1126 | `round9q5...z32.txt:17` firstDiff(162,70) | 已核对 | C16 swizzle 地址/色彩映射待核 |
| H_Solid_CT16S edgeDiff=1168 | `round9q5...z32.txt:19`；`round10_reg_dx11_compare_selfcheck.txt` 同值；cpuOnly=795 dxOnly=373 | 已核对 | 边缘覆盖 + 双向超出 Bbox 待核 |
| A_Solid edgeDiff=253 | `round9q5...z32.txt:2` | 已核对 | 既有边缘残留 |
| round10q5 夹具 ABE/MultiFBP/CT32/CT16/T8 | `round10q5...q5_compare_off.txt:3-6` colorDiff 25699/25/215/136 | 已核对 | 优先级低于第 1–4 项 |

## 本轮未定位 / 待实测汇总

1. Z32 两条路径逐像素 dump（zOld/zv/ztst/zmask/zte/date/datm）定位 286 与 506。
2. HD4400 双源混合能力（`PS2X_GL_DUAL_SRC_BLEND=1` 实跑 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS`）。
3. 长 trace（36000 帧 + 退化注入）5 项指标实跑回填；真机/真实 trace 复核。
4. FFmpeg 缺库实机降级（env 隔离后各核心 false、线程钳 2、截图魔数）。
5. EE 新分派层表结构/清槽时机；VU1 native 成员与 UndoLog 回滚闭环；D9 helper 后端集成。
6. GL B1/B2/B3/B6 空帧路径标号与 PBO 帧尺寸日志；B7 跨源收割方案。
