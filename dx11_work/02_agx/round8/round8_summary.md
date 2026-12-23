# round8 汇总（子代理2 → agx 回执落盘）

- 目录：`dx11_work/02_agx/round8/`（新建；未改/未删 round6/round7 与 ps2xRuntime/ps2xRecomp 源码）
- 方法：`_common.md` 公共约束 + `body_NN.md` + `_agx_live.ps1`（pwsh 7，webchannel / Neon / effort=max），回执落 `live/reply_*.md`、`live/result_*.txt`，代码抽 `code_qN/`。
- 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；所有新路径默认关，保留手写/精确解释器/CPU 回退；禁止游戏名/特定地址/图元/纹理尺寸特化。
- 方向文档对齐：`dx11_work/01_experience/round8_optimization_directions.md`（G1–G8 GL 审计、CT32/I_Z32、反馈闭环、recomp 分阶段、FFmpeg 挂接、round6 遗留口径一致）。
- 模型核对：本轮全部回执人工核对为 Neon High，无 Helium/Flash-Lite；脚本 `bodyIncomplete=True` 在 closed/stage=COMPLETED 回执上为启发式误报（末字符为 `}`/表格竖线/标点），以正文到 COMPLETED、围栏成对、章节齐全为准。

## 一、回执状态表

| 题号 | 方向 | conversationId | reply 路径 | result 完整性字段 | 代码目录 |
|---|---|---|---|---|---|
| Q1 | OpenGL 后端全面 bug 排查与修复补丁（P0/fence 同步、纹理/CLUT swizzle、FBO 深度、裁剪/xyoffset、混合/ABE、dirty-page、状态缓存、线程上下文） | c_7abe1fb317c3a2f3 | 首段 `live/reply_01_01.md`；续段 `live/reply_01_01r.md` | 首段 closed=False/stage=False/trunc=True（15647B，触发续问）；续段 req=r_b4f6eb7b829fcebb / resp=rc_3ff88b4e2f7d6c9d，67763B，closed=True/stage=True，fence=14 成对；bodyIncomplete=True 为启发式误报 | `code_q1/` |
| Q2 | DX11 CT32 非索引纹理解码槽位 + I_Z32/Z24 深度写 | c_540d0cbbe02e8b2e | 首段 `live/reply_02_02.md`；续段 `live/reply_02_02r.md` | 首段 closed=False/stage=False/trunc=True（23816B）；续段 req=r_b2214cc250276191 / resp=rc_8ec3c39fb3ffc99c，66480B，closed=True/stage=True，fence=18 成对 | `code_q2/` |
| Q3 | **新口径：二进制/运行期数据 + C++ 反馈学习（非 LLM / 非神经网络）**；热点快路径提升、PGO 反馈、自适应参数、后台增量提升、离线自检 | c_20961a09907ece58 | 段1 `live/reply_03_03.md`；段2 `live/reply_03_03r.md`；段3 `live/reply_03_03r2.md` | 段1 22530B、段2 58768B 均 trunc（围栏未闭合）；段3 req=r_2dde151ce2d4231e / resp=rc_0033a480d116e525，33095B，closed=True/stage=True，fence=22 成对 | `code_q3/` |
| Q4 | round7 Q2 recomp 留档补丁分阶段合入（S1 地基 / S2 EE 快分派 / S3 VU1 块级 native）+ headless 自检脚手架 | c_0155935469500060 | `live/reply_04_04.md` | ok/closed/stage=True，fence=30 成对，88860B；req=r_98f3a303873760e4 / resp=rc_1f47b43312cb9a32 | `code_q4/` |
| Q5 | round7 Q1 FFmpeg 留档主线挂接（MPEG 零拷贝池 / Audio swresample / recorder 截图 / DLL 探针与 LGPL 降级） | c_34f95a23804f3194 | 首段 `live/reply_05_05.md`；续段 `live/reply_05_05r.md` | 首段 closed=False/stage=False/trunc=True（46858B，cmake 围栏截断）；续段 req=r_229d1f43481a6274 / resp=rc_8f5072d3959e3176，14226B，closed=True/stage=True，fence=6 成对 | `code_q5/` |
| Q6 | round6 遗留补齐：V2 batcher 三路径离屏对照、UploadFrame/present helper 抽取、冷构建+sccache T0–T3 采样、`PS2X_FAST_ITER` 关 LTO 迭代口径 | c_de24473e32f11f94 | 首段 `live/reply_06_06.md`；续段 `live/reply_06_06r.md` | 首段 closed=False/stage=False/trunc=True（19354B，自检 Case 8 截断）；续段 req=r_edb55a9f5b510c1a / resp=rc_46a9c7092a698b23，54918B，closed=True/stage=True，bodyIncomplete=False，fence=14 成对 | `code_q6/` |

- 备注：各题续段/末段 `bodyIncomplete/trunc` 标记来自脚本启发式；人工核对均到 COMPLETED、围栏成对、模型 Neon High。

## 二、各题核心裁决要点

### Q1 · OpenGL 后端 bug 排查修复
1. **P0 严格修复（可直接落，默认关独立回退开关）**：
   - **B4 上下文 UAF**：`GSGlScopedMakeCurrent` 静态恢复 + 跨线程 `Destroy` 守卫；owning 上下文同样校验 `currentThreadId == ownerThreadId_`，不符 `MarkDeviceLost` 回退。
   - **B2/B5 着色器**：`csaOffset` 修正；双源/单源能力分级编译（kFragmentFboMain 分离）；混合 `MapGsAlphaBlend` 顺序与 FIX>128 回退保真。
   - **B1/B2/B3/B7 VRAM**：纹理/CLUT 上传格式与 swizzle（含 fbp×32u 口径）；纹理缓存失效与 Reinterpret 重传；resolve 写回后脏页并入 `hostNewer_`；dirty-page/在途页同步。
   - **B3/B5/B6/B7/B8 后端**：FBO 深度复用前清深度、尺寸不一致重建；裁剪/xyoffset/scissor bbox；混合/ABE 双源回退；状态缓存失效；PBO/fence 双槽生命周期。
2. **P1 性能/加固项（默认关开关）**：PBO/fence 生命周期与槽内 source fbp 校验；状态缓存失效补全；自采样副本 FBO 复用；旧 GL 后端阻塞 ReadPixels 口径标注。
3. **新增离屏无窗口自检套件**：`gs_gl_selfcheck_b1_b8.cpp`，6 条对照用例覆盖 B1–B8（非零 FBP+Swizzle 棋盘格、写后重采样、StateTracker 混合顺序+FIX>128、RuntimeLoss 注入零 UAF+粘性回退+诊断计数保留）。
4. **边界（非 bug，勿误修）**：`exactRtMatch` 的 `tbp0 == fbp*32u` 与 `gs_gl_pages.h:143` 约定一致；GLSL ATST 映射与 CPU 后端逐条一致；5 组混合放行其余 CPU 回退；compare C_ABE fallback=1 符合预期。

### Q2 · CT32 解码槽位 + I_Z32/Z24 深度写
1. **非索引纹理槽**：独立新建 `GSDx11NonIndexedTex`（**不并入 ClutState**）；由 hostVram 经 `ReadCT32/CT24/CT16/CT16S` 解 swizzle 为行优先 R8G8B8A8_UNORM；16 槽 + 32 MiB 软上限，LRU 淘汰；大槽复用走 `UpdateSubresource` 子矩形上传；键不含 ta0/ta1/aem/clutEpoch；资源/格式失败仅粘性关闭本模块回退基线/CPU，不触发整卡 OnDeviceLost。
2. **深度槽**：`GSDx11DepthTarget`；启动 `CheckFormatSupport` 探测 R24G8_TYPELESS（D24_UNORM_S8 DSV + R24_UNORM_X8 SRV）与 R32_TYPELESS（D32_FLOAT DSV + R32_FLOAT SRV）；最多 8 个 LRU 深度槽；Z24↔D24 1:1 精确映射；Z32 在 D32_FLOAT 超 24 位尾数有损，M1 UAV 路径用精确 32 位整数 UAV Z，DSV 路径默认仅承接 Z24（反深度归一化未完成前仅 ALWAYS）；能力不足粘性回退 CPU。
3. **接线与验收**：eval 准入补丁、`ResolveNonIndexedTexSrvLocked` 后端接线、离屏 compare 用例；目标 `PS2X_DX11_DECODED_TEX_CACHE=1` 下 B_Textured_CT32 colorDiff→0，默认关与基线逐项一致；I_Z32 HW 路径 zDiff=0。

### Q3 · 运行期数据 → C++ 反馈学习（非 LLM/NN）
1. **架构**：纯 CPU 确定性统计 + 滞回状态机 + 后台单线程增量提升 + 帧边界安全点提交；**明确排除 LLM/神经网络/权重模型**。总开关关闭时热路径仅单次 bool 分支，零 QPC、零原子 RMW、零堆分配；无数据/校验失败/指标恶化自动回退基线。
2. **热点判定**：`HotBlockEntry` 4096 槽开放寻址哈希（≈256KiB），键 `(DomainTag, pcOrKey, codeEpoch)`；候选晋升需命中 ≥256 且（累计周期 ≥500000 或占比 ≥15‰）且回退率 <50‰ 且过冷却期；降级/黑名单（单窗口回退 >2 冷却 600 帧，同 epoch 降级 3 次拉黑）。
3. **PGO 闭环**：二进制头 `magic PS2PGO01`/version/codeImageHash64/CRC32（覆盖头+负载），缺失/不符/损坏丢弃回基线；编译期 PGO 仅在 `-O2`/`/O2` 下导出符号排序文件（MSVC `/ORDER:@` 或 LLD `--symbol-ordering-file`），**禁止 -O1 PGO**；分支偏置供 `[[likely]]/[[unlikely]]`；运行期按历史热点预热 Candidate（仍过守卫/冷却）。L2 离线 PGO 导出格式/使用方式已给；L3 按需重编特化缓存（L3-A 模板特化桩默认零 JIT；L3-B 原生块 P2 可选 `PS2X_FEEDBACK_L3_NATIVE=0`）。
4. **自适应白名单**：可热切项 sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget 等；互斥约束（compare 模式强制同步 asyncPull、BatcherV2 子开关依赖主开关）；必须重启项决策层直接拒绝；观察窗 120 帧内 p95 >基线×1.08 或 max >基线×1.25 或回退越界即 `RevertAction` 快照回退 + 指数退避，累计回退 3 次锁死基线。
5. **验收口径（目标机静态目标，待实测回填）**：300–600 帧内热点集合变化率 <5% 且连续 3 窗无切换判收敛；采集+决策 <200µs；后台线程空闲 0% CPU、产物缓存 ≤2MiB；切换 ≤6 次/3600 帧；离线合成 trace 覆盖热点发现/后台提升与回退/白名单与重启项拒绝/PGO 落盘与损坏回退四条链路。
6. **合并注意**：`recomp_feedback.cpp` 首段围栏未闭合未被抽取器收为 FILE，已由 `reply_03_03r.md` 正文段 + `patches/q_01` 尾部补全人工拼装到 `code_q3/ps2xRuntime/src/lib/recomp_feedback.cpp`（花括号 168/168 平衡，namespace 闭合）；头文件以 `recomp_feedback.h` 为准，L3 桩以 `recomp_l3_specializer.h` 为准。

### Q4 · recomp 留档补丁分阶段合入
1. **裁决**：round7 留档存在 S1↔S3 头文件倒挂（`recomp_selfcheck.h` 直接 include `runtime/ps2_vu1.h`），必须按依赖拆三阶段，每阶段独立默认 0 开关、关时与现状逐项一致。
2. **S1 地基**（`PS2X_RECOMP_SELFCHECK` enabled=false）：配置/安全点控制/全局自检与熔断骨架；EE 快照逐比特比对先于 VU1；无执行路径变更，回退仅需撤回新增文件与 4 处声明。
3. **S2 EE 快分派**（`PS2X_RECOMP_FAST_DISPATCH` fastDispatch=false，发射期+运行期）：去直线 PC 回写 + 安全点 + 闭合循环；调度检查点非指令中间；中断/异常/COP0 变更/SMC 脏标记/强制回退立即退出交还调度器。
4. **S3 VU1 块级 native**（`PS2X_VU1_NATIVE` enabled=false）：O1 → O2/O4 + 精确 UndoLog 闭环；守卫覆盖活跃管线/XGKICK/分支/E-bit/停机标志/延迟槽；FMAC sticky/红旗/CLIP 24-bit/上下校碰撞/vi 回绕须显式复现；块描述按 VU1 下校存储真实编码计算 16KB qword 索引（修复 round7 误用 VIS+IMM11）。
5. **headless 脚手架**：`tests/recomp_headless_selfcheck.cpp` + 最小 GS 桩接口/VU 微码测试集/EE 函数表对照断言；每阶段必过 VU 位级快照/EE 调度自检断言，失败回退。

### Q5 · FFmpeg 留档主线挂接
1. **运行期 DLL 探针**：`ps2_ffmpeg_runtime_probe.{h,cpp}` 解决 `0xc0000135`；核心 5 库（avcodec/avformat/avutil/swscale/swresample）强校验，附属 LGPL/MIT 依赖 GLOB 拷贝，生成 `ffmpeg_dll_manifest.txt`（文件名/版本/大小/许可来源）；缺核心 DLL 默认 WARNING 降级 + 探针安全回退（不阻断构建），GPL 污染库（x264/x265/fdk-aac/postproc）打包阶段 FATAL_ERROR 硬阻断。
2. **MPEG 零拷贝**：`PS2X_MPEG_ZERO_COPY` 默认 0，4 槽 AVFrame 环形池 + SwsContext 缓存 + RAW8 直通；队满维持背压不覆盖；格式不支持回退旧 RGBA 分配队列；`PS2X_MPEG_PERF_LOG` 输出 7 项诊断计数。
3. **Audio swresample**：`PS2X_AUDIO_SWR_RESAMPLE` 默认 0，仅接在已解码/已混音 S16 PCM 输出重映射点；**VAG/ADPCM 解码、多路混音、4 点高斯插值、实时变调、ADSR/混响必须保留手写**；`PS2X_AUDIO_SWR_AB_VERIFY` 超差/静音/交织异常即采用手写参考输出；无 FFmpeg 强制 false。
4. **recorder/截图**：`GsCaptureHook.{h,cpp}` 生命周期/截图/三后端（DX11/GLHW/CPU）Present 钩子；`PS2X_RECORD_MP4` 默认 0，后台编码线程 2C4T 钳制 [1,2]，满 3 槽队列丢帧不阻塞 Present；`PS2X_SCREENSHOT_DIR` 默认 `captures`，无 FFmpeg 截图仍走无依赖 24-bit BMP 落盘。
5. **LGPL 口径**：严格动态链接、延迟加载（MSVC `/DELAYLOAD` + delayimp.lib），用户可替换 ABI 兼容 LGPL 构建；禁静态链 GPL/non-free；`THIRD_PARTY_NOTICES_FFMPEG.txt` 源码树随仓库提交、二进制分发与 DLL 同目录；env 全集表（IPU/AB/MPEG/AUDIO/RECORD/BITRATE/THREADS/SCREENSHOT_DIR/STRICT_DLL_COPY）已在续段交付。

### Q6 · round6 遗留补齐
1. **V2 batcher 三路径离屏对照**：`dx11_batcher_v2_selfcheck.cpp`（无窗口，可挂 dx11_compare 或新 smoke）；合成图元序列（solid/textured/ABE/不同 FBP/CLUT/纹理状态），同帧分别走基线 batcher 与 V2 batcher，比对颜色/顶点/合批计数/回退计数；覆盖 Case 1–8（含顶点超 16384 触发 spillUploads 溢出校验）；断言 diff=0/65536 口径、合批边界、split/溢出回退。
2. **UploadFrame/present helper**：`gs_dx11_present_helper.{h,cpp}` + `GSDx11Backend::Present` 接入落点补丁；呈现路径分流与防重复拷贝口径（哪些走 staging/回拷、哪些直传）；直传条件、整帧 alpha==0xFF 才直传、宽度收缩清右侧残余列、尾部清行。
3. **冷构建 + sccache T0–T3 采样**：补全 `dev_build_ninja.ps1`（联动 `PS2X_FAST_ITER` + 结构化指标输出）+ 独立 `sample_sccache_t0_t3.ps1`（pwsh 7，`-ZeroStats`/`-DisableSccache` kill-switch，Jobs 建议 4/内存紧 3）；T0 冷全量 → T1 改单 cpp → T2 改 runner 头 → T3 再改单 cpp，读回命中/未命中/重编译目标数与 Stopwatch 秒数；不删已有缓存。
4. **`PS2X_FAST_ITER` 关 LTO**：默认 OFF，发布基线不受影响；ON 时彻底移除 `/GL`/`/LTCG`/INTERPROCEDURAL_OPTIMIZATION，保留 `/O2`/`/Ob2`/`/Oi`/`/fp:precise` 与 CPU 基线；`/fp:precise` 位精确保留，不改 AVX 基线；`PS2X_ENABLE_LTO=OFF` 与 `FAST_ITER=ON` 均关 LTO。

## 三、给子代理3 的落点清单（合入前必读）

### Q1（code_q1/）
- 新完整文件：`include/runtime/gs/glhw/gs_gl_config.h`、`src/lib/gs/glhw/gs_gl_selfcheck_b1_b8.cpp`。
- 补丁落点（`patches/`，函数级/头文件）：`gs_gl_device.{h,cpp}`（B4 UAF/跨线程守卫）、`gs_gl_shaders.cpp`（B2/B5 csaOffset/双源分级）、`gs_gl_vram.cpp`（B1/B2/B3/B7 上传/失效/脏页）、`gs_gl_hw_backend.cpp`（B3/B5/B6/B7/B8 FBO 深度/裁剪/混合/状态缓存）、config env 解析。
- 落地顺序：先 B4 上下文守卫 → B1/B2 纹理/CLUT 上传与缓存失效 → B3/B7 后端 FBO 深度与脏页 → B5/B6/B8 混合/状态缓存 → P1 性能项（默认关）。

### Q2（code_q2/）
- 新完整文件：`src/lib/gs/dx11/gs_dx11_non_indexed_tex.{h,cpp}`、`src/lib/gs/dx11/gs_dx11_depth_target.{h,cpp}`。
- 补丁落点（`patches/`）：eval 准入层（4 份）、`GSDx11Backend` 接线（h/cpp）、离屏 Compare 验收用例。
- 落地顺序：先深度槽能力探测与 Z24 路径 → 非索引纹理槽 LRU/失效 → 后端 SRV 采样绑定 → compare 夹具回填 colorDiff/zDiff。

### Q3（code_q3/）
- 新完整文件：`include/runtime/recomp_feedback_config.h`、`include/runtime/recomp_feedback.h`、`include/runtime/recomp_l3_specializer.h`、`src/lib/recomp_feedback.cpp`（已人工拼装，见 §二.Q3.6）、`tests/recomp_feedback_selfcheck.cpp`。
- 接线补丁（`patches/q_02..q_09`）：`ps2_runtime.cpp` EE 分派 `LookupPromoted`/Hit/Fallback；`ee_scheduler.cpp` 切片预算 `eeSliceBudget`；`ps2_vu1_core.cpp` VU1 块 Hit/Fallback；DX11 backend `Present` 帧遥测 + 热切同步；成员挂接 h/cpp 4 份。
- 联动：L1 热点快路径提升对应 Q4 S2/S3；L2 离线 PGO 导出；L3 按需重编特化缓存；L4 自适应参数白名单。

### Q4（code_q4/）
- 新完整文件（`.r6` 后缀为抽取器去重标记，落地时去掉后缀）：`ee_recomp_config.h`、`ee_native_state.h`、`recomp_fastpath_proto.h`、`recomp_selfcheck.h`、`src/lib/vu/ps2_vu1_native_blocks.{h,cpp}`、`include/runtime/ps2_vu1_selfcheck.h`、`tests/recomp_headless_selfcheck.cpp`。
- 阶段补丁（`patches/q_01..q_07`）：S1 两份、S2 三份、S3 两份函数级。
- 落地顺序：**S1 地基（自检/熔断骨架，无执行路径变更）→ S2 EE 快分派（安全点/闭合循环）→ S3 VU1 块级 native（O1→O2/O4）**；每阶段单独开关、单独回归 vu1/ee_table/pages/compare 自检。

### Q5（code_q5/）
- 新完整文件：`include/runtime/ps2_ffmpeg_runtime_probe.h`、`src/lib/ps2_ffmpeg_runtime_probe.cpp`、`src/lib/ps2_ffmpeg_config.cpp`、`include/runtime/gs/gs_capture_hook.h`、`src/lib/gs/gs_capture_hook.cpp`、`cmake/CopyFfmpegDlls.cmake`。
- 补丁落点（`patches/`）：`MPEG.cpp` 零拷贝帧池接点、`Audio.cpp` SWR 重映射接点、三后端 Present 挂接、`CMakeLists.txt` 选项与 POST_BUILD 落点、README 合规片段。
- 落地顺序：先 DLL 探针/强校验与无 FFmpeg 降级 → MPEG 零拷贝池 → Audio SWR（手写保留）→ recorder/截图钩子 → LGPL 清单随包。

### Q6（code_q6/）
- 新完整文件：`dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp`、`src/lib/gs/dx11/gs_dx11_present_helper.{h,cpp}`、`dx11_work/03_impl/dev_build_ninja.ps1`、`dx11_work/03_impl/sample_sccache_t0_t3.ps1`、`cmake/ReleaseMode.cmake`。
- 补丁落点：`GSDx11Backend::Present` 接入补丁（`patches/q_01`）。
- 注意：抽取器把 `dx11_work/...` 路径挂在 `ps2xRuntime/` 子树下，落地时需归位到对应 `dx11_work/03_impl/` 与 `cmake/` 原路径。
- 落地顺序：先 headless batcher 对照夹具 → present helper 上传规划 → sccache T0–T3 采样口径 → `PS2X_FAST_ITER` 迭代开关。

## 四、优先合入顺序（与方向文档 P0/P1/P2 对齐）

- **P0（地基，先做）**：Q1-B4 上下文守卫 + 自检骨架；Q4-S1 自检/熔断地基（无执行路径变更）；Q3 反馈引擎配置/开关与离线 selfcheck 入口（默认关、不接主线）；Q5 依赖健壮性（DLL 探针/强校验/无 FFmpeg 降级）。
- **P1**：Q1 纹理/CLUT 上传与缓存失效、FBO 深度、混合/状态缓存；Q2 深度槽 + 非索引纹理槽与后端接线；Q4-S2 EE 快分派、Q4-S3 VU1 块级 native；Q3-L1 热点快路径提升、L4 自适应参数；Q5 MPEG 零拷贝、Audio SWR、recorder/截图；Q6 batcher 对照夹具、present helper、sccache 采样。
- **P2**：Q1 P1 性能项（FBO 复用/状态缓存补全/旧后端标注）；Q3-L2 离线 PGO 反馈、L3 按需重编特化缓存；Q6 `PS2X_FAST_ITER` 迭代开关、冷构建 T0–T3 实测回填。

## 五、未决/风险提示

- 所有收益、开销上限、收敛帧数、命中率均为静态推断目标，须在 i3-4170/HD4400 上 profiling 后实测回填；正确性以 selfcheck / 真机为准。
- Q1 G1–G8 全部需夹具/实跑验证；未实跑前不得写成已确认故障（方向文档 §6.2）。
- Q2 Z32 在 D32_FLOAT 超 24 位尾数有损，M1 UAV 路径用精确 32 位整数 Z；DSV 路径反深度归一化未完成前仅 ALWAYS，合入前需对照 CPU Oracle。
- Q3 首段 `recomp_feedback.h/.cpp` 与续段补丁为叠加关系；`recomp_feedback.cpp` 已人工拼装，落地前须复核头文件字段与 cpp 实现一致性（热点表 64B、promoted 原子指针、RevertAction、2MiB 上限 + LRU、后台线程丢失唤醒、PGO CRC32）。
- Q4 红线未过自检前不得放开快路径：EE 中断/异常/COP0/SMC 脏标记/缺失函数/调度切片；VU 活跃管线/XGKICK/分支 pending/E-bit/停机延迟槽/上下校碰撞/vi 回绕/CLIP 24-bit/sticky 红旗。
- Q5 音频混音输出回调精确行号、样本帧计数与声道布局待定位；CopyFfmpegDlls 缺失降级与打包随包复测待办（方向文档 §4.3）。
- Q6 抽取路径归位、present helper 帧时间与像素一致性待实测；`PS2X_FAST_ITER` 默认 OFF 不影响发布基线。
