# round7 源码盘点覆盖表（round7_coverage_check）

- 基线：HEAD `0681ef2`；只读静态盘点，未编译/未运行；未定位项标“待验证”，不伪造结论。
- 数据来源：`ps2xRuntime/**`、`ps2xRecomp/**` 源码定向 Read/Grep；round6 回执抽取件 `dx11_work/02_agx/round6/code_q11|q12|q13/`；历史 digest（`round2_incremental_digest.md`、`experience_digest_v2.md`）。
- 图例：✅ 已核对到 file:line；⚠️ 部分核对/有缺口；❓ 待验证（本轮未在源码定位）。

## 一、Q1 FFmpeg 接入

| # | 文件 | 行号 | 核对内容 | 状态 | 备注/缺口 |
|---|---|---|---|---|---|
| F-1 | `ps2xRuntime/CMakeLists.txt` | 246-251 | `PS2X_ENABLE_FFMPEG` 选项；Android 默认 OFF、其余 ON | ✅ | 默认 ON 口径与新路径默认关不冲突 |
| F-2 | 同上 | 259-261 | 预编译包 tag `n7.1-241205`、lgpl-amd64-shared URL | ✅ | 版本/镜像锁定待复核 |
| F-3 | 同上 | 269-282 | `ExternalProject_Add` 解压；BUILD_BYPRODUCTS 五个 .lib | ✅ | 无 configure/build/install |
| F-4 | 同上 | 285-318 | 五个 IMPORTED target（avcodec/avformat/avutil/swresample/swscale） | ✅ | |
| F-5 | 同上 | 320-334 | `ffmpeg` 接口链接 + 系统库（bcrypt/secur32/ws2_32/user32/advapi32/ole32/shell32） | ✅ | GPL 误链待 F7 复核 |
| F-6 | 同上 | 355-373 | `ps2x_stage_ffmpeg_runtime_dlls()` 暂存函数 | ✅ | 非 WIN32 直接 return |
| F-7 | 同上 | 525,605,619,703-704 | `PS2X_HAS_FFMPEG` 宏；runtime 链接 ffmpeg；EntryRunner 暂存；install DLL | ✅ | |
| F-8 | `ps2xRuntime/cmake/CopyFfmpegDlls.cmake` | 9,16-24 | glob `*.dll`；`copy_if_different`；无 DLL 即 FATAL_ERROR | ✅ | 离线机器构建失败风险（F6） |
| F-9 | `ps2xStudio/CMakeLists.txt` | 142-143 | Studio 目标挂接 DLL 暂存 | ✅ | |
| F-10 | `ps2xTest/CMakeLists.txt` | 103-104 | 测试目标挂接 DLL 暂存 | ✅ | |
| F-11 | `Kernel/Stubs/MPEG.cpp` | 12-14,61,242,256-259,272,274 | avcodec MPEG2VIDEO 解码器初始化路径 | ✅ | 仅 MPEG-2，无 MPEG-1/其他编码 |
| F-12 | 同上 | 305,309,339,435-438 | packet memcpy/send/receive；成员 parser/ctx/frame/packet | ✅ | |
| F-13 | 同上 | 365,382,385,392,413,417 | sws 上下文重建、SWS_BILINEAR、RGBA 向量分配、sws_scale | ✅ | 每帧 vector 分配（F1） |
| F-14 | 同上 | 485,1405-1413 | 帧队列上限 8；背压暂停喂包 | ✅ | 水位/超时计数缺（F8） |
| F-15 | 同上 | 1689,1696-1722 | `writeDecodedFrameToGuest` 逐行拷 guest RAM | ✅ | 零拷贝直写条件待验证（F1/Q1-4） |
| F-16 | 同上 | 448-460 | 无 FFmpeg 禁用 stub 类（报错日志） | ✅ | 运行期回退路径不完整（F6） |
| F-17 | 同上 | 631-632,962-995 | 手动 PSS/PSM 时序扫描与 PES PTS/DTS | ✅ | **未接 avformat 解封装** |
| F-18 | 全源码 | — | avformat 封装/编码/录像/截图导出业务代码 | ❓ | grep `avformat/encoder/MP4/recordFrame/SaveImage` 零业务命中（F4/F5 为新增） |
| F-19 | `src/lib/ps2_ipu.cpp` | 14-17,25-28 | IDEC/BDEC/VDEC/FDEC 命令枚举与控制位 | ✅ | |
| F-20 | 同上 | 433,451,458-468 | `runCommand/executeCommand` 分派 switch | ✅ | |
| F-21 | 同上 | 638,697,868,775,945 | VDEC/BDEC/IDEC/non-intra/intra 解码链 | ✅ | |
| F-22 | 同上 | 1048,1075,1093,577,612,615-617 | 逆 DCT/宏块输出/FDEC/CSC（RGB16/dither） | ✅ | |
| F-23 | `include/runtime/ps2_ipu.h` | 32-33,37,42,49,53,109,113,114,118-122 | FIFO/输入源/喂包/周期预算/输出 FIFO/队列/矩阵 CLUT 阈值 | ✅ | |
| F-24 | `Kernel/Stubs/IPU.cpp` | 53,94,99,104 | `sceIpuInit/RestartDMA/StopDMA/Sync` 桩 | ✅ | Restart/Stop/Sync 直接返回 0 |
| F-25 | `src/lib/ps2_audio_vag.cpp` | 26,73-105 | 手写 VAG ADPCM 解码（28 样本/块、4 系数滤波） | ✅ | 位级一致性未测（F3/Q1-2） |
| F-26 | `src/lib/ps2_audio.cpp` | 92,103,110,195,225,297 | 样本库/play/BGM 启发式/WAV 导出 | ✅ | |
| F-27 | `src/lib/ps2_audio_stream.cpp` | 13,29,46,66-99,116,120-123,166,181,240-267,278 | SPU2 环缓冲/自适应率/容量参数/录音 WAV/ submit | ✅ | |
| F-28 | 同上 | 147,158,61 | pushedFrames/latencyDroppedFrames/环内丢弃计数 | ✅ | underrun 计数见 `ps2_runtime.cpp:417` |
| F-29 | `Kernel/Stubs/Audio.cpp` | 468,513,518,523,528,530 | Synthesizer 样本读取桩 TODO | ✅ | 未实现 |
| F-30 | 全源码 | — | swresample `swr_/SwrContext` 使用 | ❓ | CMake 已链接（F-4/F-5），源码零命中，预留未用（F3） |

## 二、Q2 架构主线（模拟→原生 recomp）

| # | 文件 | 行号 | 核对内容 | 状态 | 备注/缺口 |
|---|---|---|---|---|---|
| A-1 | `Kernel/EeScheduler.cpp` | 157-333 | `run()` 调度主循环；选线程/查表/直调/抢占 | ✅ | Q12 快路径未合入 |
| A-2 | `include/runtime/ee_scheduler.h` | 267,268,269 | 检查点 32 / 分派 8 / 时间片 65536 常量 | ✅ | |
| A-3 | `src/lib/ps2_runtime.cpp` | 1190-1205,1229,1254-1287 | 函数表槽位/hasFunction/lookupFunction/missing 闭包 | ✅ | |
| A-4 | 同上 | 1475-1533 | 跨函数转移；非 call 置 PC 回调度；call 嵌套直调 | ✅ | |
| A-5 | `ps2xRecomp/src/lib/function_emitter.cpp` | 86,203-206,93-99 | 每函数 C++ 签名；每指令 PC 回写 + 翻译语句；resume switch | ✅ | |
| A-6 | `ps2xRecomp/src/lib/code_generator.cpp` | 226-264 | 翻译器分派链（special/regimm/cop0/fpu/mmi/vu） | ✅ | |
| A-7 | `ps2xRuntime/include/ps2_runtime.h` | 61-103 | `R5900Context`：32×128-bit GPR、VU0 内联寄存器 | ✅ | 上下文材料化偏重（round7 报告 E-4 口径） |
| A-8 | `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` | 1666-1909 | VU 解释主循环 | ✅ | 无块级编译 |
| A-9 | `include/runtime/ps2_vu1.h` | 201,205,120-192 | 解码缓存 2048 对；管线槽位结构 | ✅ | |
| A-10 | `src/lib/vu/ps2_vu1_safety_guards.h` | 27-34,60 | 入口拒绝谓词；结构校验 | ✅ | native 执行体空槽 |
| A-11 | `ps2xRecomp/src/runner/main.cpp` | 26-43 | 离线 AOT：initialize→recompile→generateOutput | ✅ | 运行期无 JIT/codegen |
| A-12 | 全 runtime | — | EE 解释器/fallback decode-execute 循环 | ❓ | `src/lib` 仅 gs/Kernel/vu 目录；缺函数走 missing 策略 |
| A-13 | `code_q13/.../recomp_native_abi.h` | 20-42 | `RecompNativeConfig` 8 阶段开关（全默认关） | ✅ | **未合入**，运行时无包含方 |
| A-14 | 同上 | 96-105 | `EeDispatchStatus` 返回码（替代异常） | ✅ | 蓝本 |
| A-15 | 同上 | 118-147 | `EeNativeState` 热/冷区布局 | ✅ | |
| A-16 | 同上 | 150-176 | `VuNativeState`/`VuCompilePolicy`（热点阈值 4、CLIP 红线） | ✅ | |
| A-17 | 同上 | 179-181,184-189,191-203 | 原生函数签名/层级枚举/函数表条目（callCount） | ✅ | |
| A-18 | 同上 | 206-212,214-224 | missing target 记录；基线 metrics 原子计数 | ✅ | 未编译进运行时（A0 落点） |
| A-19 | `code_q13/.../recomp_pipeline_config.h` | 14-24,26-31 | `RecompEmitTier` 三级；翻译器配置/env 读取 | ✅ | |
| A-20 | `round6_impl_report.md` | 388-395,397-406,408-415,458-460 | Q11/Q12/Q13 未合入原因与风险 | ✅ | Q12 `model=False` 需逐函数复核 |
| A-21 | `code_q11/` | patches q01-q08 | VU1 O1/O2/O4 快路径 + recomp vu_translator 修复 | ⚠️ | 抽取件未落地；FMAC/sticky/CLIP 数值回归缺失 |
| A-22 | `code_q12/` | patches q01-q03 + 5 翻译器 FILE | EE 快路径（检查点步长/延迟快照/事件判定/定时器 flush） | ⚠️ | 回执模型来源风险；调度红线无独立自检 |

## 三、Q3 数据驱动 C++ 自适应（无 NN/LLM）

| # | 文件 | 行号 | 核对内容 | 状态 | 备注/缺口 |
|---|---|---|---|---|---|
| L-1 | `include/runtime/gs/dx11/gs_dx11_config.h` | 36,37,40,42,33,30,31 | PerfProbe/diag 间隔/PerfLadder/CpuAsync/GpuTiming/Batching/RingReuse 开关 | ✅ | |
| L-2 | 同上 | 51,52,53,54,55,56,57 | FrameDiag/PrimDiag/CoveredPx/HwRtSurvey/UpdDiag 与间隔 | ✅ | |
| L-3 | 同上 | 88-89 | `statsLogging` accepted/fallback/reject 计数 | ✅ | |
| L-4 | `gs/dx11/gs_dx11_ring.h` | 22-28,69 | 环分配统计结构 + `Stats()` 只读接口 | ✅ | |
| L-5 | `gs/dx11/gs_dx11_ring.cpp` | 206,209,215,218,223,234,235,236,243 | 各统计计数自增点 | ✅ | |
| L-6 | `Kernel/EeScheduler.cpp` | 605,650,675,706,402-413,220-229 | 线程挂起/唤醒计数；周期记账；调试发布倒计时 | ✅ | 无函数/块/边频次表 |
| L-7 | `src/lib/vu/ps2_vu1_core.cpp` | 70-79,94,1040 | VU 操作数使用位掩码 | ✅ | 无微程序热点计数 |
| L-8 | `ps2xRecomp/src/lib/recompiler_reporter.h` | 33 | AOT 离线 `Counters` 结构 | ✅ | 非运行时数据 |
| L-9 | `ps2xRecomp/src/lib/recompiler_reporter.cpp` | 68-162 | 离线发现/重编译/桩/跳过/缺失指令等计数 | ✅ | 仅供离线覆盖统计 |
| L-10 | `src/lib/ps2_runtime.cpp` | 398,406-425 | `PS2X_PERF_LOG` 5 秒周期 host fps/黑帧/音频计数 | ✅ | |
| L-11 | `src/lib/ps2_audio_stream.cpp` | 147,158,61 | 音频推送/延迟丢弃计数 | ✅ | |
| L-12 | `include/runtime/gs/glhw/gs_gl_config.h` | 47-48 | GL 诊断开关/间隔 120 | ✅ | |
| L-13 | `code_q13/.../recomp_native_abi.h` | 202,206-212,214-224 | `callCount`/missing 记录/基线 metrics（可作学习数据源） | ✅ | 未合入，A0 落地后复用 |
| L-14 | 全源码 | — | 运行期热点块/边频次/调用图表结构 | ❓ | 本轮未定位到（L1/L3 新增） |
| L-15 | 全源码 | — | per-game 配置 JSON/ini 持久化 | ❓ | 除符号库数据外 grep 零命中（L4 持久化新增） |
| L-16 | 全源码 | — | 在线/离线反馈编译入口、A/B 影子对照框架 | ❓ | 未定位到（L2/L4 新增） |
| L-17 | 历史 digest | `round2_incremental_digest.md:138-156`；`experience_digest_v2.md:72,74` | 三降级路径/R2-52~58/R2-60；FMA ulp；AVX2 0%/PGO -9% | ✅ | 避免重复造轮子；旧口径需本机复测 |

## 四、待验证项汇总（下一轮补）

1. F-17/F-18：MPEG 是否存在需 avformat 解封装的容器用例；录像/截图导出的宿主 API 落点（raylib `SaveImage` 能力待核）。
2. F-30：swresample 预留接口与现有环内插值的音质/延迟差异。
3. A-12：EE 缺函数在真机/光盘镜像下的兜底缺口清单（对照 Q9 ISO 桩未落地项，`round6_impl_report.md:456`）。
4. L-14~L-16：热点表/持久化/影子对照的具体落点模块与内存预算，待 A0 遥测落地后细化。
5. 全部性能数字：本轮无实测；目标机 profiling 后回填帧时间、解码占比、学习开销与收敛帧数。
