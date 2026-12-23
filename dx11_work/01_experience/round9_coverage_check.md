# round9 六项覆盖核对表（子代理1）

口径：已核对文件/行号来自本轮只读源码；「未定位/待验证」标待实测。round6/7/8 产物未改动。

## 第 1 项：VU 真实微码夹具

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 现有夹具与快照哈希 | `smoke/vu_headless_selfcheck.cpp:34-76/:83-93`；日志 `round8_selfcheck_vu_headless_selfcheck.txt` PASS EXIT=0 | 已核对 | 12 个指令族夹具待编码 |
| VU1State 字段 | `ps2_vu1.h`（vf/vi/acc/q/p/i/r/mac/clip/status/pc/cycles/ebit/top/itop/branch*） | 已核对 | 字段位宽/初值口径以解释器为准 |
| 执行签名 | `ps2_vu1.h:51-55/:57-60/:237` | 已核对 | XGKICK/GS 回调触发面待穷举 |
| 字段编码宏 | `ps2_vu1_detail.h:7-19`（FD/FS/FT/DEST/BC/LIT/LIS/LID/VIT/VIS/VID） | 已核对 | upper/lower 位域拼装示例待夹具落地 |
| upper 操作码 | `ps2_vu1_upper.cpp:190/:210/:195/:215/:200/:205/:227/:75/:86/:291/:327/:385/:130/:155/:150/:140/:165/:160` | 已核对 | MAX/MINI/OPMSUB 边界口径待夹具 |
| lower 操作码 | `ps2_vu1_lower.cpp:84/:100/:116/:142/:158/:167/:202/:210/:263/:272/:284/:293/:305/:319/:333/:346/:359/:372/:398/:402/:729/:757/:772/:531/:75` | 已核对 | EFU 排队延迟/P/Q 写回口径待夹具 |
| 参考夹具 | round8 `code_q4`（`recomp_headless_selfcheck.cpp`、`ps2_vu1_selfcheck.h`）；round7 code_q3 自检 | 已核对 | 跨轮夹具可复用部分待子代理2 对接 |

## 第 2 项：Q2 分阶段合入

| 阶段 | 补丁 | 证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|---|
| S1 地基 | code_q4 q_01/q_02 | `ee_recomp_config.h`/`ee_native_state.h`/`recomp_fastpath_proto.h`/`recomp_selfcheck.h`/`ps2_vu1_native_blocks.{h,cpp}` 在库 | 已核对 | 离线工具链编译口径 |
| S2 EE 快分派 | code_q4 q_03/q_04/q_05 | 调度安全点/闭合循环补丁自述；EE 接口 `ps2_runtime.h:337/:339-348` | 已读补丁 | EeScheduler 检查点位置与周期对齐待联调；中断/异常/COP0/SMC 红线需自检覆盖 |
| S3 VU1 native | code_q4 q_06/q_07 | `ps2_vu1.h`/`ps2_vu1_core.cpp` 块级入口/编译/执行补丁 | 已读补丁 | FMAC sticky/红旗/CLIP/延迟槽/碰撞/vi 回绕/XGKICK 守卫清单待自检；代码代际失效口径 |

## 第 3 项：Q3 反馈引擎接线

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 已落地库 | `recomp_feedback_config.h`、`recomp_feedback.h`、`src/lib/recomp_feedback.cpp`、`recomp_feedback_selfcheck.cpp`；日志 `round8_selfcheck_feedback.txt` PASS EXIT=0 | 已核对 | — |
| 成员接入现状 | `ps2_runtime.h/.cpp` grep feedbackEngine/LookupPromoted/RecordBlockHit/eeSliceBudget 0 命中 | 已核对 | 成员值/指针持有方式、初始化落点待定 |
| 成员挂接补丁 | code_q3 q_02_2/q_03_2/q_05_2：`feedbackEngine_`、`l3Specializer_`、`loadedCodeImageHash64_`、`FeedbackEngine()`、`Initialize/Reset/ShutdownFeedbackSubsystem`、`AttachFeedbackEngine`、`OnDeviceLostLocked` | 已读补丁 | DX11 后端热切参数与计数器成员待补 |
| EE 分派接线 | code_q3 q_06_3_1：`DispatchEeBlock` + `ComputeEeBlockFingerprint64` + LookupPromoted/Hit/Fallback | 已读补丁 | 与现有 `dispatchGuestBranch:342-348` 的正交关系待核 |
| 调度切片接线 | code_q3 q_07_3_2：`EeScheduler::RunSliceCheckpoint`，eeSliceBudget 钳制 256..4096 | 已读补丁 | 检查点位置、周期口径 |
| VU1 块计数接线 | code_q3 q_08_3_3：`ExecuteMicroBlock` + `ComputeVu1MicroHash64` | 已读补丁 | 块哈希口径与 native_blocks 一致性 |
| Present 遥测接线 | code_q3 q_09_3_4：`Present` 末尾 FrameTelemetrySample + RecordFrameAndTick + 白名单热切同步 | 已读补丁 | 后端帧计数器/时间戳成员待补；GL/DX11 双侧落点 |
| 目标机验收 | 收敛帧数、<200µs/帧、后台≤一核10%、≤2MB、CRC 持久化/失效 | 静态口径 | 全部待实测回填 |
| L2/L3 | `recomp_l3_specializer.h`；PGO 离线导出 | 列为 P2 方案 | 本轮不要求落地代码 |

## 第 4 项：Q1 FFmpeg 挂接

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 休眠接口 | `ps2_mpeg_frame_pool.h:26/:38/:41/:44-45/:49/:56/:61/:65`；`ps2_audio_resampler.h:9/:18/:23/:29`；`ps2_recorder.h:15/:27/:37/:41/:43/:48/:51/:54/:57` | 已核对 | — |
| 主线引用核对 | `src/` 内仅三 TU 自引用；MPEG.cpp/音频/后端 Present 无调用 | 已核对 | — |
| MPEG 写回点 | `Kernel/Stubs/MPEG.cpp:2471/:2475/:2454/:2617/:2652/:2668-2669/:2687-2690/:2709-2710/:2558-2566`；队列 `:94/:180/:359/:389` | 已核对 | 零拷贝池替换旧 deque 的异常回退；ring-fed 水位 |
| 音频混音点 | `ps2_audio_stream.cpp:278-287` submit；`fillHostAudio :125/:188`；48000 `:116` | 部分核对 | 声道布局/帧计数在 submit 与回调间传递口径待定位 |
| Present/截图点 | GL `gs_gl_hw_backend.cpp:1038/:1112-1116/:1121`；DX11 Present 路径 | 部分核对 | recorder/截图挂接顺序待落地 |
| DLL 降级 | `cmake/CopyFfmpegDlls.cmake:1-16/:19-37/:40-55/:58-71`；配置开关默认 false | 已核对 | 缺 DLL 报错、OFF 不导入库、随包、LGPL notice 待复测 |

## 第 5 项：round6 遗留

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| CT32 解码槽位 | HEAD `gs_dx11_vram.h:176-177` Buffer texBuf_/texSrv_；`mirrorDirty_/mirrorNeedsFullSync_ :188-189`；索引 `gs_dx11_clut_state.h:3/:53/:88-89`；留档 `gs_dx11_non_indexed_tex.h:31-119`（16 槽/32MiB/`EnsureTexSrv:66-69`/`ComputeCoveredPages:57`/`InvalidatePages:62`） | 已核对 | 留档件未拷入 HEAD；接入后端 t1 采样；B_CT32 colorDiff→0 待实测 |
| I_Z32 深度 | `gs_dx11_eval.cpp:32-34/:231-232`；`gs_dx11_vram.cpp:4`；后端绑定 `:1033/:1102/:1444`；zmask 页 `:594-595`；配置 `gs_dx11_config.h:104` `enableZ32Depth=false`；留档 `gs_dx11_depth_target.h:35-55`（8 槽/D24S8/D32F/DSV-SRV） | 已核对 | 留档件未拷入 HEAD；HW_RT SV_Depth 生命周期；Z32 D32F 尾数有损边界 |
| V2 batcher 夹具 | HEAD `gs_dx11_batcher.h:119` `GSDx11BatcherV2`；接口 `:128-159`；键 `:61-87`；提交 `:101-117`；配置 `gs_dx11_config.h:110-114`；夹具 code_q6 `dx11_batcher_v2_selfcheck.cpp:226-231/:245/:253/:269-273` | 已核对 | 夹具拷入 smoke 并按 HEAD 对齐；三路径真机对照待实测 |
| Q7 present helper | code_q6 `gs_dx11_present_helper.h/.cpp`；HEAD 后端 grep presentHelper_/ResolvePresentMode 0 命中 | 已核对 | helper 未落地；接入点与上传规划待联调 |
| Ninja/sccache | `dev_build_ninja.ps1`（独立目录；开关；cmake 参数；sccache 统计）；未冷 configure | 已核对 | 本机工具可用性；T0–T3 耗时/命中率待实测；不可用给替代方案 |
| ReleaseMode | `cmake/ReleaseMode.cmake:3/:9/:16/:17/:39-51/:65-69/:75-83` | 已核对 | LTO×PCH/unity/sccache；基线指令集；fast-math 禁令待实测 |

## 第 6 项：GL B1–B8

| 编号 | 主题 | HEAD/日志证据 | 现状 | 待验证 |
|---|---|---|---|---|
| ABI | 编译错误 | `round8b_build_gl_b1_b8.log`：`:33` C2065 GSXyOffsetReg；`:99/:100` C2397 float→u8；`:143-145/:286-287` C2397 u8→float | 待适配 | 按 6.2 映射表逐元素改写；清零错误后实跑 |
| ABI | HEAD 字段 | `gs_types.h:103-118` GSVertex 13 字段；`:143-157` GSTex0Reg 12 字段；`:159-163` GSXYOffsetReg | 已核对 | 旧 harness 布局与 HEAD 类型映射 |
| B1 | 纹理 swizzle + 非零 FBP | vram ComputePixelOffset；`gs_gl_pages.h:143`；夹具 `:61-123` | 待实测 | 非零 fbp 回拷、epoch 失效重采样 |
| B2 | CLUT CSA 偏移/环绕 + 页序号失效 | `gs_gl_hw_backend.cpp:52/:57`；`gs_gl_state.cpp:237` | 部分落地 | 256 环绕、回拷页序号/纹理 epoch 失效 |
| B3 | 混合 RT host 写不盖 GPU 像素 | `gs_gl_vram.cpp:1031-1051`；夹具 `:128-170` | 待验证 | 双 Pull 口径；整 RT 上传不误盖 |
| B5 | 单/双源 Alpha 分路；FIX>128 回退 | `gs_gl_state.cpp:139-217`；夹具 `:208-265` | 待验证 | dstAlpha 不翻倍；FIX=0xC0 回退 CPU；CPU Oracle 对照 |
| B6 | 按 bbox 高度申请 RT | `gs_gl_vram.cpp:395-396/:404/:419-420/:509` | **待修** | minHeight 改用 bbox 高；缓存键含高度；尺寸不符重建 |
| B7 | PBO fbp 切换 + Path B 交错 | `gs_gl_vram.cpp:887-932/:934-1019/:936/:970`；夹具 `:270-307` | 部分落地（源 fbp 校验已修） | Path B 交错 fence/槽生命周期；跨帧源一致性 |
| B8 | 外部上下文全量失效 | `gs_gl_hw_backend.cpp:34/:285/:1274`；`gs_gl_device.cpp:452-456` | 部分落地 | 外部上下文复用时状态/uniform 全量失效边界 |
| 排除项 | 误报复核 | `fbp*32` 公式；ATST 映射 `gs_cpu_backend.cpp:359-377` | 已排除 | — |

## 本轮未触碰既有产物（留痕）

- round6/7/8：`round6_*.md`、`round7_*.md`、`round8_*.md`、`round7/round8_impl_report.md`、各 `selfcheck_*.txt`、`build_*.log`、`code_q1..q6/`、`live/`。
- 源码树 round6/7/8 未提交改动：未改、未删、未覆盖。
