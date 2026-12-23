# round7 下一轮优化方向报告（round7_optimization_directions）

- 基线：分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；工作区含 round6 未提交改动（19 个源码文件 M + 若干新文件，全默认关开关），本轮**不读不改**这些改动，核验以 HEAD 源码为准。
- 目标机口径：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3 UMA。
- 方向：**Q1 FFmpeg 接入强化**、**Q2 架构主线（模拟→原生 recomp，承接 round6 Q11/Q12/Q13）**、**Q3 运行期数据驱动的 C++ 自适应优化**（纯 CPU 轻量统计/学习，**不含任何神经网络/LLM**）。
- 证据纪律：每条给 `文件:行号` 与关键代码/日志；本轮未跑游戏、未编译验证，所有收益标“待实测”；未在源码定位到的写“资料中未见/待验证”。
- 开关口径：所有新路径默认 0/关，保留 CPU 回退；不按游戏名/特定地址特化。
- 配套文件：`round7_coverage_check.md`（盘点覆盖表）、`round7_agx_questions.md`（给子代理2 的问题清单）。

---

## 〇、现状快照（round6 未合入项与当前源码状态）

| 事项 | 状态（本轮核对） | 证据 |
|---|---|---|
| Q11 VU1 快路径 | 未合入：HEAD `ps2_vu1_core.cpp` 未引用 `GetVu1OptConfigOnce/m_flagActiveMask/tryNormalizeFmacFastSse/commitReadyPipelinesFast`；守卫槽在、native 执行体空 | `round6_impl_report.md:388-395`；`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1682-1699`；`ps2_vu1_safety_guards.h:27-34,60` |
| Q12 EE 调度快路径 | 未合入：HEAD `ee_scheduler.h`/`EeScheduler.cpp` 无 `m_perfConfig/m_snapshotDirty/m_deferredTimerCycles/hasPendingEventFast/flushPendingTimers`；回执 `model=False`，落地前须逐函数复核 | `round6_impl_report.md:397-406` |
| Q13 recomp 演进 ABI/配置头 | 未合入：两份头在 `code_q13/` 抽取件内，运行时无包含方；离线工具链补丁不编入 baseline | `round6_impl_report.md:408-415`；`code_q13/ps2xRuntime/include/runtime/recomp_native_abi.h:20-42`；`code_q13/ps2xRecomp/include/ps2recomp/recomp_pipeline_config.h:14-31` |
| EE 执行形态 | 离线 AOT：ELF → C++ 源 → MSVC 二次编译；运行期无 JIT；每指令一条 C++ 语句 + PC 回写；无 EE 解释器兜底 | `ps2xRecomp/src/runner/main.cpp:26-43`；`function_emitter.cpp:86,203-206,93-99`；`code_generator.cpp:226-264`；`ps2_runtime.cpp:1275-1287` |
| VU 执行形态 | 纯逐指令对解释器：解码缓存 + 管线周期模拟 + 排队写回；无块级编译 | `ps2_vu1_core.cpp:1666-1909`；`ps2_vu1.h:201,205,120-192` |
| FFmpeg 现状 | `PS2X_ENABLE_FFMPEG` 选项（非 Android 默认 ON，`CMakeLists.txt:246-251`）；仅 MPEG-2 解码走 avcodec+swscale；swresample 已链接但源码未使用；**无 avformat 封装/编码/录像/截屏导出** | `ps2xRuntime/CMakeLists.txt:259-334`；`Kernel/Stubs/MPEG.cpp:12-14,242,382,417`；swresample 源码 grep 0 命中 |
| 遥测现状 | 已有 DX11/GL 诊断开关、ring 分配统计、调度线程挂起/唤醒计数、perf 日志、音频丢帧计数；**无运行期热点块/边频次/调用图表，无配置持久化** | 见第三节盘点 |

---

# 一、Q1：FFmpeg 接入强化

## 1.1 现状盘点（证据）

**构建与 DLL 部署**
- 选项与默认：`ps2xRuntime/CMakeLists.txt:246-251`，Android 默认 OFF，其余默认 ON。
- 预编译包：`:259-261` tag `n7.1-241205`，URL `System233/ffmpeg-msvc-prebuilt ...-lgpl-amd64-shared.zip`；`:269-282` `ExternalProject_Add`（无 configure/build/install，仅解压）。
- 导入库：`:285-318` 五个 `STATIC IMPORTED` target（avcodec/avformat/avutil/swresample/swscale）；`:320-334` `ffmpeg` 接口 target 链接上述库 + `bcrypt/secur32/ws2_32/user32/advapi32/ole32/shell32`。
- 运行期 DLL 拷贝：`:355-373` `ps2x_stage_ffmpeg_runtime_dlls()`；`cmake/CopyFfmpegDlls.cmake:9` 全局 `*.dll`，`:16-24` `copy_if_different`，无 DLL 时 `FATAL_ERROR`。
- 挂接：`:605` `ps2_runtime` PUBLIC 链接 `ffmpeg`；`:619` 对 `ps2EntryRunner` 执行 DLL 暂存；`:703-704` install 目录拷贝 DLL；`:525` 生成 `PS2X_HAS_FFMPEG` 宏。
- Studio/测试目标同样挂接 DLL 暂存：`ps2xStudio/CMakeLists.txt:142-143`；`ps2xTest/CMakeLists.txt:103-104`。

**MPEG 视频解码路径（avcodec 已接）**
- 包含：`Kernel/Stubs/MPEG.cpp:12-14`（`libavcodec/avcodec.h`、`libavutil/error.h`、`libavutil/log.h`）。
- 解码器：`:61` `MpegFfmpegDecoder`；`:242` `avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO)`；`:256-259` 分配 ctx/frame；`:272` `skip_frame = AVDISCARD_DEFAULT`；`:274` `avcodec_open2`。
- 包/帧：`:305` `std::memcpy(m_packet->data, data, size)`；`:309` `avcodec_send_packet`；`:339` `avcodec_receive_frame`；`:435-438` 成员 `m_parser/m_codecCtx/m_frame/m_packet`。
- 色彩/缩放：`:365` `convertFrame`；`:382` `sws_freeContext` 重建；`:385` `sws_getContext`；`:392` `SWS_BILINEAR`；`:413` 输出 `rgba` 向量 `width*height*4`；`:417` `sws_scale`。
- 帧队列：`:485` `kMaxDecodedPicturesAhead = 8`；`:1405-1413` 背压（队列满则暂停喂包）。
- 写回 guest：`:1689` `writeDecodedFrameToGuest`；`:1696-1722` 逐行把 RGBA 拷到 guest RAM。
- 无 avformat：流解析走手动 PSS/PSM 扫描（`:631-632` 时序扫描缓冲、`:962-995` PES PTS/DTS）；容器解封装未接 FFmpeg。
- 无编码器/录像：源码树 grep `avformat/encoder/MP4/recordFrame/SaveImage` 零业务命中（仅符号库数据与 raylib 头）。

**IPU（手写软解，可作为 FFmpeg 对照/替代点）**
- 命令枚举：`ps2_ipu.cpp:14-17` `kCmdIdec/kCmdBdec/kCmdVdec/kCmdFdec`；控制位 `:25-28`。
- 命令分派：`:433` `runCommand`；`:451` `executeCommand` switch `:458-468`。
- 解码链：`:638` `commandVdec`（宏块类型 `:131-132`）；`:697` `commandBdec`（`:717` pattern、`:723` intra/non-intra 分派）；`:868` `commandIdec`；`:775` `decodeNonIntraBlock`；`:945` `decodeIntraBlock`；`:1048` `inverseDctSigned`；`:1075` `inverseDct`；`:1093` `emitMacroblock`；`:577` `commandFdec`；`:612` `commandCsc`（RGB16/dither `:615-617`）。
- FIFO/状态：`ps2_ipu.h:32-33` 输入/输出 FIFO 一次 quadword；`:37` `InputSource` 回调；`:42` `feedDmaInput`；`:49` `kEeCyclesPerMacroblock=64`；`:53` 输出 FIFO 8×16 字节；`:109` `m_fifo`、`:113` `m_dmaInput`、`:114` `m_output`；`:118-122` 量化矩阵/VQ CLUT/阈值。
- syscall 桩：`Kernel/Stubs/IPU.cpp:53` `sceIpuInit`（含静态 128 位序列写入 `:20-45`）；`:94` `RestartDMA`、`:99` `StopDMA`、`:104` `Sync` 均为直接返回 0 的空桩。

**音频解码/播放（手写 VAG + 环形缓冲）**
- VAG ADPCM 解码：`ps2_audio_vag.cpp:26` `decode(...)`；`:73-105` 每块 28 样本、4 组系数递归滤波（`:89/92/95/98`），clamp 到 int16。
- 样本库：`ps2_audio.cpp:92` `onVagTransfer`；`:103` 调 `ps2_vag::decode`；`:110` 入 `m_sampleBank`；`:195` `play`；`:225` BGM 启发式（PCM > 5 秒）；`:297` 导出 WAV 头。
- SPU2 环形流：`ps2_audio_stream.cpp:13` `Spu2FrameRing`；`:29` `push`；`:46` `pop`；`:66-99` 按水位自适应播放率；`:116` 48000 Hz；`:120-123` 环容量/预缓冲/目标/最大延迟；`:166` 实例；`:181` `LoadAudioStream`；`:240-267` 录音缓冲 WAV 头构造；`:278` `submit`。
- 音频统计：`:147` `spu2AudioPushedFrames`；`:158` `spu2AudioLatencyDroppedFrames`；环内 `:61` 延迟丢弃计数；`ps2_runtime.cpp:417-419` 报告 underrun/drop/pushed。
- SPU2 样本读取桩未实现：`Kernel/Stubs/Audio.cpp:468,513,518,523,528,530` 均 `TODO_NAMED`。
- swresample：CMake 已链接（`CMakeLists.txt:306-311,325`），源码无 `swr_`/`SwrContext` 命中——**预留未用**。

## 1.2 优化方向（F1–F8）

### F1（P1）MPEG 解码/缩放/色彩转换零拷贝与帧队列瘦身
- 做法：当前解码帧在 `convertFrame` 分配 `rgba` 向量（`MPEG.cpp:413`），写回 guest 又逐行拷贝（`:1696-1722`）；评估复用帧缓冲池、避免每帧 vector 分配、缩放输出直接落 guest 目标地址（对齐校验失败再回退拷贝）；帧队列长度 8（`:485`）按实测背压调整。
- 涉及文件：`Kernel/Stubs/MPEG.cpp`（`MpegFfmpegDecoder/convertFrame/writeDecodedFrameToGuest`）。
- 预期收益：减少视频路径堆分配与逐行 memcpy（待实测；目标机 UMA 下显存与内存同池，拷贝收益需帧级计时确认）。
- 风险：guest 目标缓冲对齐/步长不可靠；缩放输出直写会破坏帧独立性。回退：保留现有 RGBA 中转路径。
- 开关：`PS2X_MPEG_ZERO_COPY`（默认 0）。
- 依赖：需先有帧级解码/写回计时（见 F8）。
- 重复：未在 round6 D1–D14 / 历史 digest 单列。

### F2（P1）IPU 软解 vs FFmpeg 快路径对照与可切换回退
- 做法：把手写 IPU 解码链（`ps2_ipu.cpp:458-468,638,697,868,945,775`）作为精确基线；新增可选 FFmpeg 解码后端（IDEC/BDEC/VDEC 输入流 → avcodec，FDEC/CSC 输出仍走现有 `emitMacroblock`/`commandCsc`）。两路输出做帧级数值对照，不一致时回退软解。
- 涉及文件：`ps2_ipu.cpp/.h`、`Kernel/Stubs/IPU.cpp`；新增解码器适配层。
- 预期收益：IPU 解码路径在多核/硬件解码器上提速（待实测；HD4400 无固定功能 MPEG 硬解保证，avcodec 软件解码为主）。
- 风险：PS2 IPU 位流语义（量化矩阵、VQ、DCT 扫描、CSC/dither）与标准 MPEG 存在差异；快路径破坏画面属红线。回退：`PS2X_IPU_BACKEND=soft` 强制手写路径。
- 开关：`PS2X_IPU_FFMPEG=0`、`PS2X_IPU_BACKEND`（soft/ffmpeg，默认 soft）。
- 依赖：agx 确认 IPU 位流与标准 MPEG-1/2 兼容边界（见 Q1 问题 1）。
- 重复：未单列；历史 R2-60 只记 Fast VU 近似边界，与 IPU 无关。

### F3（P2）音频解码/重采样接入 FFmpeg（swresample 落地）
- 做法：当前 VAG 手写解码（`ps2_audio_vag.cpp:73-105`）+ 环内自适应插值（`ps2_audio_stream.cpp:66-99`）。评估：(a) 用 swresample 做 VAG/PCM 到 48kHz 重采样，替换环内简易插值；(b) 评估 avcodec ADPCM 解码替换手写滤波的位级一致性。swresample 已链接，补初始化/转换/释放生命周期即可。
- 涉及文件：`ps2_audio_vag.cpp`、`ps2_audio_stream.cpp`、`ps2_audio.cpp`。
- 预期收益：重采样音质/一致性；手写滤波分支减少（待实测；音频 CPU 占比需先测基线）。
- 风险：ADPCM 解码位级差异会产生可闻噪声；重采样相位/延迟改变音画同步。回退：手写 VAG + 环内插值路径完整保留。
- 开关：`PS2X_AUDIO_RESAMPLE=0`、`PS2X_AUDIO_ADPCM_FFMPEG=0`。
- 依赖：agx 确认 SPU2 VAG 压缩格式与标准 ADPCM 对齐程度（Q1 问题 2）。
- 重复：未单列。

### F4（P2）游戏录像/回放导出（libavformat 编码 mp4）
- 做法：新增可选录制管线：呈现帧 → 编码（avcodec H.264/软件 x264 或原生编码器，按目标机能力降级）→ avformat 写 mp4；音频轨接 SPU2 环形流出。非录制状态零开销。
- 涉及文件：新增录制模块（建议 `src/lib/av_recorder/`）；挂接呈现路径与 `ps2_audio_stream.cpp:278` `submit`。
- 预期收益：可回放/录屏导出能力（待实测编码耗时；i3-4170 软编 720p 可能掉帧，需限制录制分辨率/帧率）。
- 风险：编码线程与渲染/音频线程竞争；文件容器/时间戳口径错误导致音画不同步；LGPL 动态链接合规。回退：不初始化录制器即不挂接。
- 开关：`PS2X_RECORD_MP4=0`、`PS2X_RECORD_MAX_W/H/FPS`。
- 依赖：agx 确认目标机可用编码器与合规口径（Q1 问题 3）。

### F5（P2）截图导出
- 做法：呈现帧回拷 host 后，可选导出 PNG/BMP（复用现有 CPU 后端 Present 路径；不引入新图像库时先 BMP/RAW，PNG 走 FFmpeg png 编码器或后续接入）。源码当前无截图导出（grep 零命中）。
- 涉及文件：呈现/ Present 辅助层；`ps2_runtime.cpp:2501` 帧纹理加载路径可参考。
- 预期收益：诊断/对照用截图（待实测）。
- 风险：回拷时序与帧竞争；回退：不触发截图路径无影响。
- 开关：`PS2X_SCREENSHOT=0`。
- 重复：未单列。

### F6（P0）FFmpeg 运行期依赖健壮性与回退口径
- 做法：核对 DLL 暂存链路在 clean 构建/离线机器上的行为：`CopyFfmpegDlls.cmake:9-12` 无 DLL 即 FATAL；运行期若 avcodec 加载失败/解码器为空，当前 `MPEG.cpp:245` 仅 stderr 报错，需落到显式“无 FFmpeg  stub 帧”路径（`:448` 已有禁用 stub 类可参照）。补：构建期 `PS2X_HAS_FFMPEG` 口径（`:525`）与运行期能力查询一致；Android 分支（`:246`）不链接。
- 涉及文件：`CMakeLists.txt:246-355,525,605,619,703-704`；`CopyFfmpegDlls.cmake`；`MPEG.cpp:242-255,448-460`。
- 预期收益：避免缺 DLL 时构建失败或运行期静默黑帧；回归面可控（待实测）。
- 风险：低；主要是默认路径行为不被改变。
- 开关：`PS2X_ENABLE_FFMPEG` 现有选项；运行期回退无需新开关。
- 重复：未单列。

### F7（P1）LGPL 合规与分发清单
- 做法：当前为 LGPL amd64-shared 动态链接（`CMakeLists.txt:260-261`）；梳理分发物需随附：FFmpeg 版本 tag、库版权/许可证文本、可替换库的说明；记录 avcodec/avformat/avutil/swresample/swscale 实际使用 API 面；确认是否有 GPL 选项被误链（`bcrypt/secur32/ws2_32` 等为系统库，`:327-333`）。
- 涉及文件：CMake 配置；分发目录许可证文档（新增）。
- 预期收益：合规风险可控（非性能项）。
- 风险：低；不影响运行时。
- 开关：无运行期开关。
- 重复：未单列。

### F8（P1）视频/音频解码计时与计数器（学习闭环前置）
- 做法：在 MPEG 喂包/解码/写回、IPU 命令、SPU2 push/pop 关键点加轻量计时与计数（对齐 Q13 `RecompBaselineMetrics` 原子口径）；输出帧时间分布、解码耗时占比、队列水位/背压次数。
- 涉及文件：`MPEG.cpp`、`ps2_ipu.cpp`、`ps2_audio_stream.cpp`、`ps2_runtime.cpp:398-425` perf 日志。
- 预期收益：为 F1–F5 与 Q3 自适应提供基线数据（待实测）。
- 风险：计数器本身不能卡帧；采样间隔化、原子累加。
- 开关：`PS2X_MEDIA_PROFILE=0`。
- 重复：未单列。

## 1.3 给 agx 的 Q1 关键问题（详见 `round7_agx_questions.md`）
1. PS2 IPU 位流与标准 MPEG-1/2 解码的兼容边界：哪些命令/矩阵/VQ/CSC 不能走 FFmpeg 解码器？
2. SPU2 VAG ADPCM 与标准 ADPCM 对齐程度：可否用 avcodec 解码而保持位级一致？
3. 目标机（i3-4170/HD4400）可用编码器：软件 x264 档位、是否有硬件 MPEG/H.264 路径；LGPL 动态分发合规口径？
4. MPEG 解码帧零拷贝直写 guest 缓冲的安全条件（对齐/步长/帧独立）？
5. FFmpeg 版本升级策略：当前 n7.1-241205 预编译包，ABI/API 锁定与回退窗口？

---

# 二、Q2：架构主线——从“模拟 PS2 硬件”到“原生 recomp 执行”

## 2.1 现状与 round6 回执落点（证据）

- **EE 调度**：`EeScheduler.cpp:157-333` `run()`；选线程 `:172`；查表 `:295`；直调 `:306`；抢占检查 `:297`；缺函数 `:276-293`。常量 `ee_scheduler.h:267` `kGeneratedCheckpointCycles=32`、`:268` `kGuestDispatchCycles=8`、`:269` `kDefaultTimeSliceCycles=65536`。
- **函数表**：`ps2_runtime.cpp:1190-1205` 槽位计算；`:1229` `hasFunction`；`:1254-1287` `lookupFunction`（未命中 missing 闭包）；跨函数转移 `:1475-1533`。
- **AOT 发射**：`function_emitter.cpp:86` 每 ELF 函数一个 C++ 函数；`:203-206` 每指令 PC 回写 + 一条翻译语句；`:93-99` resume switch；翻译器字符串发射 `code_generator.cpp:226-264`。
- **上下文**：`ps2_runtime.h:61-103` `R5900Context`，32×128-bit GPR `:64`，VU0 寄存器内联 `:74-103`。
- **VU 解释器**：`ps2_vu1_core.cpp:1666-1909`；解码缓存 `ps2_vu1.h:201,205`；管线槽位 `:120-192`；守卫 `ps2_vu1_safety_guards.h:27-34,60`；native 槽 `ps2_vu1_core.cpp:1682-1699` 空。
- **Q13 抽取 ABI（未合入，作为阶段路线蓝本）**：
  - `RecompNativeConfig` 8 个阶段开关（`recomp_native_abi.h:20-42`）：Profile / ClosedLoopTable / NativeState / FastDispatch / NativeVu / FastVuApprox / Safepoints / ShadowDiff。
  - `EeDispatchStatus` 轻量返回码（`:96-105`）：Continue/Yield/IndirectJump/Syscall/FallbackInterpreter/Exception/Halt，替代 `EeDispatcherTransfer` 异常。
  - `EeNativeState` 热/冷区布局（`:118-147`）：GPR 低 64 位热区、FPR 热区、高 64 位冷区、SMC 页版本指针。
  - `VuNativeState`/`VuCompilePolicy`（`:150-176`）：VF/ACC/VI/Q/P/I/ACC 状态；最小热点阈值 `minKickHotThreshold=4`；Fast VU 近似默认关、CLIP 红线强制保留。
  - `RecompFunctionEntry`（`:191-203`）：guestEntry/size/页版本/层级/原生入口/legacy 入口/`callCount`。
  - `MissingTargetRecord`（`:206-212`）与 `RecompBaselineMetrics`（`:214-224`）：检查点/异常抛出/快分派/missing 命中/解释器回退/SMC 失效/VU 微指令/原生块命中计数。
  - 翻译器分级 `RecompEmitTier`（`recomp_pipeline_config.h:14-24`）：LegacyPerInstruction / NativeBlockLocal / NativeFastDispatch。
- **未合入原因（round6_impl_report.md:392-415）**：VU 红线（FMAC sticky/红旗/CLIP 历史/延迟槽/HI-LO）无数值对照自检；EE 调度定时器/事件/线程红线无独立自检；Q12 回执 `model=False` 需逐函数复核；Q13 头无运行时消费方，避免遗留未编译休眠定义。

## 2.2 阶段路线（A0 → A4；每阶段：目标 / 改动文件 / 可编译补丁点 / 默认关开关 / 回退 / 验收门槛）

> 总原则：先补基线遥测与数值/调度自检，再逐阶段放开快路径；任何快路径失败必须可回退到现有解释器/AOT C++ 路径；不按游戏特化。

### A0（P0）基线遥测 + 自检地基
- 目标：把 Q13 `RecompBaselineMetrics`（检查点次数、dispatch 异常、快分派、missing 命中、解释器回退、SMC 失效、VU 微指令/原生块命中）真正编译进运行时；补齐 EE 调度自检（定时器中断/事件投递/线程挂起唤醒）与 VU 数值自检（FMAC sticky/红旗/CLIP 24-bit 历史/延迟槽/HI-LO/MULT1）。
- 改动文件：`ps2_runtime.cpp`/`EeScheduler.cpp` 接入 metrics 原子；`ps2_vu1_core.cpp` 守卫计数；新增自检 harness（参照 round6 `vu1_guards_selfcheck`、`gs_compare_selfcheck` 口径）。
- 可编译补丁点：`recomp_native_abi.h:214-224` 指标结构落地；`RecompFunctionEntry.callCount`（`:202`）在函数查表处累加。
- 开关：`PS2X_RECOMP_PROFILE=0`（沿用 Q13 env）。
- 回退：指标计数关闭即不影响热路径；自检独立可跑。
- 验收门槛：基线计数可导出；VU 自检 failures=0；EE 调度自检覆盖定时器/事件/线程三红线；无回归自检新偏差。
- 待实测：计数器单帧开销上限（目标 ≤0.05ms/帧，待 profiling 确认）。

### A1（P1）EE 块级局部优化（Tier 1：NativeBlockLocal）
- 目标：在 AOT 生成 C++ 内消除块内冗余 PC 回写；基本块局部 shadow 寄存器；去无条件 trace（现有 `ps2TraceGuestWrite` 已是空 inline，`ps2_runtime.h:240-256`，Q13 `PS2X_EMIT_DISABLE_TRACE` 对应）。
- 改动文件：`function_emitter.cpp:108-214`、`code_generator.cpp:226-264`、`instruction_translator.cpp`；配置 `recomp_pipeline_config.h`。
- 可编译补丁点：块内指令省略 `ctx->pc=`（仅块尾/转移点写）；resume 入口 switch 保留；未实现指令发射软回退而非 throw（Q13 `PS2X_EMIT_FALLBACK_UNHANDLED`）。
- 开关：`PS2X_RECOMP_EMIT_TIER=0`；`PS2X_EMIT_DISABLE_TRACE=0`；`PS2X_EMIT_FALLBACK_UNHANDLED=0`。
- 回退：Tier 0 现状逐指令发射；异常/缺失仍走旧 missing 路径。
- 验收门槛：生成函数在自检 harness 内与 Tier 0 像素/寄存器一致；PC 在安全点（异常 EPC、断点、missing 回填、resume）准确；无调度红线回归。
- 风险：delay slot/branch 语义；嵌套调用栈边界；与 Q12 快路径合并前需独立复核（`model=False` 来源风险，见 `round6_impl_report.md:401`）。

### A2（P1）EE 原生状态布局 + 轻量分派（Tier 2：NativeFastDispatch）
- 目标：引入 `EeNativeState`（热/冷区分离）与 `EeDispatchStatus` 返回码；无异常快分派；函数表条目区分 Legacy/Native/Interpreter 层级。
- 改动文件：`recomp_native_abi.h:118-147,179-203`；`ps2_runtime.cpp` 函数表；`EeScheduler.cpp:297-310` 分派路径。
- 可编译补丁点：原生函数签名 `RecompNativeFn`（`:179-181`）；`RecompFnTier` 降级；SMC 页版本检查（`:144,195-196`）。
- 开关：`PS2X_RECOMP_NATIVE_STATE=0`、`PS2X_RECOMP_FAST_DISPATCH=0`。
- 回退：LegacySimulated 条目经旧 R5900Context 路径；`FallbackInterpreter` 状态码回慢路径。
- 验收门槛：快分派路径在调度/中断/抢占自检下行为一致；上下文双向同步（legacyCtx，`:146`）在回退点正确；无异常抛出替代路径覆盖缺失。
- 风险：定时器/事件/异步抢占红线；上下文材料化布局改动面大。

### A3（P1）VU 块级原生快路径（承接 Q11）
- 目标：对结构校验通过、无分支/延迟槽/hazard 的连续 VU 指令对，编译为原生 C++ 快路径；守卫不通过/结构不支持留精确解释器；UndoLog 回滚口径沿用历史 R2-57。
- 改动文件：`ps2_vu1_core.cpp:1682-1699`、`ps2_vu1_lower.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_safety_guards.h`；`VuNativeState`/`VuCompilePolicy`（`recomp_native_abi.h:150-176`）。
- 可编译补丁点：`minKickHotThreshold=4` 热点阈值；VF/ACC/VI/Q/P/I 状态映射；Fast VU 近似仅 opt-in，CLIP 24-bit 历史强制保留（`:161,174`）。
- 开关：`PS2X_RECOMP_NATIVE_VU=0`、`PS2X_RECOMP_FAST_VU=0`；现有 `PS2X_VU1_NATIVE`（`ps2_vu1_core.cpp:29-39`）口径对齐。
- 回退：精确解释器全路径保留；快路径失败自动降级并计数（`vu1NativeBlockHits`/`interpreterFallbacks`）。
- 验收门槛：VU 数值自检（FMAC sticky/红旗/CLIP/延迟槽/HI-LO/MULT1）逐比特通过；失败块回退计数可见；无 VU 内存写脏。
- 风险：管线延迟/红旗/Q/P/EFU 依赖在块内的等价性；入口 lane 推测与 despeculate（历史 R2-58）。

### A4（P2）SMC 页版本 + 异步 safepoint + Shadow Diff 校验
- 目标：用户态 SMC 页版本追踪（32MB/4KB 页，`recomp_native_abi.h:14-17`）；异步 safepoint 标志（`:108-115`）；原生路径 vs 旧路径 Shadow Diff 对照（`:37`）。
- 改动文件：运行时代码页追踪、分派检查点、对照自检 harness。
- 可编译补丁点：`EeAsyncFlag`；`expectedPageVersion` 校验；Shadow Diff 采样点。
- 开关：`PS2X_RECOMP_SAFEPOINTS=0`、`PS2X_RECOMP_SHADOW_DIFF=0`。
- 回退：关闭即不做页版本校验/对照，回到旧路径。
- 验收门槛：SMC 失效检测不误报；Shadow Diff 能定位分歧；异步抢占下状态一致。
- 风险：高；依赖 A1–A3 稳定后再启动。

## 2.3 给 agx 的 Q2 关键问题（详见 `round7_agx_questions.md`）
1. 阶段优先级：A0 基线遥测/自检先行，还是 A1 EE 块级优化可并行？各阶段门槛指标如何定？
2. EE 快路径可省略 PC 回写的安全点清单（异常 EPC/断点/missing 回填/resume）？嵌套调用与抢占边界在哪一层必须过调度器？
3. VU 块级编译合法边界：哪些管线延迟/红旗/Q/P/EFU 依赖可静态消解，哪些指令对必须留解释器？Fast VU 可近似输入域？
4. 目标定位：继续 AOT 静态 C++ 移植，还是引入运行期原生码生成（内存内 codegen/IR 后端）？两路线在 i3-4170/HD4400 的取舍？
5. 位级精确红线清单（红旗/CLIP/HI-LO/延迟槽/中断/EPC）与允许 Fast 近似域如何验收？

---

# 三、Q3：运行期数据驱动的 C++ 自适应优化（纯统计/学习，无 NN/LLM）

> 口径纠正：本方向**不使用大语言模型、不使用神经网络**。输入是游戏运行期产生的二进制/执行数据（热点函数/基本块计数、分支跳转边频次、调用图、GS 绘制与合批统计、帧时间/卡顿分布等）；输出是对 **C++ 侧路径/开关/参数**的改进选择（热点快路径提升、PGO/反馈编译、按需重编译/特化缓存、自适应参数）。学习在后台线程增量进行，不卡帧；无模型或退化时回现状。

## 3.1 现有可复用遥测/计数盘点（file:line）

**DX11 诊断与统计开关**（`include/runtime/gs/dx11/gs_dx11_config.h`）
- `:36` `enablePerfProbe`（PS2X_GS_DX11_PERF_PROBE）；`:37` `diagIntervalFrames=60`；`:40` `enablePerfLadder`；`:42` `enableCpuAsync`；`:33` `enableGpuTiming`；`:30` `enableBatching`；`:31` `enableRingReuse`。
- 帧/图元/覆盖调研：`:51` `enableFrameDiag`（prims/draws/coveredPx/area/kicks/64 哈希/>500ms 尖刺）；`:52` `enablePrimDiag`（Top-3 type/fb/zb/tex + 邻帧顶点哈希）；`:53` `enableCoveredPx`；`:54` `enableHwRtSurvey`；`:55` `surveyEvery=60`；`:56` `enableUpdDiag`；`:57` `updEvery=60`。
- 统计日志：`:88-89` `statsLogging`（PS2X_DX11_STATS，accepted/fallback/reject 计数）。

**环形缓冲分配统计**（`gs/dx11/gs_dx11_ring.h/.cpp`）
- `gs_dx11_ring.h:22-28` `GSDx11RingStats`：`wrapCount/discardCount/noOverwriteCount/discardFallbackCount/mapFailCount`；`:69` `Stats()` 只读访问；`gs_dx11_ring.cpp:206,209,215,218,223,234,235,236,243` 各计数自增点。

**EE 调度已有计数**（`Kernel/EeScheduler.cpp`）
- 线程 `suspendCount`（`:605`）、`:650` 递减；`wakeupCount`（`:706`）、`:675` 清零；周期记账 `:402-413`；调试发布倒计时 `:220-229`；检查点步长常量 `ee_scheduler.h:268`。
- 缺口：无函数/基本块命中计数、无跳转边频次表、无调用图累计。

**VU 已有计数/结构**
- 操作数使用位掩码：`ps2_vu1_core.cpp:70-79,94,1040`（`vfReadCount/vfRead`）；缺口：无微程序/热点块执行计数。

**离线 AOT 报告计数**（`ps2xRecomp`，非运行时）
- `recompiler_reporter.h:33` `Counters`；`recompiler_reporter.cpp:68-162`：functions discovered/processed/recompiled/stubbed/skipped、decodeFailures、entryPoints、generatedFunctions、indirectFallback、unhandledInstructions、correctnessCritical fallbacks/failures。
- 用途：离线覆盖/缺失面统计；不能作为运行期热点数据。

**运行期 perf 日志**（`ps2_runtime.cpp`）
- `:398` `PS2X_PERF_LOG`；`:406-425` 每 5 秒输出 vsync/guest_vps/host_fps/black_frames/audio_rate/underruns/dropped。

**音频计数**（`ps2_audio_stream.cpp`）
- `:147` `spu2AudioPushedFrames`；`:158` `spu2AudioLatencyDroppedFrames`；环内 `:61` 延迟丢弃；GL 诊断 `gs_gl_config.h:47-48` `enableDiagnostics`/`diagnosticsIntervalFrames=120`。

**Q13 预留运行时指标（未合入，可直接复用为学习数据源）**
- `recomp_native_abi.h:214-224` `RecompBaselineMetrics`：`eeCheckpoints/eeDispatcherThrows/eeFastDispatches/missingTargetHits/interpreterFallbacks/smcInvalidations/vu1MicroInstructions/vu1NativeBlockHits`；`:202` `RecompFunctionEntry.callCount`；`:206-212` `MissingTargetRecord{callerPc,targetPc,hitCount,reasonFlags}`。

**缺口（本轮未定位到）**
- 运行期热点块/边频次/调用图持久化：源码无表结构；无 per-game 配置 JSON/ini（grep 除符号库数据外零命中）；无在线/离线反馈编译入口；无 A/B 影子对照框架。

## 3.2 数据结构与采样/聚合开销上限（建议口径）

| 数据 | 结构（建议） | 采样口径 | 开销上限（目标，待实测） |
|---|---|---|---|
| 函数/基本块命中 | 稀疏哈希表 `key=guestPC → {callCount, lastTick, tier}`；容量上限（如 4096 槽），超 LRU 淘汰 | 每 N 帧采样一次，或仅在调度/分派边界累加 | 采集 + 决策 ≤0.1ms/帧；后台线程聚合 |
| 跳转边频次 | `{callerPc,targetPc} → hitCount`；与 missing target 记录合并 | 间接跳转/分支处累加 | 同上；表内存 ≤256KB |
| 调用图 | 函数入/出边计数；环形历史窗口 | 调度器记录 | 只读内存，不阻塞渲染 |
| 帧时间分布 | 环形缓冲（如 256 帧）：present/CPU/GPU/上传分段、尖刺标记（对齐现有 `>500ms` 口径 `gs_dx11_config.h:51`） | 每帧记录，后台聚合 p50/p95/p99/卡顿次数 | 计时 QPC 单点；不做逐帧日志 |
| GS 绘制/合批 | 复用 `enableFrameDiag/enablePrimDiag/ring stats` 现有计数 | 按 `diagIntervalFrames` 聚合 | 复用现有开关，零新增热路径 |
| 音频水位 | 复用 pushed/dropped/underrun 计数 | 每帧快照 | 原子读 |

- 内存上限建议：学习状态总量 ≤2MB（表 + 帧窗 + 持久化缓存）；后台线程 CPU 预算 ≤10% 一核（2C4T 目标机），不与渲染/音频线程争抢。
- 采样降级：开关关闭时热路径仅单次 bool 读（沿用 `gs_gl_config.h:46` 注释口径），不做字符串扫描。

## 3.3 “数据 → C++ 改进”四类反馈路径

### L1 热点快路径提升（与 A1/A2/A3 联动）
- 机制：`callCount`/边频次达到阈值的函数/基本块/VU 块，提升到预生成或增量生成的原生 C++ 快路径（Tier 1→2、Native VU）；低命中块留原路径。`RecompFunctionEntry.tier` 与 `callCount`（`recomp_native_abi.h:197,202`）为落点；VU 侧 `minKickHotThreshold=4`（`:175`）为初始阈值。
- 可编译补丁点：函数查表处累加计数；后台线程依据表判定提升候选；快路径注册到函数表条目；失败/校验分歧降级回 Legacy/Interpreter（`RecompFnTier`，`:184-189`）。
- 安全边界：只切换已通过数值/调度自检的快路径；不自动改编译选项；提升/降级都留计数与影子对照。
- 开关：`PS2X_LEARN_HOT_PATH=0`；阈值 `PS2X_LEARN_HOT_THRESHOLD`。
- 收益：热点代码走更快 C++ 路径，冷路径不增加开销（待实测）。

### L2 PGO / 反馈编译（离线为主，运行期导出数据）
- 机制：运行期计数写回为反馈数据（块命中/边频次/调用图/帧时间），指导离线 C++ 编译：代码布局、分支布局、热函数分组；不做运行期重新编译本机码。
- 可编译补丁点：导出格式（JSON/二进制 per-game key）；离线构建脚本读取反馈调整 `/OPT`/函数排序/分节；对照 round6 Q3 sccache/`/GL`+`/LTCG` 口径（`round6_impl_report.md:461`）。
- 安全边界：反馈只影响编译布局，不碰 guest 语义；无反馈数据时用默认布局。
- 开关：`PS2X_PGO_EXPORT=0`。
- 收益：热路径指令缓存/分支预测改善（待实测；历史 PGO -9% 为旧口径，需本机复测）。

### L3 按需重编译 / 特化缓存（块级增量）
- 机制：对热块按需生成/缓存特化 C++ 路径（常量传播/分支消解/寄存器分配优化后的块），缓存键含块起始 PC、页版本、相关状态快照；SMC 失效/页版本变化即作废重编。
- 可编译补丁点：`EeNativeState.codePageVersions`（`recomp_native_abi.h:144`）；`expectedPageVersion` 校验（`:196`）；缓存目录与失效口径；后台线程生成，前台原子切换。
- 安全边界：未通过校验的块不入缓存；缓存上限 LRU；重编译失败回原路径。
- 开关：`PS2X_RECOMP_LAZY_CACHE=0`、`PS2X_RECOMP_CACHE_ENTRIES`。
- 收益：避免一次性全量 AOT 生成体积；热点块获得优化版本（待实测）。
- 备注：当前 recomp 为离线 AOT（`runner/main.cpp:26-43`），运行期按需生成是新增能力，须 agx 拍板投入量级。

### L4 自适应参数（白名单安全热切）
- 机制：基于运行期统计自动选择：合批上限/呈现模式/预取/调度步长/CPU-GPU 分流等白名单参数；只切换可运行期安全生效的项，需重启的不做。
- 可安全热切候选（需逐个核验）：`batchMaxPrims`（`gs_dx11_config.h:46`）、`diagIntervalFrames`（`:37`）、`surveyEvery/updEvery`（`:55,57`）、调度检查点步长（`ee_scheduler.h:268`，对应 Q12 `PS2_EE_CHECKPOINT_STRIDE`）、环容量/水位参数。
- 不可热切（保持配置期）：设备创建/ shader 族切换/后端选择/纹理镜像布局类结构性改动。
- 安全边界：参数调整带迟滞（不频繁抖动切换）；越界回默认；A/B 影子对照记录切换前后帧时间。
- 开关：`PS2X_AUTO_TUNE=0`、`PS2X_AUTO_TUNE_HYSTERESIS`。
- 收益：按负载自适应合批/调度，减少卡顿（待实测）。

## 3.4 学习速度量化验收（硬指标口径）

> 以下为目标上限，全部待实测回填；禁止在无 profiling 下写具体提速秒数。

- **收敛速度**：目标在前 N 帧（建议 N=600，约 10 秒 @60fps）内完成首轮热点识别与参数初调；热块候选在累计命中达到阈值后 O(1) 入表；二次优化（L2/L3）可离线或后台慢速进行，不阻塞首轮。
- **单帧开销**：采集 + 决策合计 ≤0.1ms/帧（目标机 i3-4170）；后台聚合/重编译 CPU ≤ 一核 10%；学习状态内存 ≤2MB。
- **线程模型**：采样在前台轻量累加；聚合、表淘汰、缓存生成在后台线程；前台只做原子读与无锁指针切换；音频线程不参与学习计算。
- **持久化**：per-game key（镜像/程序标识哈希，**不按游戏名特化**）；JSON 或紧凑二进制；失效条件：页版本变化、程序变更、配置版本号不匹配；损坏/空模型回现状。
- **退化保护**：无模型/学习关闭/后台线程未启动时，行为与现状完全一致；自适应参数越界自动回默认；Shadow Diff 分歧超过阈值即停用快路径并计数。
- **离线可测**：基于现有 harness 回放固定输入序列，记录热点表/参数选择/帧时间分布；同一输入重复运行结果可复现；自检回归不引入新像素偏差。

## 3.5 与 FFmpeg 接入、recomp 主线的联动点

- 数据源联动：F8 媒体解码计时/队列水位并入 3.2 帧时间分布；MPEG/IPU/音频路径作为被 L1/L4 调整的对象之一。
- 快路径联动：L1 提升候选直接对应 A1/A2/A3 阶段产出；L3 缓存复用 A4 SMC 页版本校验。
- 编译反馈联动：L2 导出数据喂给离线 recomp 构建；Q13 `RecompEmitTier` 选择可由反馈数据建议，但最终分级仍走配置开关。
- 合规联动：录像/导出（F4/F5）属用户侧功能，与学习闭环解耦；学习持久化数据不随游戏分发。

## 3.6 给 agx 的 Q3 问题（按新口径）
1. 热点识别阈值与收敛窗口：前 N 帧内完成首轮调参的 N 取多少合理？阈值按命中次数还是按周期占比？
2. 运行期按需重编译/特化缓存（L3）在本项目定位：是必需路线还是离线 PGO（L2）足够？后台生成原生 C++ 路径的投入量级与风险？
3. 自适应参数白名单：现有开关中哪些可安全运行期热切、哪些必须配置期？调度步长/合批上限热切的正确性边界？
4. 学习数据持久化口径：per-game key 用什么标识（镜像哈希/程序入口哈希）；失效与版本回退规则？
5. 与 recomp 调度联动：热点计数放在调度器、函数表还是翻译发射层？快路径提升/降级的影子对照要覆盖哪些指标？

---

## 四、优先级汇总

| 级别 | 条目 |
|---|---|
| P0 | F6 FFmpeg 依赖健壮性/回退口径；A0 基线遥测 + VU/EE 数值与调度自检地基 |
| P1 | F1 MPEG 零拷贝/帧队列；F2 IPU 软解 vs FFmpeg 对照；F7 LGPL 合规；F8 媒体计时计数；A1 EE 块级局部优化；A2 EE 原生状态/轻量分派；A3 VU 块级原生快路径；L1 热点快路径提升；L4 自适应参数 |
| P2 | F3 音频重采样/ADPCM；F4 录像 mp4；F5 截图导出；A4 SMC 页版本/safepoint/Shadow Diff；L2 离线 PGO 反馈；L3 按需重编译特化缓存 |

> 未实测声明：本报告所有收益、开销上限、收敛帧数均为静态推断目标，须在目标机 profiling 后回填实测值；正确性以自检/真机为准。
