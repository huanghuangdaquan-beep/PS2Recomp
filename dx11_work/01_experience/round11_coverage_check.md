# round11 覆盖校验（只读审计）

- 审计时间：2026-12-23；工作区 `C:\Users\nb\Desktop\ps2recomp`，基线 HEAD `0681ef2`。
- 本轮动作：仅读取源码、既有报告/日志；新建本目录下 3 份 round11 报告。**未修改源码、未编译、未运行测试、未删除或覆盖 round6–10 产物。**
- 未实测项均明确写“待实测”；测试数字来自 round10 日志/报告，不代表本轮重新验证。

## 1. 任务逐项覆盖矩阵

| 子任务 | 源码/证据覆盖 | 候选根因与落点 | 状态 | 未闭环/风险 |
|---|---|---|---|---|
| GL B1_B2 `diff=65536`、readvram `0xFFE04020` vs `0xFF112233` | `gl_b1_b8_selfcheck.cpp:123-235`；`gs_gl_hw_backend.cpp:1351-1431`；`gs_gl_vram.cpp:737-820,1149-1288,1445-1549`；`round10q47...txt` | ① 显示 alpha/host 解码口径；② 纹理页 epoch/CLUT/overlap 未上传；③ UV/FST/半像素或 y 翻转；④ 非零 FBP 页几何/RT 扩容。先加只读诊断与首差 dump，不改断言 | 静态定位完成；真实根因待实测 | 仅改 alpha 不能证明 RGB 陈旧已修；需要逐通道、逐页日志与 A/B 帧导出 |
| GL B3 `diff=65536`、`redPx=0x802828FF` | 夹具 `:240-287`；蓝点/红绿三角颜色 `:253-278`；同步 `gs_gl_vram.cpp:1149-1210,1212-1288`；Present `gs_gl_hw_backend.cpp:1059-1155` | 红色字节序正确（R=FF/G=28/B=28/A=80）；首要怀疑未覆盖背景 alpha 展示差异，其次 host 蓝点页上传、GPU 红/绿绘制与 resolve 顺序 | 静态定位完成；待实测 | 不能按“R 到 B 通道”误修；需比较蓝点和绿三角区域首差，而非只看红点 ReadVram |
| GL B6 `diff=98304`、高 RT/动态 bbox | 夹具 `:292-337`；RT 尺寸/扩容 `gs_gl_vram.cpp:441-465`；脏矩形 `:388-420`；重建后同步 `:1149-1210` | ① 未覆盖区域 alpha；② 高尺寸 384→416 后页几何/回填；③ XYOffset 与 scissor/viewport 原点或裁剪；④ Present 高度/stride 口径 | 静态定位完成；待实测 | 若只修高度而忽略 alpha，可能仍全帧计数；需按 RGB/A 分离统计 |
| GL B5_B8 `diff=2500 fallback=1`、`dstAlpha=0x40 fixR=200` | 夹具 `:342-404`；CPU 公式 `gs_cpu_backend.cpp:2719-2772,2906-3020`；GL 配置/能力/状态/shader `gs_gl_config.cpp:129`、`gs_gl_shaders.cpp:379-412`、`gs_gl_state.cpp:358-407` | 能力已支持 dual source；差异更像负差值舍入、UNORM 浮点/量化、FIX alpha 或目的 alpha 保留。短期对未验证 ABE 组合 CPU fallback；长期整数公式 parity | 候选排序完成；修复未实施 | “CPU fallback=1”当前只覆盖 FIX=0xC0 批次；若要全 ABE 精确回退需扩 eval/状态门，默认仍应关闭或明确 CPU 优先 |
| MPEG 零拷贝池接主线 | `Kernel/Stubs/MPEG.cpp:28-35,74-229,335-442,1689 附近,1852/1950/2065/2283-2428/2502 附近`；池 `ps2_mpeg_frame_pool.h:26-85`、`.cpp`；`CMakeLists.txt:387`；`ps2_ffmpeg_config.cpp`；round10 `reply_02_02r.md:2125-2173`、`code_q2` | 先做池化 AVFrame/消费点 RGBA 转换与旧 deque 回退；Flush/Reset/Clear/Delete 重置；逐像素/PTS/帧序/丢帧自检。RAW8 因 `sceMpegGetPictureRAW8` TODO 不能作为本期直通收益 | 接入方案与差异评估完成；未改代码、未构建 | q01–q05 是旧 `MpegDecodeSink/frameOrder` 大重构，不能直接 apply；生命周期和异步 Guest 引用需实现时复核 |
| 反馈 max 21649.60µs | `recomp_feedback.cpp:106-196,269-358,425-579,597-602,1067 附近`；`ps2_runtime.cpp:1703-1752`；`recomp_feedback_profiling_long.cpp:31-33,112-145,167-227`；round10 报告 §9.8.1 | 计时含 Lookup/RecordBlockHit，不只是引擎聚合；重计算在 60/300 帧边界，尖峰帧不匹配；真实 Runtime builder=null 且 worker 不启动。优先 OS 抢占/线程调度，其次哈希探测/锁/日志等真实开销 | 归因纠偏与复测方案完成；未实测 | 当前合成 trace 不能证明真实游戏帧无尖峰；默认开关继续 false 的建议成立，但最终阈值需 agx/实现实测确认 |
| CT16/CT16S 默认关残留 DIFF | `gs_dx11_config.cpp:157`；`gs_dx11_eval.cpp:28-70,225-259`；`gs_dx11_eval.h:48-124`；`gs_dx11_backend.cpp:224-258,340,455-490,1186,1367-1405`；`gs_dx11_vram.cpp:671-709`；`gs_uav_common.hlsl:356-402`；`ps2_gs_memory.cpp:61-73,211-212,459-466,528-535`；夹具 `:28-63,165-209,352-368,384-404` | 默认关时 GPU linear 地址与 CPU GSMem C16 swizzle 不一致，且 eval 无 C16 门；最小修法是 ctx 字段+拒绝原因+CPU fallback。不是夹具期望错误，也不是单纯编译器问题 | 根因与最小补丁点完成；未改代码 | 打开 C16 后的 alpha/RMW/fbmsk/混合仍需独立验证；accepted 数和 CI golden 可能变化 |

## 2. 已核对的“不能误判”事项

1. `0x802828FF` 按小端字节序是 `R=0xFF G=0x28 B=0x28 A=0x80`；B3 红色中心读回并不表示 R/B 通道互换。
2. `diff=65536/98304` 在 round10 几何对齐后是真实像素计数；`4294967295` 才是 `CompareFrames` 的尺寸/字节不足哨兵（`gl_b1_b8_selfcheck.cpp:86-94`）。
3. B5 日志的 `fallback=1` 至少对应 FIX=0xC0 批次；不能据此宣称所有混合批次均已 CPU 回退。
4. B7 与 B4 在 round10 报告中已 PASS；本轮没有发现需要推翻该结论的新证据，但未重新运行。
5. 反馈 `RecordFrameAndTick` 的聚合排序/老化是有界的（60 个 float、4096 槽、每 tick 最多 4 个 worker 请求）；21ms 尖峰目前缺少内部 QPC/线程 CPU 证据，不能写成“确定由 sort/scan 导致”。
6. MPEG 主线已经缓存 `SwsContext`，因此“每帧都重建缩放上下文”的旧假设不成立；剩余明确分配是每帧 `rgba` 向量及可能的 Guest 拷贝。
7. CT16 问题在默认 `PS2X_DX11_SWIZZLE_C16=0` 下的安全方向是 CPU 回退；默认打开 C16 不是低风险修复，因为 C16S alpha、16 位原子和 fbmsk 尚未全部闭环。
8. 本轮没有运行 `git add/commit`、没有删除 `dx11_work/02_agx/round10` 或 `03_impl` 任何日志；旧报告内容仅被引用和追加分析。

## 3. 回归与验证缺口（实现侧执行）

### 3.1 必跑命令类别（具体命令以仓库现有 CTest/构建脚本为准）

- GL：`gl3`、`gl1`、`gl2`、`gl_hw`、`gs_compare`、`cpu_present`、`gl_b1_b8`。
- DX：`dx11_compare`；关注 G/H 从 accepted 变 fallback 后 diff=0、退出码和 accepted/fallback 汇总。
- 反馈：`recomp_feedback_selfcheck`、`recomp_feedback_profiling_long`；增加分段 QPC 后需确认原断言（chains、hash、无 committed/退化等）仍通过。
- MPEG：现有 `test_ffmpeg_degrade_offline` 与新增逐像素等价测试；在无 FFmpeg DLL 环境必须验证缺库降级，不允许因测试链接失败阻塞默认构建。
- 通用：VU/EE 表/调度回归、CPU present 像素匹配、编译 warning/error。

### 3.2 每个 GL 补丁需要的证据

- 开关默认值、实际 env 解析、日志中 FBP/FBW/PSM/RT 尺寸/页集/epoch/fence/PBO 路径。
- B1/B3/B5/B6 的首差坐标、CPU/GL 像素、alpha 与 RGB 分离统计、`cpuFallbackPrims`、accepted/fallback。
- B7 跨源 fbp 槽仍需单独复测；`PS2X_GL_PBO_CROSS_SOURCE_SYNC=1` 是诊断/实验开关，不代表默认开启。
- 若采用显示 alpha 归一化，必须额外证明 `ReadVram` 仍返回真实目的 alpha（B5 `0x40`），且 CPU present 行为没有被误改。

### 3.3 MPEG 验证缺口

- 未实际编译/链接 FFmpeg 相关目标；`ps2_mpeg_frame_pool.cpp` 虽在 `CMakeLists.txt:387`，但其依赖的 FFmpeg 头/库路径和缺失 DLL 分支是否完整，需要实现侧构建确认。
- 未确认当前 `MpegFfmpegDecoder` 的 `feed` 入队、`sceMpegGetPicture` 等待/重入与 `writeDecodedFrameToGuest` 的精确同步关系；接入前应重新 Read 最新行号与调用链。
- 未找到可直接复用的 MPEG 像素 golden；新增测试应使用合成帧，不依赖游戏素材或特定游戏地址。
- RAW8/RAW8xy 仍是 `TODO_NAMED`，本轮不得把“零拷贝 RAW8 宏块”列为已完成。

### 3.4 反馈验证缺口

- 长 trace 是合成负载，不能证明真实 EE/VU/GS 多线程帧时序；真实 trace 未执行。
- 未采集 `GetThreadTimes`/ETW/电源计划/亲和性数据；2C4T 抢占只是候选根因。
- 真实 Runtime 仍以 `builder=nullptr` 初始化（`ps2_runtime.cpp:1720`），因此后台提升线程在正式 Runtime 中不会启动；默认开 `PS2X_FEEDBACK_PROMOTION` 也不会产生 JIT 提升效果。
- 若新增诊断计时器，应默认关闭且不得在热路径进行日志格式化或堆分配；采样频率/环形缓冲容量需有界。

### 3.5 DX C16 验证缺口

- 未运行修改后的 `dx11_compare`，因此不能宣称 G/H 已 PASS；当前仅是“按静态控制流应能回退到 CPU”的推断。
- 新增 reason 后，所有 reason 名称表、指标聚合、DX 后端 fallback 日志与可能的 CTest 输出匹配需同步检查。
- `PS2X_DX11_SWIZZLE_C16=1` 下的结果本轮无新实测；不能用默认关的 PASS 推断 C16 GPU 路径正确。
- `I_Z32` 已在 round10 报告中由 `PS2X_DX11_Z32_DEPTH=0` 回退且 diff=0；本轮未发现需要扩大改动范围的证据。

## 4. 建议提交边界（避免 round6–10 工作树混杂）

1. **正确性小补丁 A**：GL Present 显示 alpha 口径（仅最终像素副本）+ 默认诊断开关/日志；若 B1 RGB 仍失败，不与该补丁强行绑定。
2. **正确性小补丁 B**：DX11 C16/C16S 默认关准入拒绝和 CPU fallback；同步 reason 名称/基线输出。
3. **混合精度补丁 C**：GL 未验证 ABE/双源组合的保守 CPU 回退；若要整数 shader，另做 A/B 和回归。
4. **MPEG 补丁 D**：先可复用 RGBA 缓冲/池生命周期与像素自检；池化 AVFrame 消费转换作为独立开关，不整包应用 q02–q05。
5. **反馈诊断补丁 E**：默认关的分段 QPC/线程时间采集与隔离脚本；默认策略维持关闭，直到达标。

每个补丁应在 `03_impl/round11_impl_report.md` 记录：实际 git diff 范围、编译命令、测试命令与原始日志路径、开关矩阵、accepted/fallback/diff、性能统计、未解决项。本轮未创建该实现报告，因为任务限定为审计与三份经验报告。

## 5. 产物路径

- `C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round11_optimization_directions.md`
- `C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round11_agx_questions.md`
- `C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round11_coverage_check.md`
