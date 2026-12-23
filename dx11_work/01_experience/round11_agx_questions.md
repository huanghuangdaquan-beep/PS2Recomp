# round11 待裁决问题清单（供子代理2 向 agx 提问）

- 目标：只问“会改变实现路径/默认开关/验收口径”的问题；每个问题附当前证据、候选方案、建议默认。
- 约束：默认功能开关 0；CPU/精确回退必须保留；不写游戏名或特定游戏地址；未实测项明确标注。
- 关联：`round11_optimization_directions.md`、`round11_coverage_check.md`、`03_impl/round10_impl_report.md`。

## Q1｜GL Present 是否应按 CPU 口径强制显示 alpha=255？

**证据**

- CPU 单 CRT `copySource(..., preserveAlpha=false,...)` 后调用 `normalizePresentationAlpha`：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:4669-4673`、`:655-663`；CT32 拷贝时也会把 alpha 置 255：`:4336`。
- GL 输出路径未做 alpha 归一化；RT 为 RGBA8（`src/lib/gs/glhw/gs_gl_vram.cpp:489-491`），清屏 alpha 仅在显式 Clear 时写入（`gs_gl_hw_backend.cpp:1316-1317`）。
- B1/B3/B6 未显式 Clear；round10 日志出现 `CPU=(...,FF) GL=(...,00)` 且 diff 分别为 65536/65536/98304（`03_impl/round10q47_selfcheck_gl_b1_b8.txt`）。

**需要裁决**

1. PS2 显示输出的权威契约是否就是“单 CRT 展示帧 alpha 不参与、最终强制 255”？
2. 若未来 PMODE/双 CRT 需要保留 alpha，请求字段和 PMODE 条件应如何区分？当前 `GSPresentationRequest` 未见显式 `preserveAlpha`（夹具 `MakePresentReq` 仅设 fbp/fbw/psm/display，`gl_b1_b8_selfcheck.cpp:48-58`）。
3. 修正在 `PresentationFrame.pixels` 副本，还是直接在 PBO/host 解码行写 alpha？要求不能改变 `ReadVram` 对真实帧缓冲 alpha 的读取（B5 仍期望 `0x40`）。

**建议**：默认按 CPU 单 CRT 语义在最终展示副本归一化；真实 VRAM/ReadVram 不动。若 agx 认为应保留 alpha，则必须新增显式请求开关并同步修改夹具的期望输入，不能只靠猜测。

---

## Q2｜B1 的 RGB 陈旧/偏移优先查纹理 epoch、UV 还是非零 FBP 回读页？

**证据**

- 改写 texel(0,0)=`0xFF112233` 后期望 FBP=32 输出坐标 (33,33) 读到新色；实测 GL 为旧棋盘色 `0xFFE04020`（`gl_b1_b8_selfcheck.cpp:144,169-172,228-233`；round10 日志）。
- 直写标记 host dirty 并递增 epoch：`gs_gl_hw_backend.cpp:1400-1431`。
- 纹理上传按页 epoch 与 CLUT 状态：`gs_gl_vram.cpp:737-760,772-820`；RT/纹理 overlap 会先 resolve：`:657-670,931-948`。
- FBP 回读基址 `fbp*32`，编码到 GSMem：`gs_gl_hw_backend.cpp:1351-1382`、`gs_gl_vram.cpp:1445-1491`。
- 夹具 FST/UV 与半像素坐标：`gl_b1_b8_selfcheck.cpp:155-163`；当前 `CompareFrames` 不做容差（`:95-117`）。

**需要裁决**

- 是否允许仅增加默认关闭的诊断日志/离线帧 dump（输出纹理页、RT 尺寸/fbp、epoch、首差 bbox、指定 texel/输出像素、PBO fence 状态），不改断言？
- 若诊断证明是 UV 整数化/半 texel，PS2 FST 与 GL 纹理坐标的权威修正点是顶点转换、sampler 参数还是 CPU 呈现缩放？
- 若证明是非零 FBP 页几何/RT 扩容丢内容，是否接受“扩容前 resolve + 重建后全量 host 回填”的保守方案，即使暂时牺牲性能？

**建议**：先加 `PS2X_GL_DIAG_PAGES` 之类默认 0 的只读诊断与 dump；在首差坐标未分类前不直接重写 swizzle 或坐标变换。

---

## Q3｜B5/B8 混合精度：允许 1-LSB 量化容差，还是默认对未闭合混合走 CPU？

**证据**

- CPU 标量与 SIMD 均为有符号差值乘 alpha 后算术右移 7：`gs_cpu_backend.cpp:2743-2748`、`:2906-2912`。
- DX M1 HLSL 为 `(ca-cb)*cf/128`，负差值截断方向与算术右移可能不同：`shaders/gs_uav_ps.hlsl:312-324`。
- GL 双源能力已实测：`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`；env `PS2X_GL_DUAL_SRC_BLEND` 默认 false（`gs_gl_shaders.cpp:379-412`、`gs_gl_config.cpp:129`）。
- B5 对 FIX=0xC0 批次设计上要求 CPU fallback；当前 `diff=2500`、`dstAlpha=0x40`、`fixR=200`、`fallback=1`（`gl_b1_b8_selfcheck.cpp:367-399`）。
- GL 状态映射与 alpha 写：`gs_gl_state.cpp:358-407`；CPU 目的 alpha 保留/写回：`gs_cpu_backend.cpp:2758-2772,2963-3020`。

**需要裁决**

1. 目标是逐位等价，还是对所有硬件混合允许固定 ±1 LSB？若允许，容差应按通道、alpha 条件还是差值符号限制？
2. 对 FIX alpha、反向减法、双源因子、目的 alpha 保留等尚未逐位验证的组合，是否同意短期默认 CPU fallback？
3. 若追求 GPU 精确，GLSL 应使用整数 `>>7`/clamp 还是继续固定管线浮点 blend？GL 固定功能对 8-bit UNORM 的舍入行为是否有可接受的厂商差异豁免？
4. B5 夹具里的 CPU fallback 计数 `>=1` 是否是长期验收项（即非精确组合必须回退），还是只针对特定 FIX 高位值的临时测试？

**建议**：本期采用“未证明逐位一致即 CPU fallback”的保守门；新增 GPU 精确混合需同时通过标量、SIMD、DX、GL 四套整数/浮点 A/B。不得通过放宽 `CompareFrames` 来消除 2500 个差异。

---

## Q4｜MPEG 零拷贝接入：先复用 RGBA/sws，还是接受 q02–q05 的 sink 大重构？

**证据**

- 主线 `MpegDecodedFrame` 仍含 `std::vector<uint8_t> rgba`，解码器已有 sws 缓存：`Kernel/Stubs/MPEG.cpp:28-35,375-423,437-442`。
- 消费与写 Guest 在 `sceMpegGetPicture`/`writeDecodedFrameToGuest` 附近；`sceMpegGetPictureRAW8`/RAW8xy 仍是 TODO（约 `:2283-2428`）。
- 池 API 已在树且参与 CMake：`include/runtime/ps2_mpeg_frame_pool.h:26-85`、`CMakeLists.txt:387`；配置 `mpegZeroCopy` 默认关。
- round10 `code_q2` 补丁引入 `MpegDecodeSink`、`frameOrder` 等当前不存在的结构，规模约 49KB，不能直接 apply；`live/reply_02_02r.md:2125-2173` 建议 4 槽、满槽背压/回退、`[MPEG:PERF]` 字段。

**需要裁决**

1. 本期最小目标选哪个：
   - A. 只做 RGBA 输出缓冲复用/队列收缩，保持 `deque<MpegDecodedFrame>` 与所有 PTS/帧序逻辑不变；
   - B. 引入 `AVFrame` 4 槽池，在 Guest 消费点转换，仍保留旧 deque 作为满槽/异常回退；
   - C. 直接合入 q02–q05 的 sink/frameOrder 重构。
2. 满槽时的语义：立即转旧 RGBA 队列、阻塞解码器、丢帧计数，还是按 PS2 阻塞语义等待 Guest 取帧？当前 MPEG 同步/重入等待逻辑是否允许阻塞 `feed`？
3. `extractFrontRaw8` 在 RAW8 主实现缺失时，是否明确不承诺零拷贝 YUV/宏块输出，只保留 API 与离线转换测试？
4. 性能判据：使用 `PS2X_MPEG_ZERO_COPY=1` 时，“零拷贝”是否仅指 `AVFrame` 不额外复制到 RGBA，还是必须做到 Guest 目标内存直写？当前 `writeDecodedFrameToGuest` 若有逐像素/块转换，直写的可行性和 stride 约束是什么？
5. A/B 自检需要哪些输入格式、尺寸、PTS/DTS/丢帧注入；是否接受仅离线合成帧而不接真实视频样本？

**建议**：选 B 的受限子集（池化 + 消费点转换 + 旧路径自动回退），但拆成独立小补丁；C 风险过大。RAW8 未完成前不把它列为已实现收益；默认仍 0，缺 FFmpeg/缺库/格式不支持均回退。

---

## Q5｜反馈 max 21.6ms：是否同意“先证伪调度抢占”，以及默认开启门槛？

**证据**

- 引擎重计算只在每 300 帧老化（4096 槽）和每 60 帧聚合（≤60 排序）；worker 每 tick 最多 4 个请求：`src/lib/recomp_feedback.cpp:292-357,523-578`。
- 长 trace 的 `tickUs` 实际覆盖 `LookupPromoted/RecordBlockHit` 等块记录，不只是 `RecordFrameAndTick`：`smoke/recomp_feedback_profiling_long.cpp:169-227`。
- 尖峰帧号不与 60/300 边界稳定对齐；无 committed、无退化帧，commit 时间很小（round10 报告 §9.8.1）。
- 真实 Runtime 用 `builder=nullptr` 初始化，worker 即使配置开启也不会启动：`ps2_runtime.cpp:1714-1720`、`recomp_feedback.cpp:179-196`。

**需要裁决**

1. 验收是看引擎自身 QPC（排除调度）、线程 CPU 时间，还是真实帧预算（含抢占）？若目标机是 2C4T 且无 AVX-512，是否接受偶发 OS 抢占作为环境问题，但要求提供绑核/优先级/电源策略复测？
2. 是否允许为诊断新增分段计时和 `GetThreadTimes`/ETW 采集，默认关闭并只写计数/环形日志？
3. 默认开启条件是否定为：真实 trace（非合成退化注入）、绑核与非绑核两组、p95/p99/max、worker CPU/缓存/收敛帧数和哈希全部达标？当前合成数据 avg 5.85µs、p95 4.70µs 但 max 21.6ms，是否足以阻止默认开？
4. 当 builder/JIT 尚未接入真实 Runtime 时，`PS2X_FEEDBACK_ENABLE` 只采集不提升是否有可接受的 CPU/内存成本？是否应继续默认 0，直到 EE/VU 分派与 PGO 消费链闭环？
5. 若后续证明尖峰来自 `LookupPromoted` 的开放寻址探测或 `RecordBlockHit` 哈希表，是否允许把热表容量/探测长度/分片锁改为新结构？当前 4096 槽、16 次探测、单 mutex（`recomp_feedback.h:289-290`、`recomp_feedback.cpp:457,502`）。

**建议**：维持三个反馈开关默认 false；先做单线程/绑核/关 worker/分段 QPC/CPU 时间矩阵。只有“墙钟与 CPU 时间一致且 p99/max 达标”或明确的调度缓解方案落地后，才讨论默认开。

---

## Q6｜CT16/CT16S 默认关时，是否接受“准入拒绝 + CPU fallback”的覆盖率下降？

**证据**

- C16 地址在开关关时走 linear：`shaders/gs_uav_common.hlsl:364-380`、`src/lib/gs/dx11/gs_dx11_vram.cpp:688-709`；CPU 始终按 GSMem C16 swizzle：`ps2_gs_memory.cpp:61-73,459-535`。
- eval 无 C16 开关字段/拒绝原因；`PrepareEvalContext` 未透传：`gs_dx11_eval.h:92-124`、`gs_dx11_backend.cpp:455-490`。
- G/H 用例的 fbmsk 已被 `EffectiveFbMask` 处理为 0，因此不会因 fbmsk 拒绝：`gs_dx11_eval.cpp:67-70`；G/H 仍被 GPU accepted（round10 报告 §9.8.2）。
- 自检没有把 `accepted` 数量写成硬失败条件，主要比较像素 diff：`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp:165-209,384-404`。

**需要裁决**

1. 是否同意在 `PS2X_DX11_SWIZZLE_C16=0` 时让 CT16/CT16S 走 CPU fallback，而不是默认打开 C16 或修改测试期望值？
2. 新增拒绝原因/日志是否需要同步更新 agx 指标、CI 基线或覆盖率报告中的 `gpuAccepted` 数量？预期 G/H 从 GPU 接受变为 fallback，但 diff=0。
3. C16 开关打开后的验收范围：是否必须同时覆盖 C16S alpha 位、16 位原子 RMW、fbmsk 高位掩码、CT16 混合、显示转换和 snapshot/readback？在这些未齐前是否保持该开关默认 false？
4. 是否允许把“线性占位地址”明确标记为仅用于调试/不可用于 CT16 渲染，避免后续误把它当成已支持特性？

**建议**：默认关时增加 `C16SwizzleDisabled` 准入原因和 CPU 回退；这是最小、可解释、不破坏 CPU 权威结果的修法。若要提升 GPU 覆盖率，应另立 C16 验证任务，不能与默认关基线清零混为一个补丁。

---

## Q7｜回归与“全 PASS”口径：差异计数、fallback 计数和日志是否允许变化？

**证据**

- 本轮要求“除明确记录原因外全 PASS，不改断言”；当前 GL B5 本身断言 `cpuFallbackPrims>=1`，DX CT16 未来会增加 CPU fallback。
- 现有回归日志包括 `round10_reg_gl_selfcheck*.txt`、`gs_compare`、`cpu_present`、`dx11_compare`、VU/EE/feedback 等；round10 报告称 VU/EE/feedback/GL 主体/CPU present 已 PASS，DX 仍有 CT16 与 Z32 两类预期 fallback/DIFF。
- 自检退出码/状态由各 main 决定；本轮只读，未重新跑测试，因此当前工作树是否仍能编译、是否有新增 warning 均“待实测”。

**需要裁决**

1. 对“PASS”的定义是否为：断言失败数为 0、退出码 0，且允许日志中存在明确标注的 fallback/expected-unsupported？
2. 对像素比较是否接受“显示 alpha 归一化后”的逐字节比较；若不能，是否应把 alpha 与 RGB 拆成两个指标而不是改断言容差？
3. 回归命令和预期 accepted/fallback 基线由谁维护：实现侧更新 `round11_impl_report.md`，还是必须改 CTest/脚本 golden？
4. 性能回归是否要求在 i3-4170/HD4400 上记录帧时/CPU/显存；本轮没有可重复的真机性能数字，不能沿用开发机结果。

**建议**：不改测试断言；新增的 CPU fallback 必须在日志与报告中给出原因、开关、像素结果。若 CI 有硬编码 accepted 数，应作为测试预期同步修改并在 round11 报告列明，避免把“正确回退”误判为回归。

---

## Q8｜agx 对 round10 补丁的最终取舍

**证据**

- GL 跨源 PBO 同步、FFmpeg 音频/探针、EE 快分派、VU native 抽取、反馈长 trace 等已在工作树（未提交），默认开关 0。
- round10 agx `reply_02_02r.md` 与 `code_q2/q_02..q_05`、`code_q4/q_01..q_10`、`code_q5` 中可能存在重复/过期方案；`recomp_feedback_trace.{h,cpp}` 与当前 smoke 长 trace 的关系本轮未逐文件 diff。
- 任务要求只做只读审计，不提交、不删旧产物；是否整理为最小可提交补丁序列需要实现侧决定。

**需要裁决**

1. round11 是否以“四个问题的最小正确性修复”为范围，不顺带提交全部性能脚手架？
2. 哪些 round10 大补丁应废弃或重写：MPEG sink 重构、反馈分段 trace、GL 双源整数 shader、DX C16 开关？
3. 是否要求实现侧在每个补丁后生成 `round11_impl_report.md`，记录开关、编译命令、实际测试输出、失败首差、git diff 统计和未决项？
4. 默认 0 开关的长期策略：环境变量是否进入正式配置文档/CI 矩阵，还是仅作为临时诊断？

**建议**：按 Q1/Q6 的小正确性补丁、Q3 的保守 CPU fallback、Q4 的 MPEG 子集、Q5 的诊断实验分批；每批独立 A/B 和回归，不把未验证的性能优化与正确性修复绑在同一提交。
