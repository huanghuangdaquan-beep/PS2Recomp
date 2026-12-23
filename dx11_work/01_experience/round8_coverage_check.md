# round8 六项覆盖核对表（子代理1）

口径：已核对文件/行号来自本轮只读源码；「未定位/待验证」项在主报告中标注待实测。round6/7 产物未改动。

## 第 1 项：headless PS2Runtime / VU 自检脚手架

| 子项 | 已核对文件 : 行号 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| GS 抽象基类纯虚 | `include/runtime/gs/gs_backend.h:13-33`（14 方法） | 已核对 | 桩内各方法返回口径需在落地时定型 |
| GS 前端构造/后端注入 | `include/runtime/gs/gs_frontend.h:102/:105/:107/:244` | 已核对 | — |
| PS2Runtime 构造/initialize/成员 | `include/ps2_runtime.h:285-288/:445/:447/:454/:456/:458/:460/:494/:503-504` | 已核对 | initialize 内部子系统依赖（窗口/音频/文件/ROM/IOP）未逐行展开 |
| EE 函数表/调度接口 | `ps2_runtime.h:311/:337/:339-341/:342-348` | 已核对 | SMC 脏标记/中断注入钩子在 headless 下的可行性待验证 |
| PS2Memory 代码地址判定 | `include/runtime/ps2_memory.h:365` `isCodeAddress` | 已核对 | 受控 rdram 布局夹具待补 |
| VU execute/resume 签名 | `include/runtime/ps2_vu1.h:51-55/:57-60/:237/:243-245` | 已核对 | GS 回调路径（XGKICK/越界写回）触发面未穷举 |
| 现有 smoke 构建 | `03_impl/smoke/compile_vu_headless.bat`、`compile_ee_table.bat`；链接 `baseline_build/ps2xRuntime/Release/ps2_runtime.lib` | 已核对 | 无 vcxproj/cmake；新夹具沿用 cl 命令行方式 |
| 已有自检覆盖 | `vu_headless_selfcheck.cpp:103-118`；`ee_table_selfcheck.cpp:41-75` | 已核对 | VU 逐 lane 期望值夹具、EE 表内注册-回读-回调夹具待补 |

## 第 2 项：Q2 留档补丁分阶段合入

| 补丁 | 落点（补丁自述） | 前置自检 | 红线 | 状态 |
|---|---|---|---|---|
| q_01 | `ps2xRecomp/src/lib/function_emitter.cpp` 14-235（去逐指令 PC 回写/安全点/闭合循环/切片） | recomp 离线工具链构建；不编 baseline | PC 回写、调度/异常/分支返回 | 已读补丁头；未逐行核对工具链源码 |
| q_02 | `ps2_runtime.h` 公共接口增补（`hasPendingRecompSafepoint`/`handleRecompSafepoint`/`eeSafepointControl`） | EE 调度对照夹具 | 中断/异常/COP0/SMC/强制回退 | 已读补丁；`m_eeSafepoint` 尚未入仓 |
| q_03 | `ps2_runtime.cpp` 1475-1533 后 `handleRecompSafepoint` 实现 | S2 编译通过 | 同上；周期口径对齐 | 已读补丁；调度主路径未逐行复核 |
| q_04 | `Kernel/EeScheduler.cpp` 295-306 闭合循环快路径 | S3 落地；切片周期自检 | 缺函数/安全点/中断交还 | 已读补丁；EeScheduler 源码未展开 |
| q_05 | `ps2_vu1.h` private 尾部 native 签名 | VU 位级快照夹具 | 活跃管线/XGKICK/分支/E-bit/停机/延迟槽 | 已读补丁 |
| q_06 | `ps2_vu1_core.cpp` 1682-1727 native 入口守卫 | S5 编译；VU 逐 lane 对照 | FMAC sticky/红旗/CLIP/碰撞/vi 回绕/XGKICK | 已读补丁；core 循环未逐行复核 |
| q_07 | `ps2_vu1_core.cpp` 文件末 `compileNativeBlockAtPc` 实现 | S6 守卫跑通 | 代码代际失效；层级可降级 | 已读补丁；`ps2_vu1_native_blocks.{h,cpp}` 已在库 |
| q_08 | `ps2_runtime.cpp` initialize 末尾熔断接线 | q_02 `m_eeSafepoint`；`recomp_selfcheck.h` 在库 | 熔断只回退基线 | 已读补丁 |

## 第 3 项：Q3 反馈闭环接线

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| 已落地库 | `recomp_feedback_config.h`、`recomp_feedback.h`、`src/lib/recomp_feedback.cpp`、`recomp_feedback_selfcheck.cpp`；round7 报告 Q3 节 | 已核对 | — |
| 离线自检 | `round7_selfcheck_feedback.txt` all 4 chains verified, EXIT=0 | 已核对 | — |
| 成员接入现状 | `ps2_runtime.h`/`ps2_runtime.cpp` grep `feedbackEngine`/`RecompFeedbackEngine` 0 命中 | 已核对 | `feedbackEngine_` 入 PS2Runtime/GS 的持有方式（值/指针）待定 |
| q_01_5 EE 分派查表 | 补丁：`LookupPromoted(EeBasicBlock,...)` + Hit/Fallback | 已读补丁 | 快路径签名 `bool (*)(PS2Runtime*,uint32_t)` 与编译产物 ABI 待核 |
| q_02_5 调度切片预算 | 补丁：`CurrentHotState().eeSliceBudget`；默认 1024 钳制 256..4096（`recomp_feedback.cpp:133`） | 已核对 | 与 EeScheduler 检查点位置对齐待联调 |
| q_03_5 VU1 块计数 | 补丁：`RecordBlockHit/RecordBlockFallback(Vu1MicroBlock,...)` | 已读补丁 | 域/key/哈希口径需与 native_blocks 一致 |
| q_04_5 Present 遥测+热切 | 补丁：`FrameTelemetrySample` + `RecordFrameAndTick` + 白名单状态同步 | 已读补丁 | GS 侧帧计数器/帧时间戳成员尚缺，需补 |
| 目标机 profiling 数字 | 收敛帧数/<0.2ms 每帧/后台≤一核10%/≤2MB/CRC 持久化 | 静态口径 | 全部待实测回填 |
| L2 离线 PGO / L3 特化缓存 | 主报告 3.5 | 列为 P2 方案 | 本轮不要求落地代码 |

## 第 4 项：Q1 挂接

| 子项 | 已核对文件 : 行号 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| MpegZeroCopyPipeline 接口 | `include/runtime/ps2_mpeg_frame_pool.h:26/:38/:41/:44-45/:49/:56/:61/:65/:70/:78` | 已核对 | ring-fed/vsync 等待队列水位待实测 |
| Ps2AudioResampler 接口 | `include/runtime/ps2_audio_resampler.h:9/:18/:23/:29` | 已核对 | 混音输出回调精确行号、帧计数/声道布局待定位 |
| Ps2Recorder 接口 | `include/runtime/ps2_recorder.h:15/:27/:37/:41/:43/:48/:51/:54/:57` | 已核对 | Present 取帧 RGBA 来源路径待接 |
| FFmpeg 运行时配置 | `include/runtime/ps2_ffmpeg_config.h:12/:15-34/:42`；IPU 加速器 `ps2_ipu_ffmpeg.h:21/:32/:37/:40` | 已核对 | — |
| MPEG 写回 guest 点 | `Kernel/Stubs/MPEG.cpp:2471/:2475/:2454`；逐宏块 `:2617/:2652/:2668-2669/:2687-2690/:2709-2710`；ring 出队 `:2558-2566` | 已核对 | 零拷贝池替换 `std::deque` 的边界异常回退路径待设计 |
| 音频混音点 | `ps2_audio.cpp:103/:121/:225/:297`；`ps2_audio_stream.cpp` 输出回调 | 部分核对 | **待定位**：输出 submit/mix 行号与采样率/声道转换位置 |
| Present/截图点 | `glhw/gs_gl_hw_backend.cpp` Present 收割；`gs_dx11_backend.cpp` Present | 部分核对 | recorder 挂接顺序（Present 成功后）待落地 |
| DLL 拷贝/降级 | `cmake/CopyFfmpegDlls.cmake:1-16/:19-37/:40-55/:58-71`；配置开关默认 false | 已核对 | 缺 DLL 报错路径、`PS2X_ENABLE_FFMPEG=OFF` 不导入库、随包/LGPL notice 待复测 |

## 第 5 项：round6 遗留

| 子项 | 已核对证据 | 状态 | 未定位 / 待验证 |
|---|---|---|---|
| R6-D2 CT32 解码槽 | `gs_dx11_clut_state.h:3/:53/:88-89`；`gs_dx11_eval.cpp:37-53`；`gs_dx11_vram.cpp:688-693`；后端 SRV 绑定 `gs_dx11_backend.cpp:1022/:1089/:1430`；compare 残留 B_CT32 diff=800 colorDiff=547 | 已核对 | R8G8B8A8 Texture2D+SRV 缓存设计待落地；colorDiff 降 0 待实测 |
| I_Z32 深度回退 | `gs_dx11_eval.cpp:32-34/:231-232`；`gs_dx11_vram.cpp:4`；后端深度绑定 `:1033/:1102/:1444`；zmask 页跟踪 `:594-595` | 已核对 | HW_RT SV_Depth 生命周期补齐待实测；CPU 回退现状正确 |
| Q6 V2 三绘制路径 | 单批 `:920-1048`；分组 `:1065-1192`；实例化 `:1401-1485`；批键 `:554`；解绑 `:1045-1048/:1189-1192/:1483-1485` | 已核对 | 三路径真机对照未做；HD4400 图元/帧时间待实测 |
| Q7 D9 present helper | `code_q7/fragments/.../gs_present_upload_helper.h:77-204`（直传条件 `:102-104`；alpha 全 FF `:107-117`；残余列 `:139-148`；尾部清行 `:183-190`；`PS2X_UPLOAD_OPTIMIZE=0` 回退） | 已核对 | 未接入后端；帧时间/像素一致性待实测 |
| Ninja/sccache | `03_impl/dev_build_ninja.ps1`（独立 `dx11_work/ninja_build`；开关；cmake 参数 `:66-102`；sccache 统计 `:122-125`） | 已核对 | **未执行冷 configure**；T0–T3 耗时/命中率待实测 |
| ReleaseMode LTO | `cmake/ReleaseMode.cmake:3/:9/:16/:17/:39-51/:65-69/:75-83` | 已核对 | LTO×PCH/unity/sccache 影响、基线指令集、fast-math 禁令待实测 |

## 第 6 项：GL 后端审计（重点）

| 编号 | 主题 | 证据 : 行号 | 严重度 | 验证状态 |
|---|---|---|---|---|
| G1 | RT→host 写回未标 hostNewer_，纹理陈旧风险 | `gs_gl_vram.cpp:1053-1122/:1118-1119/:1262-1308/:672/:730` | 中-高 | 待夹具/实跑验证 |
| G2 | 深度槽复用不清空；纹理尺寸固定 | `gs_gl_vram.cpp:489-504/:506-523/:519-521` | 中 | 待验证 |
| G3 | Present 双 PBO 跨源/跨帧旧帧像素 | `gs_gl_vram.cpp:887-932/:900-904/:918/:925/:927/:929/:934-1019/:991-992/:997-1008/:1012-1018` | 中 | 待验证 |
| G4 | owning 上下文跨线程无守卫 | `gs_gl_device.cpp:452-456/:460`；`gs_gl_device.h:353` | 中 | 待确认线程模型 |
| G5 | 旧 gl/ 后端固定 2048 FBO + 阻塞读回 | `gl/gs_gl_backend.cpp:33/:417-418/:429-439/:436` | 低-中 | 待实测帧时间 |
| G6 | 自采样 FBO 每帧建/删（性能） | `gs_gl_vram.cpp:618-643/:632/:643` | 低 | 待实测 |
| G7 | 索引域线性滤波口径待核 | `gs_gl_shaders.cpp:138-146` | 低 | 待对照 CPU 采样口径 |
| G8 | GL 深度测试默认关、Z 路径未闭环 | `gs_gl_config.cpp:125`；`gs_gl_state.cpp:383`；`gs_gl_hw_backend.cpp:862-865/:1268` | 低-中 | 待实测 |

**已排除误报**：`exactRtMatch` 的 `fbp*32` 公式（`gs_gl_pages.h:143`）；GLSL ATST 映射（对照 `gs_cpu_backend.cpp:359-377`）。

**已有自检日志**：`round7_selfcheck_gl3.txt` CASE1–5 PASS；`round7_selfcheck_gl1.txt` HD4400 4.3.0；`round7_selfcheck_hw.txt` CASE1/2 PASS + caps；`round7_selfcheck_compare.txt` C_ABE fallback=1（回退 CPU 后 diff=0）。

## 本轮未触碰的既有产物（清单留痕）

- round6：`round6_coverage_check_v3.md`、`round6_directions_delta.md`、`round6_rebuild_slow_directions.md`、`round6_directions_vu_ee_arch.md`
- round7：`round7_optimization_directions.md`、`round7_coverage_check.md`、`round7_agx_questions.md`；`round7_impl_report.md`；各 `round7_selfcheck_*.txt`、`round7_build_*.log`、`round7_rebuild_timing_*.txt`；`code_q1/q2/q3/`、`live/`
- 源码树 round6/7 未提交改动：未改、未删、未覆盖。
