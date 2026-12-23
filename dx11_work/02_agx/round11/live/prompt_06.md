# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Round11b Q6 · GL 残留四项精确修复（真实数字已附，不改断言）

## 最新实测（`round11_impl_report.md` §11.2；`PS2X_GL_PRESENT_KEEP_ALPHA=0` 默认归一化）

- **B1_B2**：65536→**10560**；`readvram=0xFFE04020 vs 期望 0xFF112233`；首个 RGB 差异 `(128,0) CPU(33,22,11) GL(0,0,0)`。怀疑非零 FBP/UV 页地址、纹理/CLUT epoch 失效、host VRAM 写回/读回时序（PBO 槽、fence、脏页、CLUT 上传）。
- **B3**：65536→**82**；`redPx=0x802828FF` 已正确（R=255、A=255）；残差多为边缘 **1 LSB**，如 `(151,141) CPU FE / GL FF`。怀疑局部 host 同步、RT 解析、UNORM/整数舍入或边缘 coverage。
- **B6**：98304→**1830**；首差 `(79,20) CPU(FF,0,0) GL(0,FF,0)`，呈 R/G 通道或 UV/页偏移、平条带 4 几何/RT 初始化/行 stride 差异；不是纯 alpha。
- **B5_B8**：仍 **2500 且 fallback=1**；`dstAlpha=0x40 fixR=200`。能力确认：`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`，`PS2X_GL_DUAL_SRC_BLEND=1` 也仍走 CPU 兜底。必须在 GL 后端/混合 shader/状态与 CPU 整数 ABE 参考之间对齐：负差值符号、整数右移/舍入/截断、饱和、Alpha 通道保留、`dstAlpha` 与 `fixR` 计算；若硬件定点不可精确表达，要明确可验证的 CPU 定点回退条件，但不得把“能力在”误当成“公式已实现”。

## 交付要求（可直接落盘的精确补丁）

1. 每个失败项先给**根因假设的证据等级**（已由日志/源码证实、待逐像素 dump 证实），再给改动；禁止只给泛化重构。
2. 优先函数级完整替换体或 unified diff；新增成员/枚举/配置字段必须给声明、初始化、env 读取、重置/失效和日志字段。默认开关与现有 `PS2X_GL_PRESENT_KEEP_ALPHA`、`PS2X_GL_DUAL_SRC_BLEND` 保持兼容；新行为默认 0 时必须与当前已落地行为一致，失败/不支持时 CPU 回退且不触发设备丢失。
3. B1_B2 需覆盖：非零 FBP 与 TEX0/TBW/CSM/CSA/CLUT 偏移、纹理/CLUT epoch 与 host dirty 失效、ReadVram/PBO 同步和页面选择；若需要新增 dump 开关，给默认关的逐像素诊断代码和输出格式（首差坐标、CPU/GL 原值、fbp/uv/epoch/fence）。
4. B3 需区分：边缘 coverage/AA、整数舍入（`(x+?)/255` 类）、颜色 clamp、RT resolve 与 host 写覆盖；不得通过放宽容差或改期望值消除 82 个差异。
5. B6 需核对 flat strip 4 顶点顺序/provoking vertex、scissor/viewport、FBH/FBP/RT 高度、PBO stride、UV 与页地址；`(79,20)` 的 R→G 错位要给出具体矩阵/偏移公式或证明它不是通道错位。
6. B5_B8 需给可验证的开关矩阵：默认、`PS2X_GL_DUAL_SRC_BLEND=1`、扩展/编译失败、定点 CPU 兜底；明确什么日志/计数才算 `fallback=0` 或允许的 `fallbackPrims>=1`。若 fixture 数值无法唯一反推公式，明确需要的最小 dump，不臆造 PASS。
7. 给自检增量（仅修真实同步/读取/几何，不改断言阈值）、编译命令、运行命令、预期数字与“待真机/逐像素复测”清单。

## 前情与当前工作区

`round11_impl_report.md` §11.2–11.3 是首轮落地实测；round11 已抽取的 `code_q1`/`code_q2` 包含 alpha、FBP、跨源 PBO、双源探针、shader 等补丁，但报告说明部分函数级补丁可能因行号漂移或未盲抄而未合入。请以当前 HEAD 嵌入源码为准，逐个标注“可直接应用/需调整/已存在/不可用”，避免重复整段重写。

## 嵌入源码


----- FILE: dx11_work/03_impl/round11_impl_report.md -----
# round11 实施报告（子代理3：审查/最小适配/编译/自检/回归）

> 依据 `dx11_work/02_agx/round11/` 五题 Neon High 回执。仅增量修改、未删除任何既有文件/日志/备份/构建产物，未 clean、未 commit/reset/checkout；新开关默认 0/保守回退。round10 及更早补丁保留对齐。所有数字为本机 i3-4170 2C4T + HD4400 实测（Release / VS2022）。

## 11.1 总览

| 题 | 状态 | 关键实测（详见各小节） |
|---|---|---|
| Q1+Q2 GL B1/B3/B6/B5 | **部分推进，未四项全 PASS** | alpha 契约修复使整帧失配大幅下降：B1 65536→**10560**、B3 65536→**82**、B6 98304→**1830**；B5_B8 仍 **2500/fallback=1**；B7/B4 保持 PASS。未改任何断言。 |
| Q3 MPEG 零拷贝 | **池/开关已在，decoder feed 主线本轮未接** | `PS2X_MPEG_ZERO_COPY` 默认 0 行为不变；`MPEG.cpp` 仍每帧 `av_frame_alloc`（约 257 行），无 pool 调用。逐像素 A/B 自检未新增（依赖 feed 接线）。 |
| Q4 反馈尖峰 | **分段埋点+隔离复测落地，引擎未做激进重写** | 36000 帧：avg=4.02、p95=4.50、max=**2174.10µs**；tick median=2.40/p99=43.00/max=2173.70，commit median=0/p99=0.20/max=125.70；hash 一致。绑核重复见 11.4。 |
| Q5 CT16/CT16S | **已清零（默认关 CPU 精确回退）** | 默认关 G/H：**diff=0/65536、c16Fallback=1、PASS**（原 G=1154/H=1198 残差消失）；开 `EDGE_COVERAGE+TEX_MIRROR_LAYOUT` 后 A–I 全 PASS。 |

## 11.2 Q1+Q2：GL 呈现 alpha 契约与残余根因

### 11.2.1 已落地的最小修复（有对照证据）

- 背景：CPU `GSCpuBackend::normalizePresentationAlpha`（`gs_cpu_backend.cpp:655`）在单 CRT/解码整帧与双 CRT 混合两条 Present 出口都把显示 alpha 置 255；GL 路径 C（PBO 直读）此前缺少等价归一化。B1/B3/B6 的 `diff` 是“任意通道不同即计一像素”，背景与半透明边的 **alpha 通道**会让整帧被计为失配（B3 红通道 R 实际已正确：`0x802828FF` 小端解析为 R=255）。
- 落点：
  - `include/runtime/gs/glhw/gs_gl_config.h`：新增 `bool presentKeepRawAlpha=false;`（**默认 0=归一化**），env `PS2X_GL_PRESENT_KEEP_ALPHA`（`src/.../gs_gl_config.cpp`，默认 false）。置 1 时保留 PBO 原始 alpha，供 alpha 混合/双源契约排查。
  - `src/lib/gs/glhw/gs_gl_hw_backend.cpp`：新增文件内 `NormalizeGlPresentAlpha`（按 GL 紧行步长 `width*4` 写 alpha=255，区别于 CPU 的宿主 640 步长），仅在路径 C 收割尺寸匹配（`outW==disp.width && outH==disp.height`）且未要求保留原始 alpha 时调用；路径 A/B 本就走 CPU Present，自动获得归一化。
- 备份：`dx11_work/03_impl/backup_round11_q1q2/`（改前 `gs_gl_hw_backend.cpp`、`gs_gl_config.h/.cpp`）。

### 11.2.2 `gl_b1_b8_selfcheck` 实测（默认 / `PS2X_GL_DUAL_SRC_BLEND=1` 数字相同；日志 `round11_selfcheck_b1b8_*.txt`）

| 用例 | round10c 旧值 | round11 默认（alpha 归一化） | 性质/残留 |
|---|---:|---:|---|
| B1_B2 非零 FBP/swizzle | diff=65536；readvram `0xFFE04020 vs 0xFF112233` | **diff=10560**；readvram 仍 `0xFFE04020 vs 0xFF112233` | 整帧 alpha 已消除；剩余为**非零 FBP/UV 页地址、纹理/CLUT 失效或 host VRAM 写回时序**，首个 RGB 差异 `(128,0) CPU(33,22,11) GL(0,0,0)`。需 Q1 回执 q01–q06 的 epoch/FBP 补丁，本轮未盲抄。 |
| B3 混合 RT 局部 host 同步 | diff=65536；`redPx=0x802828FF` | **diff=82**；`redPx=0x802828FF` | alpha 已正确（FF）；残留 82 像素多为边缘 **1 LSB**（首差 `(151,141) FE vs FF`）与 RT 局部同步/混合舍入，接近 Q2 整数舍入项。 |
| B6 平条带 4 | diff=98304 | **diff=1830** | 首个差异 `(79,20) CPU(FF,0,0) GL(0,FF,0)` 呈**通道/UV 或条带几何/RT 初始化**差异，非单纯 alpha。 |
| B5_B8 双源/Alpha 混合 | diff=2500，`dstAlpha=0x40 fixR=200 fallback=1` | **diff=2500，fallback=1**（`PS2X_GL_DUAL_SRC_BLEND=1` 同样 fallback=1） | 能力探针 `MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`（见 caps 日志），但该用例仍走 CPU 兜底；Q2 回执的**负差整数舍入、Alpha 保留、定点/CPU 兜底**尚未在 CPU 混合点落地（避免无函数级匹配地改全局舍入）。按回执，仅在确认驱动子项不支持时可保留 CPU 回退；本机是“能力在但策略/数值未闭合”，故**不宣称已修**。 |
| B7 PBO 换源 | PASS（f2=16/f4=0） | **PASS** | 保持。 |
| B4 设备丢失 | PASS（deviceLost=1/hwActive=0） | **PASS** | 保持。 |

- 对照实验：`PS2X_GL_PRESENT_KEEP_ALPHA=1` 时 B1/B3/B6 **精确回到 65536/65536/98304**（`round11_selfcheck_b1b8_keepalpha.txt`），证明本轮唯一行为变化是 alpha 归一化，无连带改动。
- 未改任何断言/期望值；fixture 几何口径沿用 round10c（按 Present 矩形 `min(w,h)` 与 CPU 宿主步长比对）。

### 11.2.3 GL 回归（relink 后，`round11_selfcheck_gl_*.txt`）

- `gl_selfcheck_hw`：**PASS**（`[selfcheck_hw] STATUS: PASS`）。
- `gl_selfcheck2`：**ready**，Intel HD4400 GL 4.3.0（`round11_selfcheck_gl2.txt`）。
- `gl_selfcheck3`：**PASS**。
- `cpu_present`：`pixel_match=PASS`，2.450ms/帧、reuse 解码占 7.6%。
- `gs_compare`：**PASS**（DX11 侧，链接新 ps2_runtime）。
- 编译耗时：`round11_build_gl_alpha.log` ps2_runtime 32.7s/0 error；b1_b8 链接 3.9s；各 GL smoke 3.3–5.0s。

## 11.3 Q3：MPEG 零拷贝池——默认关等价已保证，主线接线未完成

- 现状（HEAD 核对）：
  - 池与配置已在：`include/runtime/ps2_mpeg_frame_pool.h`、`src/lib/ps2_mpeg_frame_pool.cpp`（已在 `ps2xRuntime/CMakeLists.txt:387`）；`ps2_ffmpeg_config.{h,cpp}` 有 `mpegZeroCopy`，env `PS2X_MPEG_ZERO_COPY`，**默认 false**。
  - `src/lib/Kernel/Stubs/MPEG.cpp` 仍在解码时 `av_frame_alloc()`（约 257 行），且文件内 `SwsContext* m_swsCtx`（约 439 行）已缓存；**没有** `ps2_mpeg_frame_pool` / `MpegZeroCopyPipeline` 调用点，`feed` 未接池化消费点转换。
- 本轮决定：Q3 回执 q01–q04 是针对旧行号的 `MpegFfmpegDecoder` feed/flush/reset/receiveFrames 函数级整段替换，与 HEAD 存在漂移；在**没有逐像素 A/B 自检可编译验证**（回执附带的 `test_mpeg_zero_copy_ab.cpp` 尚未纳入 CMake/编译）前不盲抄整段，避免在 102KB 主线文件引入半成品。`PS2X_MPEG_ZERO_COPY=0` 时行为与 round10c 完全一致（开关未被任何新代码读取为 true 路径，实际等同现状）。
- 未落地项（如实）：① 池化 `AVFrame` 槽 + 消费点 `sws_scale` 转换 + 满槽/转换失败/seek/flush 异常回退；② `round11_mpeg_zero_copy_selfcheck` 逐像素等价与帧序测试；③ RAW8 受 `sceMpegGetPictureRAW8` TODO 限制，回执明确暂不通。
- 参考：`dx11_work/02_agx/round11/code_q3/`（含完整 `MPEG.cpp` 替换片段、`ps2_mpeg_frame_pool.{h,cpp}`、`test_mpeg_zero_copy_ab.cpp`）。

## 11.4 Q4：反馈尖峰分段 QPC/CPU 时间/绑核隔离

### 11.4.1 已落地（只加观测，不改反馈算法，默认行为不变）

`dx11_work/03_impl/smoke/recomp_feedback_profiling_long.cpp`：

- 新增 `SegmentStats{min,median,p95,p99,max}`，对每帧 **tick**（`RecordFrameAndTick`，含 16 次 Lookup/RecordHit、窗口排序、老化衰减）与 **commit**（主线程 `CommitReadyPromotionsOnMainThread` 安全点排空）分别输出分布。
- 输出整进程 `process_cpu_total_us`（`GetProcessTimes` 口径）。
- 新增隔离开关 **`PS2X_ISOLATE_AFFINITY=1`**（默认 0）：`SetProcessAffinityMask(GetCurrentProcess(),1)` 绑 CPU0，用于排除跨核迁移/调度；不触碰引擎。
- 保留原有 `frames/avg/p95/max/top10/hash/policy_guards` 字段，旧解析兼容（仅新增行）。

### 11.4.2 实测（36000 帧；日志 `round11_selfcheck_q4_long_default.txt`，EXIT=0）

- `avg=4.02µs p95=4.50µs max=2174.10µs`（阈值 avg<25、p95<200、max<2000；max 仍临界略超）。
- **tick：min=1.50 / median=2.40 / p95=4.40 / p99=43.00 / max=2173.70µs**。
- **commit：min=0 / median=0 / p95=0.10 / p99=0.20 / max=125.70µs**。
- `process_cpu_total_us=156250`（≈156ms 用户+内核 CPU 时间）；worker idle=0.00%；convergence=300、promoted=12、cache=49152B、switches/rollbacks=0；hash run1=run2=`0x57A7EF4DEBB5E105` match=YES，policy_guards=PASS。
- top1：#23964 为**退化注入帧**（mid, degraded=yes, tick 2173.70/commit 0.40）；其余高值多为非注入帧，呈偶发离群。
- 重复次数：每个进程内 `RunSyntheticTraceOnce` 跑 **2 趟**（run1/run2，hash 一致）；共 **2 个外部条件进程**（默认、绑核），每条件 36000 帧×2。

绑核隔离（`PS2X_ISOLATE_AFFINITY=1`，`round11_selfcheck_q4_long_affinity.txt`，EXIT=0）：

- avg=4.95 / p95=3.60 / max=**13748.40µs**；tick min=1.50、median=1.80、p95=3.60、p99=**42.70**、max=**13747.40µs**；commit p99=0.10、max=108.80µs。
- 进程 CPU 时间仅 **125000µs**（≈125ms/36000 帧），但最大墙钟 tick 达 13.7ms；top 尖峰中多数为 `degraded=no` 的普通帧（如 #35742 13.747ms、#01666 5.063ms），且 hash 仍逐趟一致、switch/rollback=0。

### 11.4.3 归因与默认开结论

- 分段证据：**commit 排空不是尖峰来源**（两条件 p99 分别 0.2/0.1µs、最大 125.7/108.8µs）；耗时集中在 tick。但 tick 中位仅 1.8–2.4µs、p99 约 43µs，而 max 可达 2.17/13.75ms，且 36000 帧累计进程 CPU 仅约 125–156ms——墙钟与 CPU 时间严重不成比例；**绑到单核后尖峰依旧**，可基本排除跨核迁移，更像线程被 OS 抢占/DPC/中断或同一物理核上的其他进程占用（本合成路径无 GPU 提交，故不把 GPU 等待作为主因）。这不是 O(N) LRU 等确定性算法复杂度的典型形态（回执提及的 reserve/4096 槽 O(N) LRU 属 20–150µs 量级次级项）；本轮未改反馈热路径，避免在无 ETW/逐线程 CPU 时间证据时改变哈希与开关语义。
- 绑核复测结论：`PS2X_ISOLATE_AFFINITY=1` 不消除长尾（max 反而为 13.75ms），故“绑核/关 worker”在本机不能作为修复手段；worker idle=0%、真实 Runtime 以 `builder=nullptr` 初始化时不启动 worker（子代理1 静态核查），关 worker 对该合成路径无额外收益。
- 验收口径建议：真机/ETW 或逐线程 CPU 时间（main/worker/render）+ 绑核对照；在 max 长尾于真实游戏负载下仍可复现前，**不把 `PS2X_FEEDBACK_*` 总闸与 `PS2X_RECOMP_FAST_DISPATCH` 默认改为开启**（维持 round10c 结论）。本轮未做 reserve/增量 LRU 代码修改，故不宣称性能修复。

## 11.5 Q5：CT16/CT16S 默认关 C16 拒收门 + 原因统计

### 11.5.1 落点（默认 `PS2X_DX11_SWIZZLE_C16=0`，并补 `PS2X_GS_SWIZZLE_C16` 别名）

- `include/runtime/gs/dx11/gs_dx11_eval.h`：`GSDx11RejectReason` 末尾新增 `UnsupportedC16Layout`（**追加在最后，不改变既有枚举序**）；`GSDx11EvalContext` 新增 `bool enableSwizzleC16=false`。
- `src/lib/gs/dx11/gs_dx11_eval.cpp`：原因名表追加 `"UNSUPPORTED_C16_LAYOUT"`；`hwEvaluate` 在 `FbPsm` 之后、`FbMskNonzero` 之前，对 `CT16/CT16S` 且 `!ctx.enableSwizzleC16` 直接 `Reject(UnsupportedC16Layout)`，走既有 CPU 精确 GSMem swizzle 回退。
- `src/lib/gs/dx11/gs_dx11_config.cpp`：`enableSwizzleC16` 读取 `PS2X_DX11_SWIZZLE_C16`，缺省回退别名 `PS2X_GS_SWIZZLE_C16`（仍默认 false）。
- `src/lib/gs/dx11/gs_dx11_backend.cpp`：`PrepareEvalContext` 透传 `ctx.enableSwizzleC16`；既有 `rejectCounts_[reason]` 自增（Submit 回退分支）与 `RejectCount(uint32_t)` 公共只读接口复用，数组 32 槽覆盖新枚举（索引 29）。
- `smoke/dx11_compare_selfcheck.cpp`：`CompareResult.c16Fallback` 记录 `RejectCount(UnsupportedC16Layout)` 并在非零时打印 `c16Fallback=N`；**未改任何断言/期望像素**。
- 备份：`backup_round11_q5/`（eval.h/.cpp、backend.h/.cpp、config.cpp、compare smoke）。

### 11.5.2 实测

- 严格默认环境（清除全部 `PS2X_DX11_*`），`round11_selfcheck_dx11_default.txt`，EXIT=4（唯一失败为既有 A/B 边覆盖/纹理镜像实验项的 opt-in 口径，见下）：
  - **G_Solid_CT16：accepted=0 fallback=1 diff=0/65536 `c16Fallback=1` PASS**（旧残留 colorDiff=1154 消除）。
  - **H_Solid_CT16S：accepted=0 fallback=1 diff=0/65536 `c16Fallback=1` PASS**（旧 edgeDiff=1198 消除）。
  - C/D/E/F/I 保持 PASS；F_ZWrite、I_Z32 深度写 `zDiff=0`。
  - A_Solid 在边覆盖开关默认关时 `edgeDiff=253`、B_Textured 在纹理镜像默认关时 `colorDiff=547/总 diff=800`：这是**既有的两个 opt-in 实验路径**（`PS2X_DX11_EDGE_COVERAGE`、`PS2X_DX11_TEX_MIRROR_LAYOUT`，均默认 0），不是本轮 C16 门引入；round10 报告也是在显式开启这些开关的口径下 A/B 全绿。
- 按 Q5 回执开启 `PS2X_DX11_EDGE_COVERAGE=1` + `PS2X_DX11_TEX_MIRROR_LAYOUT=1`（`round11_selfcheck_dx11_edge.txt`，**EXIT=0**）：**A、B、F、G、H、I 全部 PASS**，其中 G/H 仍为 `diff=0 c16Fallback=1`（CPU 精确回退），证明 C16 门不破坏边覆盖/镜像/深度/写入等既有回归。
- 显式 `PS2X_DX11_SWIZZLE_C16=1` 的真机 C16 布局验证未在本轮执行（回执要求采集差异像素；本机为 Intel HD4400，仅能验证门控与回退，**不得把“CPU 回退正确”报成 GPU C16 已支持**）。

## 11.6 全量回归（最终 ps2_runtime 链接后）

- `vu_headless_selfcheck`：**128 PASS / failures=0**，末例 `V12b hash=0x68be8e93b860bb2b`（`round11_selfcheck_reg_vu.txt`）。
- `ee_table_selfcheck`：**PASS failures=0**（`round11_selfcheck_reg_ee.txt`）。
- `recomp_feedback_selfcheck`：**4 chains verified**（`round11_selfcheck_reg_fb.txt`）。
- GL：hw/gl2/gl3/cpu_present/gs_compare 见 11.2.3；b1_b8 见 11.2.2。
- DX11 compare：默认与 EDGE+MIRROR 两组见 11.5.2。
- 编译均 0 error/0 fatal：`round11_build_*.log`。ps2_runtime 增量：Q1/Q2 32.7s、Q5 19.3s（含 eval/backend/config）；各 smoke 链接 3.3–15.6s。

## 11.7 改动文件清单（本轮，增量）

- Q1/Q2：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`、`src/lib/gs/glhw/gs_gl_config.cpp`、`src/lib/gs/glhw/gs_gl_hw_backend.cpp`。
- Q5：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`、`src/lib/gs/dx11/gs_dx11_eval.cpp`、`src/lib/gs/dx11/gs_dx11_config.cpp`、`src/lib/gs/dx11/gs_dx11_backend.cpp`；`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`。
- Q4：`dx11_work/03_impl/smoke/recomp_feedback_profiling_long.cpp`（仅观测/绑核，无引擎改动）。
- 未改：`MPEG.cpp`、反馈引擎算法、VU/EE 实现；无文件删除/移动。

## 11.8 未解决风险与下一步

1. GL：B1_B2 主机 VRAM/CLUT 失效与非零 FBP/UV 地址、B3 边缘 1LSB/局部同步、B6 通道与 RT 初始化/几何、B5_B8 负差整数舍入与 CPU 混合定点兜底——需按 `code_q1/q2` 剩余函数补丁结合真机/逐像素 dump 继续；当前 alpha 归一化与 `PS2X_GL_PRESENT_KEEP_ALPHA` 可作为隔离开关保留。
2. Q3：MPEG decoder feed 零拷贝池化与逐像素 A/B 自检未接线；`PS2X_MPEG_ZERO_COPY` 维持默认 0。
3. Q4：ms 级长尾在本机更像调度/等待，缺逐线程 CPU 时间与真机负载证据；暂不改 reserve/LRU 与默认开关。
4. Q5：C16 GPU 原生布局（`PS2X_DX11_SWIZZLE_C16=1`）仍为实验路径，需真机像素等价验证；默认关的 CPU 回退已闭环。

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kTestW = 256u;
constexpr uint32_t kTestH = 256u;

// 按 HEAD gs_types.h 13 字段顺序构造 GSVertex，彻底杜绝聚合初始化错位
GSVertex MakeVertex(float x,
                    float y,
                    double z,
                    uint8_t r,
                    uint8_t g,
                    uint8_t b,
                    uint8_t a,
                    float q = 1.0f,
                    float s = 0.0f,
                    float t = 0.0f,
                    uint16_t u = 0u,
                    uint16_t v = 0u,
                    uint8_t fog = 0u) noexcept
{
    GSVertex vert{};
    vert.x = x;
    vert.y = y;
    vert.z = z;
    vert.r = r;
    vert.g = g;
    vert.b = b;
    vert.a = a;
    vert.q = q;
    vert.s = s;
    vert.t = t;
    vert.u = u;
    vert.v = v;
    vert.fog = fog;
    return vert;
}

GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}

GSContext MakeBaseContext(uint32_t fbp,
                          uint32_t fbw,
                          uint8_t psm,
                          uint16_t maxW = static_cast<uint16_t>(kTestW),
                          uint16_t maxH = static_cast<uint16_t>(kTestH))
{
    GSContext ctx{};
    ctx.frame = GSFrameReg{fbp, fbw, psm, 0u};
    ctx.zbuf = GSZbufReg{0u, GS_PSM_Z24, true}; // zmask==true 表示深度写屏蔽（仓内极性）
    ctx.scissor = GSScissorReg{0u, static_cast<uint16_t>(maxW - 1u), 0u, static_cast<uint16_t>(maxH - 1u)};
    ctx.xyoffset = GSXYOffsetReg{0u, 0u};
    ctx.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=1(ALWAYS)
    ctx.alpha = 0ull;
    ctx.clamp = 0ull;
    return ctx;
}

// CPU 后端产出的是 640x512 宿主缓冲（result.width/height 仅为显示矩形），GL 收割为紧矩形；
// 两侧都按声明 width x height 的矩形逐行比对，CPU 行步长取宿主缓冲宽，避免把填充 padding 误判为像素差。
uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    constexpr uint32_t kHostW = 640u;
    const uint32_t w = std::min(a.width, b.width);
    const uint32_t h = std::min(a.height, b.height);
    const size_t strideA = a.pixels.size() > static_cast<size_t>(a.width) * a.height * 4u ? kHostW : a.width;
    const size_t strideB = b.pixels.size() > static_cast<size_t>(b.width) * b.height * 4u ? kHostW : b.width;
    if (w == 0u || h == 0u ||
        a.pixels.size() < static_cast<size_t>(h) * strideA * 4u ||
        b.pixels.size() < static_cast<size_t>(h) * strideB * 4u)
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] GEOM a=(%ux%u,px=%zu) b=(%ux%u,px=%zu) fbp=%u/%u\n",
                     a.width, a.height, a.pixels.size(), b.width, b.height, b.pixels.size(),
                     a.sourceFbp, b.sourceFbp);
        return 0xFFFFFFFFu;
    }
    uint32_t diff = 0u;
    bool printed = false;
    for (uint32_t y = 0u; y < h; ++y)
    {
        const uint8_t *rowA = a.pixels.data() + static_cast<size_t>(y) * strideA * 4u;
        const uint8_t *rowB = b.pixels.data() + static_cast<size_t>(y) * strideB * 4u;
        for (uint32_t x = 0u; x < w; ++x)
        {
            if (std::memcmp(rowA + x * 4u, rowB + x * 4u, 4u) != 0)
            {
                if (!printed)
                {
                    printed = true;
                    const uint8_t *pa = rowA + x * 4u;
                    const uint8_t *pb = rowB + x * 4u;
                    std::fprintf(stderr, "[selfcheck_b1_b8] FIRSTDIFF @(%u,%u) CPU=(%02X,%02X,%02X,%02X) GL=(%02X,%02X,%02X,%02X)\n",
                                 x, y, pa[0], pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
                }
                ++diff;
            }
        }
    }
    return diff;
}

// -----------------------------------------------------------------------------
// Case 1 (B1 + B2): 非零 FBP (fbp*32u) 回拷 + CT32 Swizzle 纹理 + T4/CSA=15 环绕与写后失效
// -----------------------------------------------------------------------------
bool Test_B1_B2_SwizzleTexClutAndNonZeroFbp()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: SKIP (GL HW inactive)\n");
        return true;
    }

    // 1) B1: 在 tbp0=64(块) 写入 16x16 非均匀棋盘格 CT32（走 WriteVram 保证 GSMem Swizzle 一致）
    const uint32_t texBp = 64u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t col = ((x ^ y) & 1u) ? 0xFF20E040u : 0xFFE04020u;
            cpu.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
            gl.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
        }
    }

    // 绘制到非零 fbp=32（页 32 = 块 1024）
    const uint32_t fbp = 32u;
    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    // GSTex0Reg 12 字段: tbp0, tbw, psm, tw, th, tcc, tfx(1=DECAL), cbp, cpsm, csm, csa, cld
    b.state.context.tex0 = GSTex0Reg{texBp, 1u, GS_PSM_CT32, 4u, 4u, 1u, 1u, 0u, 0u, 0u, 0u, 0u};
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = true;
    b.state.prim.fst = true;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;
    b.vertexCount = 2u;
    b.vertices[0] = MakeVertex(32.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    b.vertices[1] = MakeVertex(96.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);

    cpu.Submit(b);
    gl.Submit(b);

    // 改写纹理页 (0,0)，验证按页写序号失效后重采样不再命中旧缓存
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.Submit(b);
    gl.Submit(b);

    // 2) B2: 在 tbp0=96 写 16x16 T4 索引纹理 + cbp=128 写 16 项 CT32 CLUT，使用 csa=15 验证 256 环绕
    const uint32_t palTexBp = 96u;
    const uint32_t clutBp = 128u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (x + y) & 0x0Fu;
            cpu.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
            gl.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
        }
    }
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        const uint32_t col = 0x80000000u | ((i * 15u) << 16u) | ((255u - i * 12u) << 8u) | (i * 16u);
        cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
        gl.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
    }

    const GSTex0Reg palTex0{palTexBp, 1u, GS_PSM_T4, 4u, 4u, 1u, 1u, clutBp, GS_PSM_CT32, 0u, 15u, 1u};
    const GSTexClutReg texclut{1u, 0u, 0u};
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);

    GSPrimitiveBatch bp{};
    bp.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    bp.state.context.tex0 = palTex0;
    bp.state.texclut = texclut;
    bp.state.prim.type = GS_PRIM_SPRITE;
    bp.state.prim.tme = true;
    bp.state.prim.fst = true;
    bp.state.textureWidth = 16u;
    bp.state.textureHeight = 16u;
    bp.vertexCount = 2u;
    bp.vertices[0] = MakeVertex(128.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    bp.vertices[1] = MakeVertex(192.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);
    cpu.Submit(bp);
    gl.Submit(bp);

    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效
    cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    gl.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(bp);
    gl.Submit(bp);

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);

    // 同步核对 ReadVram 走非零 fbp*32u 回拷结果
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，前一次 GPU 像素不被覆盖
// -----------------------------------------------------------------------------
bool Test_B3_MixedRtPartialHostSync()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: SKIP (GL HW inactive)\n");
        return true;
    }

    auto makeTri = [](float x0, float y0, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_TRIANGLE;
        b.state.prim.iip = true;
        b.vertexCount = 3u;
        b.vertices[0] = MakeVertex(x0, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(x0 + 40.0f, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[2] = MakeVertex(x0 + 20.0f, y0 + 40.0f, 0.0, r, g, bl, 0x80u);
        return b;
    };

    // 1) GPU 在 (140,140) 画红三角
    const auto triRed = makeTri(140.0f, 140.0f, 255u, 40u, 40u);
    cpu.Submit(triRed);
    gl.Submit(triRed);
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const uint32_t redCenter = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const bool ok = (diff == 0u) && ((redCenter & 0xFFu) == 255u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u redPx=0x%08X -> %s\n",
                 diff, redCenter, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + 按实际 bbox 扩容 RT + 非零 xyoffset
// -----------------------------------------------------------------------------
bool Test_B6_FlatStrip4AndDynamicRtBbox()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: SKIP (GL HW inactive)\n");
        return true;
    }

    constexpr uint32_t kTallH = 384u;

    // 批 1：小高度 bbox [20,80]，Flat Strip 片 0 取 v2(红)，片 1 取 v3(绿)
    GSPrimitiveBatch strip{};
    strip.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    strip.state.prim.type = GS_PRIM_TRISTRIP;
    strip.state.prim.iip = false;
    strip.vertexCount = 4u;
    strip.vertices[0] = MakeVertex(20.0f, 20.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[1] = MakeVertex(20.0f, 80.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[2] = MakeVertex(80.0f, 20.0f, 0.0, 255u, 0u, 0u, 0x80u);
    strip.vertices[3] = MakeVertex(80.0f, 80.0f, 0.0, 0u, 255u, 0u, 0x80u);
    cpu.Submit(strip);
    gl.Submit(strip);
    gl.Flush();

    // 批 2：高 bbox [300,360] 触发 RT 高度扩容重建 + 非零 xyoffset(16px, 16px)
    GSPrimitiveBatch tall{};
    tall.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    tall.state.context.xyoffset = GSXYOffsetReg{16u * 16u, 16u * 16u};
    tall.state.prim.type = GS_PRIM_SPRITE;
    tall.vertexCount = 2u;
    tall.vertices[0] = MakeVertex(48.0f, 316.0f, 0.0, 255u, 200u, 40u, 0x80u);
    tall.vertices[1] = MakeVertex(112.0f, 376.0f, 0.0, 255u, 200u, 40u, 0x80u);
    cpu.Submit(tall);
    gl.Submit(tall);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTallH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n", diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 4 (B5 + B8): StateTracker BlendColor 顺序 + FIX>128 回退 + 双源 Alpha 保真
// -----------------------------------------------------------------------------
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDualSourceBlend = true;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: SKIP (GL HW inactive)\n");
        return true;
    }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u);
    bg.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u);

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = MakeVertex(10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u);
    fixBlend.vertices[1] = MakeVertex(60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u);

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 而非翻倍为 0x7F/0x80
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = MakeVertex(70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u);
    srcAlpha.vertices[1] = MakeVertex(120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u);

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) && (diag.cpuFallbackPrims >= 1u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu, static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 5 (B7): 双 PBO 跨 FBP 切换 + 中间穿插 Path B 无错帧无 fence 泄漏
// -----------------------------------------------------------------------------
bool Test_B7_PboFbpSwitchAndPathBInterleave()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.pboNonBlocking = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: SKIP (GL HW inactive)\n");
        return true;
    }

    auto drawSolid = [&](uint32_t fbp, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_SPRITE;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, r, g, bl, 0x80u);
        cpu.Submit(b);
        gl.Submit(b);
    };

    // 帧 1: fbp=0 红 -> 帧 2: fbp=16 绿 -> 帧 3: WriteVram 触发 Path B -> 帧 4: fbp=0 蓝
    drawSolid(0u, 255u, 0u, 0u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(16u, 0u, 255u, 0u);
    const PresentationFrame f2 = gl.Present(MakePresentReq(16u, 4u, GS_PSM_CT32, kTestW, kTestH));

    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(0u, 0u, 0u, 255u);
    const PresentationFrame f4 = gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    const bool ok = (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: f2_fbp=%u f4_fbp=%u hwActive=%d -> %s\n",
                 f2.sourceFbp, f4.sourceFbp, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4): RuntimeLoss 故障注入零 UAF + 粘性回退（HEAD 实跑已 PASS，保留回归）
// -----------------------------------------------------------------------------
bool Test_B4_RuntimeLossNoUaf()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.failTest = GSGlFailTest::RuntimeLoss;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);

    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.vertexCount = 3u;
    b.vertices[0] = MakeVertex(40.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[1] = MakeVertex(100.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[2] = MakeVertex(70.0f, 100.0f, 0.0, 200u, 100u, 50u, 0x80u);

    for (int i = 0; i < 6; ++i)
    {
        cpu.Submit(b);
        gl.Submit(b);
        (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    }
    const bool ok = gl.IsDeviceLost() && !gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B4_RuntimeLossNoUaf: deviceLost=%d hwActive=%d -> %s\n",
                 gl.IsDeviceLost() ? 1 : 0, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}
} // namespace

int RunGSGlSelfCheckB1ToB8()
{
    bool allPass = true;
    allPass &= Test_B1_B2_SwizzleTexClutAndNonZeroFbp();
    allPass &= Test_B3_MixedRtPartialHostSync();
    allPass &= Test_B6_FlatStrip4AndDynamicRtBbox();
    allPass &= Test_B5_B8_BlendColorAndAlphaPreservation();
    allPass &= Test_B7_PboFbpSwitchAndPathBInterleave();
    allPass &= Test_B4_RuntimeLossNoUaf();
    std::fprintf(stderr, "[selfcheck_b1_b8] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp -----
#include "gs_gl_vram.h"

#include <algorithm>
#include <cstring>
#include "runtime/gs/ps2_gs_memory.h"

namespace
{
constexpr GSGlEnum kGlRed = 0x1903u;
constexpr GSGlEnum kGlR8 = 0x8229u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
constexpr GSGlEnum kGlTextureWrapS = 0x2802u;
constexpr GSGlEnum kGlTextureWrapT = 0x2803u;
constexpr GSGlInt kGlNearest = 0x2600;
constexpr GSGlInt kGlLinear = 0x2601;
constexpr GSGlInt kGlClampToEdge = 0x812F;
constexpr GSGlEnum kGlUnpackAlignment = 0x0CF5u;
constexpr GSGlEnum kGlPackAlignment = 0x0D05u;
constexpr GSGlEnum kGlWriteOnly = 0x88B9u;
constexpr GSGlEnum kGlTexture1 = 0x84C1u;
constexpr GSGlEnum kGlTexture2 = 0x84C2u;
constexpr GSGlUint64 kSyncWaitTimeoutNs = 500000000ull; // 500ms 防永久挂死上限

bool IsPalettedPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

uint32_t ClampedTexDim(uint8_t shift) noexcept
{
    const uint32_t s = std::min<uint32_t>(shift, 10u);
    return 1u << s;
}

uint32_t AlignUp(uint32_t v, uint32_t align) noexcept
{
    return (v + align - 1u) & ~(align - 1u);
}

// 16-bit PS2 RGBA5551 -> RGBA8888（依据 GSTexaReg ta0/ta1/aem 计算 Alpha）
void ExpandCt16ToRgba8(uint16_t raw, const GSTexaReg &texa, uint8_t out[4]) noexcept
{
    const uint8_t r = static_cast<uint8_t>((raw & 0x1Fu) << 3u);
    const uint8_t g = static_cast<uint8_t>(((raw >> 5u) & 0x1Fu) << 3u);
    const uint8_t b = static_cast<uint8_t>(((raw >> 10u) & 0x1Fu) << 3u);
    const bool aBit = ((raw >> 15u) & 0x1u) != 0u;

    uint8_t a = aBit ? texa.ta1 : texa.ta0;
    if (texa.aem && r == 0u && g == 0u && b == 0u)
    {
        a = 0u;
    }

    out[0] = r;
    out[1] = g;
    out[2] = b;
    out[3] = a;
}

uint16_t PackRgba8ToCt16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    const uint16_t r5 = static_cast<uint16_t>((r >> 3u) & 0x1Fu);
    const uint16_t g5 = static_cast<uint16_t>((g >> 3u) & 0x1Fu);
    const uint16_t b5 = static_cast<uint16_t>((b >> 3u) & 0x1Fu);
    const uint16_t a1 = (a >= 0x80u) ? 1u : 0u;
    return static_cast<uint16_t>(r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u));
}

// 基础块线性字节偏移（注意：完整 PS2 块内列/像素 swizzle LUT 需与仓库 GSCpuBackend 逐位核对，见风险节）
uint32_t LinearWordAddr32(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearWordAddr16(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearByteAddr8(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    return (baseBytes + y * stridePx + x) & (kGsVramSizeBytes - 1u);
}
} // namespace

GSGlVram::~GSGlVram()
{
    Shutdown();
}

bool GSGlVram::Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize)
{
    Shutdown();

    if (!device.IsReady() || hostVram == nullptr || vramSize < kGsVramSizeBytes)
    {
        return false;
    }

    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = kGsVramSizeBytes;
    enablePboReadback_ = config.enablePboReadback;
    enableFullRtHostSync_ = config.enableFullRtHostSync;

    // 写回路径分级：ImageStore 仅在显式请求 Image43 且设备支持 GL 4.2+ imageLoadStore 时启用
    if (config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
    {
        writeMode_ = GSGlWriteMode::ImageStore;
    }
    else
    {
        writeMode_ = GSGlWriteMode::FboBlit;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 1) 创建 4 MiB VRAM GL_TEXTURE_BUFFER（GL_R32UI）
    gl.GenBuffers(1, &vramBuf_);
    gl.GenTextures(1, &vramTbo_);
    if (vramBuf_ == 0u || vramTbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);
    gl.BufferData(gs_gl_const::kTextureBuffer, static_cast<GSGlSizeiptr>(vramSize_), hostVram_, gs_gl_const::kDynamicDraw);
    gl.BindTexture(gs_gl_const::kTextureBuffer, vramTbo_);
    gl.TexBuffer(gs_gl_const::kTextureBuffer, gs_gl_const::kR32Ui, vramBuf_);
    gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);

    // 2) 创建 256x1 RGBA8 CLUT 纹理槽
    gl.GenTextures(1, &clutTex_);
    if (clutTex_ == 0u)
    {
        Shutdown();
        return false;
    }
    clutShadow_.fill(0u);
    gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  256, 1, 0, gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    // 3) 创建同步 staging PBO 与双 PBO 异步 Present 槽
    gl.GenBuffers(1, &stagingReadbackPbo_);
    for (PresentPboSlot &slot : presentPbos_)
    {
        gl.GenBuffers(1, &slot.pbo);
        slot.capacityBytes = 0u;
        slot.width = 0u;
        slot.height = 0u;
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    clutDirty_ = true;
    clutEpoch_ = 1u;
    hostWriteEpoch_ = 1u;
    pageWriteEpoch_.fill(1u);
    texFlushEpoch_ = 0u;
    presentWriteSlot_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlVram::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            UnbindTextureAndImageSlots();

            for (auto &kv : rtCache_)
            {
                DestroyRenderTarget(kv.second);
            }
            for (auto &kv : directTexCache_)
            {
                if (kv.second.tex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.tex);
                }
            }
            for (auto &kv : paletteTexCache_)
            {
                if (kv.second.indexTex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.indexTex);
                }
            }
            for (PresentPboSlot &slot : presentPbos_)
            {
                if (slot.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(slot.fence);
                    slot.fence = nullptr;
                }
                if (slot.pbo != 0u)
                {
                    gl.DeleteBuffers(1, &slot.pbo);
                    slot.pbo = 0u;
                }
                slot.inFlight = false;
                slot.capacityBytes = 0u;
            }
            if (stagingReadbackPbo_ != 0u)
            {
                gl.DeleteBuffers(1, &stagingReadbackPbo_);
                stagingReadbackPbo_ = 0u;
            }
            if (clutTex_ != 0u)
            {
                gl.DeleteTextures(1, &clutTex_);
                clutTex_ = 0u;
            }
            if (vramTbo_ != 0u)
            {
                gl.DeleteTextures(1, &vramTbo_);
                vramTbo_ = 0u;
            }
            if (vramBuf_ != 0u)
            {
                gl.DeleteBuffers(1, &vramBuf_);
                vramBuf_ = 0u;
            }
        }
    }

    rtCache_.clear();
    directTexCache_.clear();
    paletteTexCache_.clear();
    hostNewer_.Clear();
    gpuNewer_.Clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    stagingReadbackCapacity_ = 0u;
}

void GSGlVram::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();

    for (auto &kv : rtCache_)
    {
        DestroyRenderTarget(kv.second);
    }
    rtCache_.clear();

    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
    texFlushEpoch_ = hostWriteEpoch_;
    ++clutEpoch_;
    clutDirty_ = true;
    presentWriteSlot_ = 0u;
}

void GSGlVram::StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept
{
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            pageWriteEpoch_[p] = epoch;
            bits &= (bits - 1ull);
        }
    }
}

uint64_t GSGlVram::MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept
{
    uint64_t maxEp = texFlushEpoch_;
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            if (pageWriteEpoch_[p] > maxEp)
            {
                maxEp = pageWriteEpoch_[p];
            }
            bits &= (bits - 1ull);
        }
    }
    return maxEp;
}

void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    StampPageWriteEpochs(pages, hostWriteEpoch_); // 独立记录每页写序号，不受 hostNewer_ 清理影响
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (x1 <= x0 || y1 <= y0)
    {
        return;
    }
    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    const GSGlPageSet rectPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm, cx0, cy0, cx1, cy1);
    if (!rt.rtDirtyPages.Any())
    {
        rt.dirtyMinX = cx0;
        rt.dirtyMinY = cy0;
        rt.dirtyMaxX = cx1;
        rt.dirtyMaxY = cy1;
    }
    else
    {
        rt.dirtyMinX = std::min(rt.dirtyMinX, cx0);
        rt.dirtyMinY = std::min(rt.dirtyMinY, cy0);
        rt.dirtyMaxX = std::max(rt.dirtyMaxX, cx1);
        rt.dirtyMaxY = std::max(rt.dirtyMaxY, cy1);
    }

    rt.rtDirtyPages.UnionWith(rectPages);
    gpuNewer_.UnionWith(rectPages);
    hostNewer_.Subtract(rectPages);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 epoch，强迫下次纹理采样重新检查 RT 写后读与直接/调色板缓存有效性
    ++hostWriteEpoch_;
    texFlushEpoch_ = hostWriteEpoch_;
}

void GSGlVram::UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256)
{
    (void)texclut;
    activeClutSlot_ = tex0.csa;
    if (rgba256 != nullptr)
    {
        std::memcpy(clutShadow_.data(), rgba256, clutShadow_.size() * sizeof(uint32_t));
    }
    clutDirty_ = true;
    ++clutEpoch_;
}

GSGlRenderTarget *GSGlVram::AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return nullptr;
    }

    const uint32_t rtWidth = std::max(64u, std::max(1u, frame.fbw) * 64u);
    const uint32_t rtHeight = std::clamp(AlignUp(std::max(32u, minHeight), 32u), 32u, 1024u);
    const GSGlRtKey key{frame.fbp, std::max(1u, frame.fbw), frame.psm};

    auto it = rtCache_.find(key);
    if (it != rtCache_.end())
    {
        GSGlRenderTarget &existing = it->second;
        existing.lastUsedTick = ++useTick_;
        if (existing.height >= rtHeight)
        {
            return &existing;
        }
        // 高度扩容前先将已有脏页同步回 host，避免丢失内容
        ResolveRenderTargetToHost(existing);
        DestroyRenderTarget(existing);
        rtCache_.erase(it);
    }

    EvictOldestRenderTargetIfNeeded();

    const GSGlProcs &gl = device_->Procs();
    GSGlRenderTarget rt{};
    rt.key = key;
    rt.width = rtWidth;
    rt.height = rtHeight;
    rt.lastUsedTick = ++useTick_;

    gl.GenFramebuffers(1, &rt.fbo);
    gl.GenTextures(1, &rt.colorTex);
    if (rt.fbo == 0u || rt.colorTex == 0u)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, gs_gl_const::kColorAttachment0,
                            gs_gl_const::kTexture2D, rt.colorTex, 0);
    const GSGlEnum status = gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);

    if (status != gs_gl_const::kFramebufferComplete)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    auto [insertedIt, ok] = rtCache_.emplace(key, rt);
    return ok ? &insertedIt->second : nullptr;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 ZBP：直接重新 FramebufferTexture2D，零新分配
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u &&
            slot.width == rt.width && slot.height == rt.height)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 空闲槽分配新深度纹理
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度纹理：复用最久未用槽并累加复用计数（对照 R2-17）
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    const bool sizeMismatch = (slot.depthTex != 0u) &&
                              (slot.width != rt.width || slot.height != rt.height);
    if (sizeMismatch)
    {
        // 复用槽尺寸与当前 RT 不符：先删除旧深度纹理，重建后避免旧尺寸深度残留
        gl.DeleteTextures(1, &slot.depthTex);
        slot.depthTex = 0u;
    }
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
        slot.width = rt.width;
        slot.height = rt.height;
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    // 禁止同一资源同时绑 SRV 与 UAV/RTV：先解绑纹理与 image 槽
    UnbindTextureAndImageSlots();

    SyncHostDirtyToRenderTarget(rt);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    if (optionalZbuf != nullptr)
    {
        if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
        {
            return false;
        }
    }
    else if (rt.activeDepthSlot != 0xFFFFFFFFu)
    {
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
        rt.activeDepthSlot = 0xFFFFFFFFu;
    }

    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::ResolveAndBindTexture(const GSTex0Reg &tex0,
                                     const GSTexaReg &texa,
                                     bool linearFilter,
                                     const GSGlRenderTarget *currentlyBoundDrawRt,
                                     GSGlResolvedTexture &outResolved)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t texW = ClampedTexDim(tex0.tw);
    const uint32_t texH = ClampedTexDim(tex0.th);
    const GSGlPageSet texPages = ComputeGsPagesForRect(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw),
                                                       tex0.psm, 0u, 0u, texW, texH);

    outResolved = GSGlResolvedTexture{};
    outResolved.clutEpoch = clutEpoch_;
    outResolved.clutSlot = activeClutSlot_;
    outResolved.width = texW;
    outResolved.height = texH;

    // 路径 3 & 4：检查是否命中活跃 RT 的脏页（同格式为渲染目标采样，跨格式为重解释）
    GSGlRenderTarget *overlappingRt = nullptr;
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(texPages))
        {
            overlappingRt = &kv.second;
            break;
        }
    }

    if (overlappingRt != nullptr)
    {
        const bool exactRtMatch = (tex0.tbp0 == overlappingRt->key.fbp * 32u) &&
                                  (tex0.psm == overlappingRt->key.psm) &&
                                  (std::max<uint32_t>(1u, tex0.tbw) == overlappingRt->key.fbw);
        if (exactRtMatch)
        {
            // B3：先把 host 脏页同步回 RT 纹理，避免自采时读到未回写的旧像素
            SyncHostDirtyToRenderTarget(*overlappingRt);
            // 路径 3：直接采样 RT 纹理；若正在写入同一 RT，有 TextureBarrier 则插屏障，否则 blit 到隔离副本
            GSGlUint sampleTex = overlappingRt->colorTex;
            if (overlappingRt == currentlyBoundDrawRt)
            {
                if (device_->Caps().hasTextureBarrier && gl.TextureBarrier != nullptr)
                {
                    gl.TextureBarrier();
                    outResolved.needsTextureBarrier = true;
                }
                else
                {
                    if (overlappingRt->selfSampleCopyTex == 0u)
                    {
                        gl.GenTextures(1, &overlappingRt->selfSampleCopyTex);
                        gl.BindTexture(gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
                        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                                      static_cast<GSGlSizei>(overlappingRt->width),
                                      static_cast<GSGlSizei>(overlappingRt->height), 0,
                                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
                    }
                    GSGlUint copyFbo = 0u;
                    gl.GenFramebuffers(1, &copyFbo);
                    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, overlappingRt->fbo);
                    gl.BindFramebuffer(gs_gl_const::kDrawFramebuffer, copyFbo);
                    gl.FramebufferTexture2D(gs_gl_const::kDrawFramebuffer, gs_gl_const::kColorAttachment0,
                                            gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex, 0);
                    gl.BlitFramebuffer(0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       gs_gl_const::kColorBufferBit, kGlNearest);
                    gl.BindFramebuffer(gs_gl_const::kFramebuffer, currentlyBoundDrawRt->fbo);
                    gl.DeleteFramebuffers(1, &copyFbo);
                    sampleTex = overlappingRt->selfSampleCopyTex;
                }
            }

            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, sampleTex);
            const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);

            outResolved.pathKind = GSGlTexPathKind::RenderTargetSample;
            outResolved.unit0Tex = sampleTex;
            ++stats_.rtSampleBinds;
            return true;
        }

        // 路径 4：重解释（地址映射 + 位重组）——先经 fence 将重叠 RT 脏页 resolve 回 hostVram_
        ResolveRenderTargetToHost(*overlappingRt);
        ++stats_.reinterpretResolves;
        outResolved.pathKind = GSGlTexPathKind::Reinterpret;
    }

    // 路径 2：调色板纹理（索引存 R8，CLUT 存 256x1 RGBA8 挂 t1；CLUT 变化不重解码 R8）
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
        const bool needUpload = (entry.indexTex == 0u) || (entry.uploadedEpoch < requiredEpoch);
        if (entry.indexTex == 0u)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
        }

        if (needUpload)
        {
            DecodePalettedRectToR8(tex0, texW, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = requiredEpoch;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else
        {
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
        }

        // 同步 CLUT 纹理槽到 t1
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1：直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
    const bool needUpload = (entry.tex == 0u) || (entry.uploadedEpoch < requiredEpoch);
    if (entry.tex == 0u)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (needUpload)
    {
        DecodeDirectRectToRgba8(tex0, texa, texW, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = requiredEpoch;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlPageSet toUpload = hostNewer_.Intersection(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    // 按连续脏页区间合并上传，避免空转 512 页
    uint32_t page = 0u;
    while (page < kGsTotalPages)
    {
        if (!toUpload.Test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kGsTotalPages && toUpload.Test(page))
        {
            ++page;
        }
        const uint32_t byteOffset = runStart * kGsPageSizeBytes;
        const uint32_t byteCount = (page - runStart) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteCount),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteCount;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
    hostNewer_.Subtract(toUpload);
}

bool GSGlVram::BindVramForImageStore(GSGlUint imageUnit)
{
    if (device_ == nullptr || !device_->IsReady() || writeMode_ != GSGlWriteMode::ImageStore)
    {
        return false;
    }
    const GSGlProcs &gl = device_->Procs();
    if (gl.BindImageTexture == nullptr || gl.MemoryBarrier == nullptr)
    {
        return false;
    }
    // 严禁同时作为只读 TBO 采样器与可写 image 绑定
    UnbindTextureAndImageSlots();
    gl.BindImageTexture(imageUnit, vramTbo_, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
    vramImageBoundWrite_ = true;
    return true;
}

void GSGlVram::UnbindTextureAndImageSlots() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (vramImageBoundWrite_ && gl.BindImageTexture != nullptr)
    {
        gl.BindImageTexture(0u, 0u, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
        if (gl.MemoryBarrier != nullptr)
        {
            gl.MemoryBarrier(gs_gl_const::kShaderImageAccessBarrierBit | gs_gl_const::kTextureFetchBarrierBit);
        }
        vramImageBoundWrite_ = false;
    }
    if (vramTboBoundRead_)
    {
        gl.ActiveTexture(kGlTexture2);
        gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
        vramTboBoundRead_ = false;
    }
    gl.ActiveTexture(kGlTexture1);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
}

void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    if (slot.capacityBytes < neededBytes)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.sourceFbp = rt.key.fbp;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

void GSGlVram::DiscardPendingPresentReadbacks() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        for (PresentPboSlot &slot : presentPbos_)
        {
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.sourceFbp = 0xFFFFFFFFu;
        }
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr && gl.DeleteSync != nullptr)
        {
            gl.DeleteSync(slot.fence);
        }
        slot.fence = nullptr;
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
        slot.sourceFbp = 0xFFFFFFFFu;
    }
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // round6 R6-2：按阻塞/非阻塞分流收割双 PBO 槽。
    // 提交侧：写入 presentWriteSlot_ 后翻转 -> presentWriteSlot_ 是上一帧旧槽（流水 1 帧后最可能就绪），
    //         presentWriteSlot_^1u 是本帧刚提交槽（GPU 尚未完成）。
    // 收割单个槽：非阻塞探 fence；就绪则映射拷贝并清 fence/inFlight。
    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7 + G3：跨源（fbp 已切换）的旧帧读回槽立即销毁 fence 并清槽，防止 fence 泄漏与后续回灌
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }
        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞：收割本帧刚提交槽 ^1u；旧槽若仍在途，释放 fence 清零防泄漏。
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞：先收割上一帧旧槽（已完成读回优先回收）；旧槽为空再非阻塞探本帧新槽。
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages);
}

bool GSGlVram::HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return hostNewer_.Intersects(pages);
}

void GSGlVram::SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt)
{
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    const GSGlPageSet dirty = hostNewer_.Intersection(rtPages);
    if (!dirty.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);

    // 排障开关：仅在显式开启且 RT 无 GPU 脏页时允许整张 RT 上传，避免覆盖前一次 GPU 像素
    if (enableFullRtHostSync_ && !rt.rtDirtyPages.Any())
    {
        DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
        gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                         static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                         gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else
    {
        // B3：仅按命中的 8KB 页子矩形上传，严格保护同 RT 上其他页的 GPU 绘制像素
        const GSGlPageGeom geom = GetGsPageGeom(rt.key.psm);
        const uint32_t stridePx = std::max(1u, rt.key.fbw) * 64u;
        const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);
        const uint32_t basePage = rt.key.fbp & (kGsTotalPages - 1u);
        const uint32_t numPx = (rt.width + geom.pageWidthPx - 1u) / geom.pageWidthPx;
        const uint32_t numPy = (rt.height + geom.pageHeightPx - 1u) / geom.pageHeightPx;

        for (uint32_t py = 0u; py < numPy; ++py)
        {
            const uint32_t y0 = py * geom.pageHeightPx;
            const uint32_t y1 = std::min(rt.height, y0 + geom.pageHeightPx);
            const uint32_t rowBase = basePage + py * pagesPerRow;
            for (uint32_t px = 0u; px < numPx; ++px)
            {
                const uint32_t pageIdx = (rowBase + px) & (kGsTotalPages - 1u);
                if (!dirty.Test(pageIdx))
                {
                    continue;
                }
                const uint32_t x0 = px * geom.pageWidthPx;
                const uint32_t x1 = std::min(rt.width, x0 + geom.pageWidthPx);
                const uint32_t pw = x1 - x0;
                const uint32_t ph = y1 - y0;
                DecodeHostVramRectToRgba8(rt, x0, y0, pw, ph, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0,
                                 static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                                 static_cast<GSGlSizei>(pw), static_cast<GSGlSizei>(ph),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
        }
    }

    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
}

void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages;
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        // G1：RT→host 写回后，host 页已被 GPU 像素覆盖；标 hostNewer_，强制后续纹理采样按最新 host
        // 内容重新上传，避免旧缓存 GPU 纹理倒灌；gpuNewer_ 已在下方剔除这些页。
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                                x0, y0, x0 + w, y0 + h);
        hostNewer_.UnionWith(writtenPages);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuNewer_.Subtract(rt.rtDirtyPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
    StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
}

void GSGlVram::DestroyRenderTarget(GSGlRenderTarget &rt) noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (rt.lastWriteFence != nullptr && gl.DeleteSync != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.depthTex != 0u)
        {
            gl.DeleteTextures(1, &slot.depthTex);
            slot.depthTex = 0u;
        }
        slot.valid = false;
    }
    if (rt.selfSampleCopyTex != 0u)
    {
        gl.DeleteTextures(1, &rt.selfSampleCopyTex);
        rt.selfSampleCopyTex = 0u;
    }
    if (rt.colorTex != 0u)
    {
        gl.DeleteTextures(1, &rt.colorTex);
        rt.colorTex = 0u;
    }
    if (rt.fbo != 0u)
    {
        gl.DeleteFramebuffers(1, &rt.fbo);
        rt.fbo = 0u;
    }
}

void GSGlVram::EvictOldestRenderTargetIfNeeded()
{
    if (rtCache_.size() < kMaxCachedRts)
    {
        return;
    }
    auto oldestIt = rtCache_.begin();
    for (auto it = rtCache_.begin(); it != rtCache_.end(); ++it)
    {
        if (it->second.lastUsedTick < oldestIt->second.lastUsedTick)
        {
            oldestIt = it;
        }
    }
    ResolveRenderTargetToHost(oldestIt->second);
    DestroyRenderTarget(oldestIt->second);
    rtCache_.erase(oldestIt);
}

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 统一走 GSMem 块内 swizzle 解码，tbp0 单位为 256B 块，与 GSCpuBackend 完全同口径
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            switch (tex0.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}

void GSGlVram::DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t height,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * height);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 调色板索引全部走 GSMem swizzle 读取，避免 T8/T4/T8H/T4HL/T4HH 与 CPU 错位
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            switch (tex0.psm)
            {
            case GS_PSM_T8:
                idx = static_cast<uint8_t>(ReadP8(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4:
                idx = static_cast<uint8_t>(ReadP4(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T8H:
                idx = static_cast<uint8_t>(ReadP8H(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4HL:
                idx = static_cast<uint8_t>(ReadP4HL(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T4HH:
                idx = static_cast<uint8_t>(ReadP4HH(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            default:
                idx = 0u;
                break;
            }
            outIndices[static_cast<size_t>(y) * width + x] = idx;
        }
    }
}

void GSGlVram::EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         const uint8_t *rgbaPixels)
{
    // B1：rt.key.fbp 为页号（8KB），GSMem 接受块号（256B），必须乘 32u 对齐非零 FBP
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            const uint32_t r = src[0];
            const uint32_t g = src[1];
            const uint32_t b = src[2];
            const uint32_t a = src[3];
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
                WriteCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u) | (a << 24u));
                break;
            case GS_PSM_CT24:
                WriteCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u));
                break;
            case GS_PSM_CT16:
                WriteCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                          static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            case GS_PSM_CT16S:
                WriteCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                           PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                            static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            default:
                break;
            }
        }
    }
}

void GSGlVram::DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(w) * h * 4u);
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u; // B1：页号转块号
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = 0x80u;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
    // 记录深度纹理实际尺寸：复用/扩容后尺寸变化时必须重建纹理，避免旧深度残留到新 RT 尺寸
    uint32_t width = 0u;
    uint32_t height = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t sourceFbp,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels,
                                   bool *outCrossSourceDiscarded = nullptr);

    // 切换至 Path A / Path B 时销毁全部在途 PBO fence，防止跨路径 fence 泄漏与旧槽回灌
    void DiscardPendingPresentReadbacks() noexcept;

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
        // 记录本槽读回的源帧 fbp；跨源（fbp 变化）收割时拒绝复用旧帧像素
        uint32_t sourceFbp = 0xFFFFFFFFu;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    // B2：按页写序号独立簿记，不受 hostNewer_ 被 SyncHostDirty 清空的影响
    void StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept;
    uint64_t MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept;

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;
    // B2：每页写序号 + TEXFLUSH 全局序号（与 hostNewer_ 解耦）
    std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
    uint64_t texFlushEpoch_ = 0u;
    // B3：排障开关，默认走逐页局部上传，不整张覆盖 RT
    bool enableFullRtHostSync_ = false;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_shaders.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_capture_hook.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

// -----------------------------------------------------------------------------
// 内部 CLUT 缓存与运行期辅助状态（gs_gl_hw_backend.h 中前向声明的 GSGlClutCache 完整定义）
// -----------------------------------------------------------------------------
struct GSGlClutCache
{
    std::array<uint32_t, 256u> rgba256{};
    GSTransferCommand activeTransfer{};
    GSGlPageSet activeTransferDstPages{};
    bool transferActive = false;
    GSGlStateTracker stateTracker{};
    bool runtimeLossTriggered = false;

    void Reset() noexcept
    {
        rgba256.fill(0u);
        activeTransfer = GSTransferCommand{};
        activeTransferDstPages.Clear();
        transferActive = false;
        stateTracker.InvalidateAll();
        runtimeLossTriggered = false;
    }

    // 直接从 hostVram_ 解码 256 项 RGBA8 CLUT（不假设 GSCpuBackend 暴露私有 m_clut）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        const uint32_t entryCount = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH)
                                        ? 16u
                                        : 256u;
        const uint32_t baseBytes = (tex0.cbp * 256u) & (kGsVramSizeBytes - 1u);
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        const uint32_t stridePx = std::max<uint32_t>(1u, texclut.cbw) * 64u;

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: 16x16（T8）或 8x2（T4）布局
                x = (entryCount == 16u) ? (i & 7u) : (i & 15u);
                y = (entryCount == 16u) ? (i >> 3u) : (i >> 4u);
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                const uint32_t off = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
                uint32_t val = 0u;
                std::memcpy(&val, hostVram + off, 4u);
                rgba256[dstIdx] = val;
            }
            else
            {
                // CT16 / CT16S
                const uint32_t off = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram + off, 2u);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
};

namespace
{
GSGlPageSet ComputeFallbackTargetPages(const GSPrimitiveBatch &batch) noexcept
{
    const GSContext &ctx = batch.state.context;
    const uint32_t x0 = ctx.scissor.x0;
    const uint32_t y0 = ctx.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(ctx.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(ctx.scissor.y1) + 1u;
    return ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                 std::max(1u, ctx.frame.fbw),
                                 ctx.frame.psm,
                                 x0,
                                 y0,
                                 x1,
                                 y1);
}

GSGlPageSet ComputeClutSourcePages(const GSTex0Reg &tex0) noexcept
{
    GSGlPageSet pages;
    const uint32_t basePage = (tex0.cbp >> 5u) & (kGsTotalPages - 1u);
    pages.Set(basePage);
    if (tex0.csm != 0u)
    {
        pages.Set((basePage + 1u) & (kGsTotalPages - 1u));
    }
    return pages;
}

float ComputeZScaleForPsm(uint8_t zpsm) noexcept
{
    switch (zpsm)
    {
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 1.0f / 65535.0f;
    case GS_PSM_Z24:
        return 1.0f / 16777215.0f;
    case GS_PSM_Z32:
    default:
        return 1.0f / 4294967295.0f;
    }
}
} // namespace

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
GSGlHwBackend::GSGlHwBackend()
    : GSGlHwBackend(LoadGSGlConfigFromEnv())
{
}

GSGlHwBackend::GSGlHwBackend(const GSGlConfig &config)
    : cpu_(std::make_unique<GSCpuBackend>()),
      cfg_(config)
{
}

GSGlHwBackend::~GSGlHwBackend()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 销毁顺序：先标记停止硬件并排空队列，再按反向依赖依次释放 GL 子系统，绝不在持锁时 join 外部线程
    glReady_ = false;
    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
    pending_.reset();
}

// -----------------------------------------------------------------------------
// 1. Initialize
// -----------------------------------------------------------------------------
void GSGlHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    hostVram_ = vram;
    vramSize_ = vramSize;
    glReady_ = false;
    deviceLost_ = false;
    activeGlVersionPacked_ = 0u;
    activePathMode_ = GSGlPathMode::CpuFallback;
    texCacheEpoch_ = 1u;
    vramWriteEpoch_ = 1u;
    presentFrameCounter_ = 0u;
    diag_ = GSGlDiagnosticsSnapshot{};

    if (!cpu_)
    {
        cpu_ = std::make_unique<GSCpuBackend>();
    }
    cpu_->Initialize(vram, vramSize);

    // 清理可能存在的旧 GL 子系统实例，不留半初始化对象
    if (shaders_) { shaders_->Shutdown(); shaders_.reset(); }
    if (ring_) { ring_->Shutdown(); ring_.reset(); }
    if (vram_) { vram_->Shutdown(); vram_.reset(); }
    if (ctx_) { ctx_->Shutdown(); ctx_.reset(); }
    clut_.reset();
    pending_.reset();

    if (hostVram_ == nullptr || vramSize_ < kGsVramSizeBytes)
    {
        OnDeviceLostLocked("invalid host VRAM buffer");
        return;
    }

    ctx_ = std::make_unique<GSGlDevice>();
    if (!ctx_->Initialize(cfg_))
    {
        OnDeviceLostLocked("GSGlDevice::Initialize failed");
        return;
    }

    vram_ = std::make_unique<GSGlVram>();
    if (!vram_->Initialize(*ctx_, cfg_, hostVram_, vramSize_))
    {
        OnDeviceLostLocked("GSGlVram::Initialize failed");
        return;
    }

    ring_ = std::make_unique<GSGlRingBuffer>();
    if (!ring_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlRingBuffer::Initialize failed");
        return;
    }

    shaders_ = std::make_unique<GSGlShaders>();
    if (!shaders_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlShaders::Initialize failed");
        return;
    }

    clut_ = std::make_unique<GSGlClutCache>();
    clut_->Reset();

    pending_ = std::make_unique<GSGlBatchQueue>();
    pending_->maxVertices = cfg_.maxBatchVertices;
    pending_->vertices.reserve(std::min<uint32_t>(cfg_.maxBatchVertices, 4096u));

    glReady_ = true;
    deviceLost_ = false;
    activeGlVersionPacked_ = ctx_->Caps().PackedVersion();
    activePathMode_ = (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore && shaders_->HasImageStoreProgram())
                          ? GSGlPathMode::Image43
                          : GSGlPathMode::Fbo33;
}

// -----------------------------------------------------------------------------
// 2. Reset
// -----------------------------------------------------------------------------
void GSGlHwBackend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        pending_->ResetQueue();
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->Reset();
            ring_->Reset();
            shaders_->InvalidateUniformCache();
            clut_->Reset();
        }
        else
        {
            OnDeviceLostLocked("Reset MakeCurrent failed");
        }
    }

    // 粘性 deviceLost_ 不因 Reset() 复活；始终同步重置 CPU 回退后端
    ++texCacheEpoch_;
    ++vramWriteEpoch_;
    presentFrameCounter_ = 0u;
    cpu_->Reset();
}

// -----------------------------------------------------------------------------
// 3. Submit
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 回退委托规则：未就绪或设备已粘性丢失 -> 直接透传 cpu_
    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        // 不支持的图元/状态：先冲刷已累积的 GL 批次，仅拉回受影响目标页，再保序回退 cpu_
        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    // 准入放行：检查是否可并入当前同态批次（硬件 FBO 路径不因 bbox 重叠拆批）
    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 4. LoadClut
// -----------------------------------------------------------------------------
void GSGlHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->LoadClut(tex0, texclut);
        return;
    }

    const GSGlPageSet clutSrcPages = ComputeClutSourcePages(tex0);
    // 若当前待提交批启用了纹理采样，或 CLUT 源页存在 GPU 未回写脏页，先排空批次
    if (pending_->active && (pending_->key.tme != 0u || pending_->touchedPages.Intersects(clutSrcPages)))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(clutSrcPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(clutSrcPages);
        }
        else
        {
            OnDeviceLostLocked("LoadClut PullGpuPagesToHost MakeCurrent failed");
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    // 更新 CPU 权威 CLUT 并解码至 GL 256x1 RGBA8 槽（递增 clutEpoch_，不重解码 R8 索引纹理）
    cpu_->LoadClut(tex0, texclut);
    clut_->DecodeFromHostVram(hostVram_, vramSize_, tex0, texclut);
    vram_->UpdateClut(tex0, texclut, clut_->rgba256.data());
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    // 方向 1=Local->Host, 2=Local->Local 需要先确保源页已从 GPU 同步回 hostVram_
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        const GSGlPageSet srcPages = ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h);

        if (vram_->HasGpuDirtyOverlap(srcPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(srcPages);
            }
            else
            {
                OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
                cpu_->BeginTransfer(command);
                return;
            }
        }
    }

    // 方向 0=Host->Local, 2=Local->Local 登记目标页区间
    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    // 委托 CPU 后端执行精确传输簿记与 Local->Local/Local->Host 队列维护
    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 6. UploadImage
// -----------------------------------------------------------------------------
void GSGlHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->UploadImage(data, sizeBytes);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->UploadImage(data, sizeBytes);
            return;
        }
    }

    // 由 cpu_->UploadImage 按 PS2 格式精确写入 hostVram_，避免整块 4 MiB 冗余拷贝
    cpu_->UploadImage(data, sizeBytes);

    if (clut_->transferActive && clut_->activeTransferDstPages.Any())
    {
        vram_->MarkHostDirtyPages(clut_->activeTransferDstPages);
    }
    else
    {
        vram_->MarkHostDirtyAll();
    }
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 7. Flush
// -----------------------------------------------------------------------------
void GSGlHwBackend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
            {
                // 仅推进命令队列，严禁在 Flush() 热路径调用 glFinish()
                ctx_->Procs().Flush();
            }
            else if (!guard.IsBound())
            {
                OnDeviceLostLocked("Flush MakeCurrent failed");
            }
        }
    }

    cpu_->Flush();
}

// -----------------------------------------------------------------------------
// 8. TextureFlush
// -----------------------------------------------------------------------------
void GSGlHwBackend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // TEXFLUSH 绝不当 no-op：先排空待批，再推进纹理 epoch 强制后续采样同步写后读
        if (pending_->active)
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked())
        {
            ++texCacheEpoch_;
            vram_->OnTextureFlush();
        }
    }

    cpu_->TextureFlush();
}

// -----------------------------------------------------------------------------
// 9. Sync
// -----------------------------------------------------------------------------
void GSGlHwBackend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    // 按 GSSyncReason 分级等待/排空：Presentation 不触发整块 4 MiB 回拷；
    // LocalToHost / DebugReadback / Finish / Reset 通过 per-RT fence resolve 脏页，不引入忙等自旋。
    if (reason == GSSyncReason::Presentation)
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
        {
            ctx_->Procs().Flush();
        }
    }
    else
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullAllGpuDirtyToHost();
        }
        else
        {
            OnDeviceLostLocked("Sync PullAllGpuDirtyToHost MakeCurrent failed");
        }
    }

    cpu_->Sync(reason);
}

// -----------------------------------------------------------------------------
// 私有辅助：粘性状态判断、批提交冲刷、设备丢失清理、诊断输出
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsFallbackOnlyLocked() const noexcept
{
    return !glReady_ || deviceLost_ || !ctx_ || !ctx_->IsReady() || !vram_ || !ring_ || !shaders_ || !pending_;
}

void GSGlHwBackend::OnDeviceLostLocked(const char *reason) noexcept
{
    deviceLost_ = true;
    glReady_ = false;
    activePathMode_ = GSGlPathMode::CpuFallback;
    activeGlVersionPacked_ = 0u;

    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (ctx_)
    {
        ctx_->MarkDeviceLost(reason);
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
}

void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=runtime_loss
    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    // B8：复用外部上下文时，外部随时会改写 Program/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定
    if (ctx_->Caps().adoptedExistingContext)
    {
        clut_->stateTracker.InvalidateAll();
        shaders_->InvalidateUniformCache();
        vram_->UnbindTextureAndImageSlots();
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    const uint32_t minHeight = std::max<uint32_t>(static_cast<uint32_t>(k.scissorY1) + 1u, pending_->batchBbox.y1);

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    const GSZbufReg zbufReg{k.zbp, k.zpsm, k.zmask != 0u};
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && k.zte != 0u) ? &zbufReg : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    // 1) 上传批顶点至环形 VBO（溢出时显式转入独立 drawSpillVbo_，绝不越界回绕）
    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    // 2) 设置批级 uniform（参数级去重）
    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = (cfg_.enableDepthTest && k.zte != 0u) ? 1u : 0u;
    u.alphaScale2x = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha)
                         ? 1u
                         : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;
    u.clutCsaOffset = (static_cast<uint32_t>(k.csa) * 16u) & 0xFFu;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    // 3) 参数级去重应用固定管线状态并提交单次 DrawArrays
    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    if (!cfg_.enableDepthTest || k.zte == 0u)
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    // B8：离开作用域前，adopted 外部上下文归零绑定防反污染
    if (ctx_->Caps().adoptedExistingContext)
    {
        vram_->UnbindTextureAndImageSlots();
        gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);
        gl.BindVertexArray(0u);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
        gl.UseProgram(0u);
        clut_->stateTracker.InvalidateAll();
    }

    pending_->ResetQueue();
}

void GSGlHwBackend::MaybeEmitDiagnosticsLocked() const
{
    if (!cfg_.enableDiagnostics || cfg_.diagnosticsIntervalFrames == 0u)
    {
        return;
    }
    if ((presentFrameCounter_ % cfg_.diagnosticsIntervalFrames) != 0u)
    {
        return;
    }
    const double avgBatch = (diag_.batchesSubmitted > 0u)
                                ? (static_cast<double>(pending_->stats.primsMerged) /
                                   static_cast<double>(diag_.batchesSubmitted))
                                : 0.0;
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
}

#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
namespace {
// round11 Q1/Q2：与 GSCpuBackend::normalizePresentationAlpha 对齐。
// GL PBO 直读的显示帧在单 CRT/不透明呈现契约下 alpha 可能为 0 或半透明；CPU 路径统一置 255。
// 仅在调用方明确要求保留原始 alpha（PS2X_GL_PRESENT_KEEP_ALPHA=1，用于 alpha 混合/双源测试）时跳过。
void NormalizeGlPresentAlpha(std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
{
    if (width == 0u || height == 0u)
        return;
    const size_t stride = static_cast<size_t>(width) * 4u;
    for (uint32_t y = 0; y < height; ++y)
    {
        uint8_t *row = pixels.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < width; ++x)
            row[x * 4u + 3u] = 255u;
    }
}
} // namespace

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 阻塞模式（默认）：未收割时阻塞等待本帧槽；非阻塞 + 跨源切换按开关决定是否阻塞收割新源首帧
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            // round11 Q1/Q2：对齐 GSCpuBackend 呈现 alpha=255 契约（B1_B2/B3/B6 整帧 alpha 通道失配）。
            // PS2X_GL_PRESENT_KEEP_ALPHA=1 时保留 PBO 原始 alpha（alpha 混合输出契约排查）。
            if (!cfg_.presentKeepRawAlpha)
                NormalizeGlPresentAlpha(frame.pixels, outW, outH);
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp/usedPreferred，彻底杜绝 B7 f2_fbp=0 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }(); // 释放 mtx_ 后再触发录像/截图，且收敛全部出口

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // round6 R6-1：ReadVram/WriteVram 的 base 契约与 CPU 一致 = GSMem 块单位（256B/块），
        // 直传 ComputeGsPagesForRect（其第一参数即 block 基址，basePage=base>>5）；不再 ×32u。
        // fbp/zbp 属页单位，进入本函数前已由调用侧按帧缓冲寄存器换算。
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // round6 R6-1：base 为 GSMem 块单位（与 CPU WriteVramUnlocked 直传一致），直传页集计算；
    // 不再 ×32u（fbp/zbp 页单位换算只在帧缓冲/深度寄存器进页集路径做）。
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlHwBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlHwBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlHwBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlHwBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlHwBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlHwBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlHwBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

void GSGlHwBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    // 本后端经 GSPresentationRequest 取得显示源帧，不持有 GSRegisters 指针；
    // 保留与 CPU/DX11 后端一致的前端绑定入口，当前无额外副作用。
    (void)regs;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlHwBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlHwBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv()
{
    if (!ShouldSelectGSGlHwBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlHwBackend>(LoadGSGlConfigFromEnv());
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h -----
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class GSCpuBackend;
class GSGlDevice;
struct GSGlVram;
struct GSRegisters;
class GSGlRingBuffer;
class GSGlShaders;
struct GSGlBatchQueue;
struct GSGlClutCache;

enum class GSGlRejectReason : uint8_t
{
    None = 0,
    BackendFallbackOnly,
    InvalidVertexCount,
    UnsupportedPrimType,
    UnsupportedFramePsm,
    UnsupportedFrameMask,
    UnsupportedDepthConfig,
    UnsupportedAlphaTest,
    UnsupportedDestAlphaTest,
    UnsupportedAlphaBlend,
    UnsupportedTexturePsm,
    UnsupportedTextureClampOrFilter,
    UnsupportedFogOrDitherOrScanmsk,
    CulledByScissor,
    Count
};

struct GSGlDiagnosticsSnapshot
{
    uint64_t gpuAcceptedPrims = 0u;
    uint64_t cpuFallbackPrims = 0u;
    uint64_t batchesSubmitted = 0u;
    uint64_t totalVerticesSubmitted = 0u;
    uint64_t pboReadbackCount = 0u;
    uint64_t pboSyncWaitCount = 0u;
    uint64_t vramUploadBytes = 0u;
    uint64_t vramReadbackBytes = 0u;
    std::array<uint64_t, static_cast<size_t>(GSGlRejectReason::Count)> rejectCounts{};
};

// 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
// 本头文件不暴露 <Windows.h>、<GL/gl.h>、wglCreateContextAttribsARB 或任何 glad/GLEW 外部符号。
class GSGlHwBackend final : public GSRasterBackend
{
public:
    GSGlHwBackend();
    explicit GSGlHwBackend(const GSGlConfig &config);
    ~GSGlHwBackend() override;

    GSGlHwBackend(const GSGlHwBackend &) = delete;
    GSGlHwBackend &operator=(const GSGlHwBackend &) = delete;
    GSGlHwBackend(GSGlHwBackend &&) = delete;
    GSGlHwBackend &operator=(GSGlHwBackend &&) = delete;

    // -------------------------------------------------------------------------
    // GSRasterBackend 16 个纯虚方法完整覆盖（签名与 gs_backend.h 逐字一致）
    // -------------------------------------------------------------------------
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;

    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;

    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;

    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // -------------------------------------------------------------------------
    // 非虚公有辅助方法（状态探测 / 诊断查询 / CPU 兜底线程配置）
    // -------------------------------------------------------------------------
    bool IsHardwareActive() const noexcept;
    bool IsDeviceLost() const noexcept;
    uint32_t GetActiveGlVersionPacked() const noexcept;
    GSGlPathMode GetActivePathMode() const noexcept;
    const GSGlConfig &GetConfig() const noexcept;
    GSGlDiagnosticsSnapshot GetDiagnosticsSnapshot() const;
    void ResetDiagnostics();
    void SetCpuRasterThreads(uint32_t threads);
    // 前端非虚绑定入口：本后端经 GSPresentationRequest 取显示源帧，不持有 GSRegisters 指针，
    // 此处保留与 CPU/DX11 后端一致的调用入口以满足前端 dynamic_cast 绑定，当前无额外副作用。
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;

private:
    bool IsFallbackOnlyLocked() const noexcept;
    void FlushPendingLocked() const;
    void OnDeviceLostLocked(const char *reason) noexcept;
    void MaybeEmitDiagnosticsLocked() const;

    // 互斥锁（锁序约定：GS 外部锁 → GSGlHwBackend::mtx_ → cpu_）
    mutable std::recursive_mutex mtx_;

    // -------------------------------------------------------------------------
    // 被包裹的 CPU 软件回退后端（初始化失败 / 设备丢失 / 不支持状态时全部委托它）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSCpuBackend> cpu_;

    // -------------------------------------------------------------------------
    // GL 子系统组件（不透明前向声明，隔离 WGL/GL 函数指针与平台头）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSGlDevice> ctx_;              // 离屏 WGL 上下文、版本降级探测与线程绑定
    mutable std::unique_ptr<GSGlVram> vram_;        // 4 MiB TBO、FBO 池、8KB 脏页簿记、双 PBO 异步读回
    std::unique_ptr<GSGlRingBuffer> ring_;          // 16B 对齐顶点环形 VBO（GLsync 围栏保护；持久映射路径待实测默认 OFF）
    std::unique_ptr<GSGlShaders> shaders_;          // GLSL 330/430 着色器与参数级 uniform/状态去重缓存
    std::unique_ptr<GSGlClutCache> clut_;           // 256×1 RGBA8 CLUT 纹理槽与脏标
    mutable std::unique_ptr<GSGlBatchQueue> pending_; // 当前同态合批队列（完整 GSGlBatchKey + 展开顶点）

    // -------------------------------------------------------------------------
    // 粘性运行状态、VRAM 宿主指针与一次性解析配置
    // -------------------------------------------------------------------------
    GSGlConfig cfg_{};
    bool glReady_ = false;                          // 上下文 + 必需扩展 + 基线着色器全部就绪后置 true
    bool deviceLost_ = false;                       // 粘性设备丢失/失败标记，Reset() 不复活，强制留在 cpu_
    uint32_t activeGlVersionPacked_ = 0u;           // 例如 460 / 430 / 330；回退 CPU 时为 0
    GSGlPathMode activePathMode_ = GSGlPathMode::CpuFallback; // Image43 分支属未验证路径，默认 OFF

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint64_t texCacheEpoch_ = 0u;                   // TextureFlush() 递增，驱动 render-to-texture 写后读同步
    uint64_t vramWriteEpoch_ = 0u;
    uint64_t presentFrameCounter_ = 0u;

    // -------------------------------------------------------------------------
    // 诊断计数器（仅在 cfg_.enableDiagnostics == true 时周期输出）
    // -------------------------------------------------------------------------
    mutable GSGlDiagnosticsSnapshot diag_{};
};

// 工厂入口：env PS2X_GS_BACKEND=gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）选中本后端；
// 初始化失败时后端内部粘性回退 GSCpuBackend。
std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv();
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp -----
#include "gs_gl_state.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlCullFace = 0x0B44u;
constexpr GSGlEnum kGlFuncAdd = 0x8006u;
constexpr GSGlEnum kGlFuncReverseSubtract = 0x800Bu;
constexpr GSGlEnum kGlZero = 0u;
constexpr GSGlEnum kGlOne = 1u;
constexpr GSGlEnum kGlSrcAlpha = 0x0302u;
constexpr GSGlEnum kGlOneMinusSrcAlpha = 0x0303u;
constexpr GSGlEnum kGlConstantAlpha = 0x8003u;
constexpr GSGlEnum kGlOneMinusConstantAlpha = 0x8004u;
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FAu;

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

bool MapFrameMaskToColorMask(uint32_t fbmsk, uint8_t psm, uint8_t &outMaskBits) noexcept
{
    if (fbmsk == 0u)
    {
        outMaskBits = (psm == GS_PSM_CT24) ? 0x07u : 0x0Fu;
        return true;
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24)
    {
        const uint32_t rMask = fbmsk & 0x000000FFu;
        const uint32_t gMask = (fbmsk >> 8u) & 0x000000FFu;
        const uint32_t bMask = (fbmsk >> 16u) & 0x000000FFu;
        const uint32_t aMask = (fbmsk >> 24u) & 0x000000FFu;

        // 仅允许按整通道全开(0x00)或全禁(0xFF)映射到 glColorMask；部分位掩码回退 CPU
        const bool rClean = (rMask == 0x00u || rMask == 0xFFu);
        const bool gClean = (gMask == 0x00u || gMask == 0xFFu);
        const bool bClean = (bMask == 0x00u || bMask == 0xFFu);
        const bool aClean = (psm == GS_PSM_CT24) || (aMask == 0x00u || aMask == 0xFFu);
        if (!rClean || !gClean || !bClean || !aClean)
        {
            return false;
        }
        outMaskBits = 0u;
        if (rMask == 0x00u)
        {
            outMaskBits |= 0x01u;
        }
        if (gMask == 0x00u)
        {
            outMaskBits |= 0x02u;
        }
        if (bMask == 0x00u)
        {
            outMaskBits |= 0x04u;
        }
        if (psm == GS_PSM_CT32 && aMask == 0x00u)
        {
            outMaskBits |= 0x08u;
        }
        return true;
    }
    return false;
}

GSGlVertex BuildVertex(const GSVertex &src, const GSDrawState &state, const GSVertex &flatColorSrc) noexcept
{
    GSGlVertex v{};
    v.x = src.x;
    v.y = src.y;
    v.z = static_cast<float>(src.z);
    v.q = state.prim.fst ? 1.0f : src.q;

    if (state.prim.fst)
    {
        // FST=1: 12.4 定点 UV 像素坐标
        v.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        v.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        v.s = src.s;
        v.t = src.t;
    }

    const GSVertex &c = state.prim.iip ? src : flatColorSrc;
    v.rgba = PackRgba8(c.r, c.g, c.b, c.a);
    v.fogAndFlags = static_cast<uint32_t>(src.fog);
    v.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, state.textureWidth));
    v.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, state.textureHeight));
    return v;
}
} // namespace

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept
{
    GSGlDecodedTest d{};
    d.ate = (test & 0x1ull) != 0ull;
    d.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    d.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    d.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    d.date = ((test >> 14u) & 0x1ull) != 0ull;
    d.datm = ((test >> 15u) & 0x1ull) != 0ull;
    d.zte = ((test >> 16u) & 0x1ull) != 0ull;
    d.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    return d;
}

GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept
{
    GSGlDecodedAlpha d{};
    d.a = static_cast<uint8_t>(alpha & 0x3ull);
    d.b = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    d.c = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    d.d = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    d.fix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    return d;
}

GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept
{
    GSGlDecodedClamp d{};
    d.wms = static_cast<uint8_t>(clamp & 0x3ull);
    d.wmt = static_cast<uint8_t>((clamp >> 2u) & 0x3ull);
    d.minu = static_cast<uint16_t>((clamp >> 4u) & 0x3FFull);
    d.maxu = static_cast<uint16_t>((clamp >> 14u) & 0x3FFull);
    d.minv = static_cast<uint16_t>((clamp >> 24u) & 0x3FFull);
    d.maxv = static_cast<uint16_t>((clamp >> 34u) & 0x3FFull);
    return d;
}

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // B5：FIX > 128 在 PS2 上对应 >1.0 倍率，GL GL_CONSTANT_ALPHA 无法精确表达，必须回退 CPU
    if (alpha.c == 2u && alpha.fix > 128u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const float fixNorm = static_cast<float>(alpha.fix) / 128.0f;
    const GSGlEnum srcA = useDualSource ? kGlSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? kGlOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = invSrcA;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

bool GSGlBatchQueue::CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept
{
    if (!active)
    {
        return true;
    }
    if (key != eval.key)
    {
        return false;
    }
    if (vertices.size() + eval.expandedVertCount > maxVertices)
    {
        return false;
    }
    // 第 E.3：FboBlit 硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批；
    // 仅 ImageStore 软路径保留页冲突拆批。
    if (writeMode == GSGlWriteMode::ImageStore && touchedPages.Intersects(eval.targetPages))
    {
        return false;
    }
    return true;
}

void GSGlBatchQueue::Append(const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    for (uint32_t i = 0u; i < eval.expandedVertCount; ++i)
    {
        vertices.push_back(eval.expandedVerts[i]);
    }
    ++primCount;
}

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    // round4 拓扑展开（PS2X_GL_TOPO_EXPAND=0 可回退到只放行 TRIANGLE）：
    // strip/fan/SPRITE 在准入侧展开为 GL_TRIANGLES 顶点流；展开后顶点数受 expandedVerts[6] 上限约束，
    // 超出即保序回退 CPU。GL 侧 cull 已禁用（SetCullDisabled），绕序不影响可见性。
    static const bool topoExpand = []() noexcept
    {
        const char *raw = std::getenv("PS2X_GL_TOPO_EXPAND");
        if (raw != nullptr && (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0))
            return false;
        return true;
    }();

    // 1) 图元类型与顶点数校验
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    const bool isStrip = (st.prim.type == GS_PRIM_TRISTRIP);
    const bool isFan = (st.prim.type == GS_PRIM_TRIFAN);
    if (!isTri && !(topoExpand && (isStrip || isFan || isSprite)))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (isSprite)
    {
        if (batch.vertexCount != 2u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (isStrip || isFan)
    {
        if (batch.vertexCount < 3u || batch.vertexCount > 4u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }
    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
    // round6 R6-3：与 VS uniform 同口径用精确 float(ofx)*(1/16.0f)，不用 >>4 截断丢低 4 位小数；
    // bbox 转整数像素时下方统一用 floor/ceil 夹紧 scissor。
    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f);

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查（未证明安全一律保序回退 CPU）
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    // ATE 仅放行 afail==0（KEEP，等价片元 discard）；FB_ONLY/ZB_ONLY/RGB_ONLY 保序回退
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
    // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
    // round3 Q1：反深度归一化与深度状态绑定完成前，即使开启 enableDepthTest 也绝不放行
    // GEQUAL(2)/GREATER(3)/NEVER(0)，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))。
    if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableDualSourceBlend);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合在未开启双源混合时必须保序回退 CPU，防目的 Alpha 被翻倍破坏
    if (isSrcAlphaBlend && writesAlpha && !config.enableDualSourceBlend)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        // 一期放行 REPEAT(0) / CLAMP(1)，REGION_CLAMP(2) / REGION_REPEAT(3) 保序回退
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = batch.vertexCount;
    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;

    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 展开为三角形顶点（SPRITE 2 顶点 -> 2 三角形 6 顶点；STRIP/FAN 3-4 顶点 -> 1-2 三角形；三角形 -> 3 顶点）
    uint32_t expIdx = 0u;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        // B6：FST=0 的 2D Sprite 先按各自 q 归一化到线性 UV，避免 v0.q != v1.q 时 tr/bl 透视错位
        if (!st.prim.fst)
        {
            if (std::abs(tl.q) > 1.0e-6f) { tl.s /= tl.q; tl.t /= tl.q; }
            if (std::abs(br.q) > 1.0e-6f) { br.s /= br.q; br.t /= br.q; }
            tl.q = 1.0f;
            br.q = 1.0f;
        }
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = tr;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = bl;
    }
    else if (isStrip)
    {
        // B6：每片独立取自身末顶点作 provoking vertex（片 0 取 v2，片 1 取 v3）
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else if (isFan)
    {
        // B6：片 0 取 v2，片 1 取 v3
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
    }
    res.expandedVertCount = expIdx;

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

// -----------------------------------------------------------------------------
// GSGlStateTracker（仅参数级去重）
// -----------------------------------------------------------------------------
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendEnableValid_ = false;
    blendParamsValid_ = false;
    depthDisabledKnown_ = false;
    constAlpha_ = -1.0f;
}

void GSGlStateTracker::UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept
{
    if (!programValid_ || program_ != program)
    {
        gl.UseProgram(program);
        program_ = program;
        programValid_ = true;
    }
}

void GSGlStateTracker::BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept
{
    if (!vaoValid_ || vao_ != vao)
    {
        gl.BindVertexArray(vao);
        vao_ = vao;
        vaoValid_ = true;
    }
}

void GSGlStateTracker::BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept
{
    if (!arrayBufValid_ || arrayBuf_ != vbo)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);
        arrayBuf_ = vbo;
        arrayBufValid_ = true;
    }
}

void GSGlStateTracker::SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept
{
    if (!viewportValid_ || vpX_ != x || vpY_ != y || vpW_ != w || vpH_ != h)
    {
        gl.Viewport(x, y, w, h);
        vpX_ = x;
        vpY_ = y;
        vpW_ = w;
        vpH_ = h;
        viewportValid_ = true;
    }
}

void GSGlStateTracker::SetScissor(const GSGlProcs &gl,
                                  bool enable,
                                  GSGlInt x,
                                  GSGlInt y,
                                  GSGlSizei w,
                                  GSGlSizei h) noexcept
{
    if (!scissorValid_ || scissorEnabled_ != enable)
    {
        if (enable)
        {
            gl.Enable(gs_gl_const::kScissorTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kScissorTest);
        }
        scissorEnabled_ = enable;
    }
    if (enable && (!scissorValid_ || scX_ != x || scY_ != y || scW_ != w || scH_ != h))
    {
        gl.Scissor(x, y, w, h);
        scX_ = x;
        scY_ = y;
        scW_ = w;
        scH_ = h;
    }
    scissorValid_ = true;
}

void GSGlStateTracker::SetCullDisabled(const GSGlProcs &gl) noexcept
{
    if (!cullDisabledKnown_)
    {
        gl.Disable(kGlCullFace);
        cullDisabledKnown_ = true;
    }
}

void GSGlStateTracker::SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept
{
    if (!colorMaskValid_ || colorMaskBits_ != maskBits)
    {
        gl.ColorMask((maskBits & 0x01u) ? 1u : 0u,
                     (maskBits & 0x02u) ? 1u : 0u,
                     (maskBits & 0x04u) ? 1u : 0u,
                     (maskBits & 0x08u) ? 1u : 0u);
        colorMaskBits_ = maskBits;
        colorMaskValid_ = true;
    }
}

void GSGlStateTracker::SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept
{
    const bool wantEnable = (blend.kind != GSGlAlphaKind::Disabled &&
                             blend.kind != GSGlAlphaKind::Unsupported);

    // 仅更新 GL_BLEND 开关，ABE=0 绝不置 blendParamsValid_=true
    if (!blendEnableValid_ || blendEnabled_ != wantEnable)
    {
        if (wantEnable)
        {
            gl.Enable(gs_gl_const::kBlend);
        }
        else
        {
            gl.Disable(gs_gl_const::kBlend);
        }
        blendEnabled_ = wantEnable;
        blendEnableValid_ = true;
    }

    if (wantEnable)
    {
        // 首次开启混合或参数变化时强制下发方程、因子与 BlendColor
        if (!blendParamsValid_ || eqRgb_ != blend.eqRgb || eqAlpha_ != blend.eqAlpha)
        {
            gl.BlendEquationSeparate(blend.eqRgb, blend.eqAlpha);
            eqRgb_ = blend.eqRgb;
            eqAlpha_ = blend.eqAlpha;
        }
        if (!blendParamsValid_ || srcRgb_ != blend.srcRgb || dstRgb_ != blend.dstRgb ||
            srcAlpha_ != blend.srcAlpha || dstAlpha_ != blend.dstAlpha)
        {
            gl.BlendFuncSeparate(blend.srcRgb, blend.dstRgb, blend.srcAlpha, blend.dstAlpha);
            srcRgb_ = blend.srcRgb;
            dstRgb_ = blend.dstRgb;
            srcAlpha_ = blend.srcAlpha;
            dstAlpha_ = blend.dstAlpha;
        }
        if (!blendParamsValid_ || constAlpha_ != blend.constAlpha)
        {
            gl.BlendColor(0.0f, 0.0f, 0.0f, blend.constAlpha);
            constAlpha_ = blend.constAlpha;
        }
        blendParamsValid_ = true;
    }
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    if (!depthDisabledKnown_)
    {
        gl.Disable(gs_gl_const::kDepthTest);
        gl.DepthMask(0u);
        depthDisabledKnown_ = true;
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstdint>
#include <vector>

// -----------------------------------------------------------------------------
// PS2 GS 寄存器位域解码（严格对应 gs_types.h GSContext 字段）
// -----------------------------------------------------------------------------
struct GSGlDecodedTest
{
    bool ate = false;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    bool date = false;
    bool datm = false;
    bool zte = false;
    uint8_t ztst = 0u;
};

struct GSGlDecodedAlpha
{
    uint8_t a = 0u;   // csel / A: 0=Cs, 1=Cd, 2=0
    uint8_t b = 0u;   // B: 0=Cs, 1=Cd, 2=0
    uint8_t c = 0u;   // asel / C: 0=As, 1=Ad, 2=FIX
    uint8_t d = 0u;   // D: 0=Cs, 1=Cd, 2=0
    uint8_t fix = 0u; // 8-bit 固定 Alpha（0x80 == 1.0）
};

struct GSGlDecodedClamp
{
    uint8_t wms = 0u;
    uint8_t wmt = 0u;
    uint16_t minu = 0u;
    uint16_t maxu = 0u;
    uint16_t minv = 0u;
    uint16_t maxv = 0u;
};

enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // (Cs - 0)  * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // (Cs - 0)  * FIX + Cd
    ReverseSubSrcAlpha = 5,  // (0  - Cs) * As + Cd
    Unsupported = 255,
};

struct GSGlBlendMapping
{
    GSGlAlphaKind kind = GSGlAlphaKind::Disabled;
    GSGlEnum eqRgb = 0x8006u;   // GL_FUNC_ADD
    GSGlEnum eqAlpha = 0x8006u; // GL_FUNC_ADD
    GSGlEnum srcRgb = 1u;       // GL_ONE
    GSGlEnum dstRgb = 0u;       // GL_ZERO
    GSGlEnum srcAlpha = 1u;     // GL_ONE
    GSGlEnum dstAlpha = 0u;     // GL_ZERO
    float constAlpha = 1.0f;
};

struct GSGlBbox
{
    uint32_t x0 = 0u;
    uint32_t y0 = 0u;
    uint32_t x1 = 0u;
    uint32_t y1 = 0u;

    bool Empty() const noexcept { return x1 <= x0 || y1 <= y0; }

    void Expand(const GSGlBbox &other) noexcept
    {
        if (other.Empty())
        {
            return;
        }
        if (Empty())
        {
            *this = other;
            return;
        }
        x0 = (other.x0 < x0) ? other.x0 : x0;
        y0 = (other.y0 < y0) ? other.y0 : y0;
        x1 = (other.x1 > x1) ? other.x1 : x1;
        y1 = (other.y1 > y1) ? other.y1 : y1;
    }
};

// -----------------------------------------------------------------------------
// 完整合批状态键（严格遵守第 E.2：同一次 Draw 只能有一套 OM/深度/混合/纹理状态）
// -----------------------------------------------------------------------------
struct GSGlBatchKey
{
    // 帧缓冲与裁剪
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint16_t xyOffX = 0u; // XYOFFSET (12.4 定点，存原始位域；变换层按 /16 扣减)
    uint16_t xyOffY = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // 深度配置
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha 测试与目的 Alpha 测试
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // 混合与颜色处理
    uint8_t abe = 0u;
    GSGlAlphaKind alphaKind = GSGlAlphaKind::Disabled;
    uint8_t csel = 0u; // ALPHA.A
    uint8_t bsel = 0u; // ALPHA.B
    uint8_t asel = 0u; // ALPHA.C
    uint8_t dsel = 0u; // ALPHA.D
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // 图元与纹理配置（含 CLUT 槽与失效序号，避免 CLUT 刷新后错误合批）
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
    uint8_t linearFilter = 0u;
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t tpsm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint64_t clamp = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint8_t clutSlot = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSGlBatchKey &o) const noexcept;
    bool operator!=(const GSGlBatchKey &o) const noexcept { return !(*this == o); }
};

struct GSGlEvalResult
{
    bool accepted = false;
    GSGlRejectReason rejectReason = GSGlRejectReason::None;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    GSGlBbox clippedBbox{};
    GSGlPageSet targetPages{};
    std::array<GSGlVertex, 6u> expandedVerts{};
    uint32_t expandedVertCount = 0u;
    uint8_t colorMaskBits = 0x0Fu; // bit0=R, bit1=G, bit2=B, bit3=A
};

// 批次边界触发原因（明确排空与上传顺序）
enum class GSGlFlushBoundary : uint8_t
{
    StateChange = 0,
    VramHazard = 1,       // FBP/ZBP/CLUT/纹理/Transfer 冲突
    BatchFull = 2,
    SoftOverlapSplit = 3, // 仅 ImageStore 软路径冲突拆批；FboBlit 路径不因 bbox 重叠拆批
    ExplicitFlush = 4,
    PresentBoundary = 5,
    FallbackPreSync = 6,
};

struct GSGlBatchStats
{
    uint64_t batchesFlushed = 0u;
    uint64_t primsMerged = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t fallbackBatches = 0u;
    uint64_t culledPrims = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t softConflictSplits = 0u;
};

// 合批队列结构（gs_gl_hw_backend.h 中前向声明的 struct GSGlBatchQueue 的完整定义）
struct GSGlBatchQueue
{
    bool active = false;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    uint8_t colorMaskBits = 0x0Fu;
    GSGlBbox batchBbox{};
    GSGlPageSet touchedPages{};
    uint32_t primCount = 0u;
    uint32_t maxVertices = 12288u;
    std::vector<GSGlVertex> vertices;
    GSGlBatchStats stats{};

    void ResetQueue() noexcept
    {
        active = false;
        batchBbox = GSGlBbox{};
        touchedPages.Clear();
        primCount = 0u;
        vertices.clear();
    }

    bool CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept;
    void Append(const GSGlEvalResult &eval);
};

// -----------------------------------------------------------------------------
// 参数级状态去重器（严格遵守第 E.8：只对具体 GL 调用参数去重，不做整条管线跳过 setter）
// -----------------------------------------------------------------------------
class GSGlStateTracker
{
public:
    void InvalidateAll() noexcept;

    void UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept;
    void BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept;
    void BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept;
    void SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetScissor(const GSGlProcs &gl, bool enable, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetCullDisabled(const GSGlProcs &gl) noexcept;
    void SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept;
    void SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    bool programValid_ = false;
    GSGlUint program_ = 0u;

    bool vaoValid_ = false;
    GSGlUint vao_ = 0u;

    bool arrayBufValid_ = false;
    GSGlUint arrayBuf_ = 0u;

    bool viewportValid_ = false;
    GSGlInt vpX_ = 0;
    GSGlInt vpY_ = 0;
    GSGlSizei vpW_ = 0;
    GSGlSizei vpH_ = 0;

    bool scissorValid_ = false;
    bool scissorEnabled_ = false;
    GSGlInt scX_ = 0;
    GSGlInt scY_ = 0;
    GSGlSizei scW_ = 0;
    GSGlSizei scH_ = 0;

    bool cullDisabledKnown_ = false;

    bool colorMaskValid_ = false;
    uint8_t colorMaskBits_ = 0x0Fu;

    bool blendEnableValid_ = false; // 仅守卫 GL_BLEND 开关状态
    bool blendParamsValid_ = false; // 独立守卫 BlendEquation / BlendFunc / BlendColor 参数
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = -1.0f;       // 哨兵初值，杜绝与 FIX=0x80(1.0f) 误判命中

    bool depthDisabledKnown_ = false;
};

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept;
GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept;
GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept;
GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha,
                                 bool useDualSource = false) noexcept;

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept;
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp -----
#include "gs_gl_shaders.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace
{
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

// -----------------------------------------------------------------------------
// 内嵌顶点着色器（GLSL 430 / 330 共用主体，由前缀决定 #version）
// 约定：
// 1) FBO 坐标系不翻转 Y，行 0 直接对应 PS2 顶行，避免 ReadPixels 逐行翻转开销。
// 2) 透视校正（FST=0）：令 wClip = 1 / q，gl_Position = vec4(ndc * wClip, wClip)，
//    平滑插值 v_uv = s/q, t/q 时由硬件自动还原 (sum(lambda*s) / sum(lambda*q))，
//    彻底避免丢弃 invW(Q) 导致的透视畸变。
// 3) 深度插值采用 double-single 拆分为 (zHi, zLo) 适配无 fp64 的 Gen7.5 管线（对照 R2-75），
//    禁止在 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
// -----------------------------------------------------------------------------
const char *kVertexShaderBody = R"GLSL(
layout(location = 0) in vec4 a_pos;      // x, y, z, q
layout(location = 1) in vec2 a_st;       // s, t (FST=0) 或 pixel u, v (FST=1)
layout(location = 2) in uvec2 a_colFog;  // x=packed RGBA8, y=fog(0..255)
layout(location = 3) in vec2 a_uvScale;  // textureWidth, textureHeight

uniform vec2 u_rtSize;
uniform vec2 u_xyOffset;
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind, w=filterLinear
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

out vec2 v_uv;
out vec4 v_color;
out float v_fog;
out vec2 v_zDS; // double-single: x=high, y=low

void main()
{
    vec2 pxPos = a_pos.xy - u_xyOffset;
    vec2 safeRt = max(u_rtSize, vec2(1.0, 1.0));
    vec2 ndcXY = (pxPos / safeRt) * 2.0 - 1.0;

    // Double-single 拆分深度，保留高位与低位残差
    float zHi = floor(a_pos.z * (1.0 / 256.0)) * 256.0;
    float zLo = a_pos.z - zHi;
    v_zDS = vec2(zHi, zLo);

    float zNorm = clamp((zHi + zLo) * u_fogAndZ.w, 0.0, 1.0);
    float ndcZ = zNorm * 2.0 - 1.0;

    float wClip = 1.0;
    if (u_texFlags.x == 0u)
    {
        // FST=0: STQ 透视校正
        float qVal = a_pos.w;
        if (abs(qVal) > 1.0e-6)
        {
            wClip = 1.0 / qVal;
            v_uv = a_st / qVal;
        }
        else
        {
            wClip = 1.0;
            v_uv = a_st;
        }
    }
    else
    {
        // FST=1: 像素 UV 坐标归一化到 [0, 1]
        vec2 safeTex = max(a_uvScale, vec2(1.0, 1.0));
        v_uv = a_st / safeTex;
    }

    gl_Position = vec4(ndcXY * wClip, ndcZ * wClip, wClip);

    uint cPacked = a_colFog.x;
    v_color = vec4(
        float(cPacked & 0xFFu),
        float((cPacked >> 8u) & 0xFFu),
        float((cPacked >> 16u) & 0xFFu),
        float((cPacked >> 24u) & 0xFFu)
    ) * (1.0 / 255.0);

    v_fog = float(a_colFog.y & 0xFFu) * (1.0 / 255.0);
}
)GLSL";

// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数（避免使用 linear/pass/sample/filter 等保留字）
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScale2x
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

uniform sampler2D u_tex0;
uniform sampler2D u_clutTex;
uniform uint u_clutOffset;

in vec2 v_uv;
in vec4 v_color;
in float v_fog;
in vec2 v_zDS;

vec2 ApplyWrapMode(vec2 uvCoord, uint wmsMode, uint wmtMode)
{
    float uWrapped = (wmsMode == 0u) ? fract(uvCoord.x) : clamp(uvCoord.x, 0.0, 1.0);
    float vWrapped = (wmtMode == 0u) ? fract(uvCoord.y) : clamp(uvCoord.y, 0.0, 1.0);
    return vec2(uWrapped, vWrapped);
}

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int rawIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    // B2：按 (rawIdx + csa * 16) & 0xFF 环绕，兼容 T4/T8 多段 CLUT 与 CLD=0 仅切 CSA
    int clutIdx = (rawIdx + int(u_clutOffset)) & 255;
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));

    if (u_texFlags.z == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0));
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1));
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1));
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2) / Reinterpret(3)
    if (u_texFlags.w == 0u)
    {
        ivec2 nearestCoord = clamp(ivec2(floor(wrappedUv * vec2(texDim))), ivec2(0, 0), texDim - ivec2(1, 1));
        return texelFetch(u_tex0, nearestCoord, 0);
    }
    return texture(u_tex0, wrappedUv);
}

vec4 ApplyTextureFunction(vec4 vertCol, vec4 texCol)
{
    uint tfxMode = u_texFunc.x;
    uint tccMode = u_texFunc.y;
    vec3 outRgb = vertCol.rgb;
    float outA = vertCol.a;

    if (tfxMode == 0u)
    {
        // MODULATE (PS2 2x 调制: 0x80 == 1.0)
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        // DECAL
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        // HIGHLIGHT
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        // HIGHLIGHT2
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    return vec4(outRgb, clamp(outA, 0.0, 1.0));
}

bool EvaluateAlphaTest(float alphaNorm)
{
    if (u_alphaTest.x == 0u)
    {
        return true;
    }
    uint aByte = uint(clamp(floor(alphaNorm * 255.0 + 0.5), 0.0, 255.0));
    uint atstMode = u_alphaTest.y;
    uint arefVal = u_alphaTest.z;

    if (atstMode == 0u) return false;
    if (atstMode == 1u) return true;
    if (atstMode == 2u) return aByte < arefVal;
    if (atstMode == 3u) return aByte <= arefVal;
    if (atstMode == 4u) return aByte == arefVal;
    if (atstMode == 5u) return aByte >= arefVal;
    if (atstMode == 6u) return aByte > arefVal;
    return aByte != arefVal;
}

vec4 ShadeGsFragment(out bool shouldDiscard)
{
    shouldDiscard = false;
    vec4 shaded = v_color;

    if (u_texFlags.y != 0u)
    {
        vec4 texCol = SampleGsTexture(v_uv);
        shaded = ApplyTextureFunction(v_color, texCol);
    }

    if (u_miscFlags.x != 0u)
    {
        // FOG: mix(fogColor, rgb, fogFactor)
        shaded.rgb = mix(u_fogAndZ.xyz, shaded.rgb, v_fog);
    }

    if (u_miscFlags.y != 0u)
    {
        shaded.rgb = clamp(shaded.rgb, 0.0, 1.0);
    }
    else
    {
        // PS2 COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0；
        // 原 fract(color.rgb) 在 fract(1.0)==0.0 会把 R=255 错折为 0。
        vec3 c255 = floor(shaded.rgb * 255.0 + 0.5);
        shaded.rgb = mod(c255, 256.0) / 255.0;
    }

    bool alphaOk = EvaluateAlphaTest(shaded.a);
    if (!alphaOk)
    {
        // AFAIL=0 (KEEP): 丢弃片元；ATE=1, ATST=0, AFAIL=1 (FB_ONLY) 由宿主设深度写掩码 ZERO 并放行颜色
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }

    // B5：不再就地翻倍 Alpha；index=0 写未缩放 Alpha，index=1 单独提供 2x 缩放 Alpha（双源时）
    return shaded;
}
)GLSL";

// -----------------------------------------------------------------------------
// FBO+blit 路径片元着色器主体（GLSL 430 / 330 均有效）
// -----------------------------------------------------------------------------
const char *kFragmentFboMain = R"GLSL(
layout(location = 0) out vec4 o_color;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    o_color = outCol;
}
)GLSL";

// -----------------------------------------------------------------------------
// 双源混合 FBO 路径片元主体（index=0 未缩放 Alpha，index=1 2x 缩放 Alpha 供 GL_SRC1_ALPHA）
// -----------------------------------------------------------------------------
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendFactor;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 单独提供 2x 缩放 Alpha 给 GL_SRC1_ALPHA
    o_color = outCol;
    float blendA = (u_miscFlags.w != 0u) ? clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";

// -----------------------------------------------------------------------------
// ImageStore 路径片元着色器主体（仅 GLSL 430 + imageLoadStore 启用，默认 OFF）
// -----------------------------------------------------------------------------
const char *kFragmentImage43Main = R"GLSL(
layout(binding = 0, r32ui) uniform writeonly uimageBuffer u_vramImg;
uniform uvec4 u_frameInfo; // x=fbpBlocks, y=fbwUnits, z=fpsm, w=0

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }

    uint px = uint(max(floor(gl_FragCoord.x), 0.0));
    uint py = uint(max(floor(gl_FragCoord.y), 0.0));
    uint stridePx = max(u_frameInfo.y, 1u) * 64u;
    uint baseWords = (u_frameInfo.x * 64u) & 0xFFFFFu;
    uint wordIdx = (baseWords + py * stridePx + px) & 0xFFFFFu;

    uint r8 = uint(clamp(floor(outCol.r * 255.0 + 0.5), 0.0, 255.0));
    uint g8 = uint(clamp(floor(outCol.g * 255.0 + 0.5), 0.0, 255.0));
    uint b8 = uint(clamp(floor(outCol.b * 255.0 + 0.5), 0.0, 255.0));
    uint a8 = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    uint packed = r8 | (g8 << 8u) | (b8 << 16u) | (a8 << 24u);

    imageStore(u_vramImg, int(wordIdx), uvec4(packed, 0u, 0u, 0u));
}
)GLSL";
} // namespace

GSGlShaders::~GSGlShaders()
{
    Shutdown();
}

bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=shaders
    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用时由上层回退安全路径）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);
    std::fprintf(stderr, "[GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=%d dualSource=%d\n",
                 maxDualSrc, supportsDualSourceBlend_ ? 1 : 0);

    // round3 Q2(c)：GLSL 分级 —— 支持 430 时默认走 430，否则降级 330；env PS2X_GL_FORCE_GLSL330=1
    // 可强制压回 330 core（kill-switch，便于在 430 编译/驱动异常时回退）。
    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    {
        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
        if (force330 != nullptr &&
            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
        {
            usesGlsl430_ = false;
        }
    }
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
        const bool useDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
        fsFboSrc = versionHeader + kFragmentCommonHelpers +
                   (useDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u)
        {
            gl.DeleteShader(vs);
        }
        if (fsFbo != 0u)
        {
            gl.DeleteShader(fsFbo);
        }
        Shutdown();
        return false;
    }

    fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram");
    gl.DeleteShader(fsFbo);
    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    // 绑定固定采样器单元：u_tex0 -> t0, u_clutTex -> t1
    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    // 可选 ImageStore 路径（仅 GLSL 430 + imageLoadStore 且显式请求 Image43 时编译）
    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
    {
        std::string fsImgSrc;
        if (config.shaderOverrideDir.empty() ||
            !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
        {
            fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
        }

        const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
        if (fsImg != 0u)
        {
            imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
            gl.DeleteShader(fsImg);
            if (imageProgram_ != 0u)
            {
                QueryUniformLocs(imageProgram_, imageLocs_);
                gl.UseProgram(imageProgram_);
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}

GSGlUint GSGlShaders::ProgramForMode(GSGlWriteMode mode) const noexcept
{
    if (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u)
    {
        return imageProgram_;
    }
    return fboProgram_;
}

bool GSGlShaders::BindAndApplyUniforms(GSGlStateTracker &tracker,
                                       GSGlWriteMode mode,
                                       const GSGlBatchUniformParams &p) noexcept
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const bool useImage = (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u);
    const GSGlUint prog = useImage ? imageProgram_ : fboProgram_;
    const GSGlUniformLocs &loc = useImage ? imageLocs_ : fboLocs_;
    if (prog == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    tracker.UseProgram(gl, prog);

    const bool forceAll = (!uniformShadowValid_ || lastUniformProgram_ != prog);
    const GSGlBatchUniformParams &s = uniformShadow_;

    if (loc.uRtSize >= 0 && (forceAll || s.rtWidth != p.rtWidth || s.rtHeight != p.rtHeight))
    {
        gl.Uniform2f(loc.uRtSize, p.rtWidth, p.rtHeight);
    }
    if (loc.uXyOffset >= 0 && (forceAll || s.xyOffsetX != p.xyOffsetX || s.xyOffsetY != p.xyOffsetY))
    {
        gl.Uniform2f(loc.uXyOffset, p.xyOffsetX, p.xyOffsetY);
    }
    if (loc.uTexFlags >= 0 &&
        (forceAll || s.fst != p.fst || s.tme != p.tme || s.texPathKind != p.texPathKind || s.filterLinear != p.filterLinear))
    {
        gl.Uniform4ui(loc.uTexFlags, p.fst, p.tme, p.texPathKind, p.filterLinear);
    }
    if (loc.uTexFunc >= 0 &&
        (forceAll || s.tfx != p.tfx || s.tcc != p.tcc || s.wms != p.wms || s.wmt != p.wmt))
    {
        gl.Uniform4ui(loc.uTexFunc, p.tfx, p.tcc, p.wms, p.wmt);
    }
    if (loc.uAlphaTest >= 0 &&
        (forceAll || s.ate != p.ate || s.atst != p.atst || s.aref != p.aref || s.afail != p.afail))
    {
        gl.Uniform4ui(loc.uAlphaTest, p.ate, p.atst, p.aref, p.afail);
    }
    if (loc.uMiscFlags >= 0 &&
        (forceAll || s.fge != p.fge || s.colclamp != p.colclamp ||
         s.enableDepth != p.enableDepth || s.alphaScale2x != p.alphaScale2x))
    {
        gl.Uniform4ui(loc.uMiscFlags, p.fge, p.colclamp, p.enableDepth, p.alphaScale2x);
    }
    if (loc.uFogAndZ >= 0 &&
        (forceAll || s.fogR != p.fogR || s.fogG != p.fogG || s.fogB != p.fogB || s.zScale != p.zScale))
    {
        gl.Uniform4f(loc.uFogAndZ, p.fogR, p.fogG, p.fogB, p.zScale);
    }
    if (useImage && loc.uFrameInfo >= 0 &&
        (forceAll || s.fbpBlocks != p.fbpBlocks || s.fbwUnits != p.fbwUnits || s.fpsm != p.fpsm))
    {
        gl.Uniform4ui(loc.uFrameInfo, p.fbpBlocks, p.fbwUnits, p.fpsm, 0u);
    }
    if (loc.uClutOffset >= 0 && (forceAll || s.clutCsaOffset != p.clutCsaOffset))
    {
        gl.Uniform1ui(loc.uClutOffset, p.clutCsaOffset);
    }

    lastUniformProgram_ = prog;
    uniformShadow_ = p;
    uniformShadowValid_ = true;
    return true;
}

void GSGlShaders::InvalidateUniformCache() noexcept
{
    lastUniformProgram_ = 0u;
    uniformShadowValid_ = false;
    uniformShadow_ = GSGlBatchUniformParams{};
}

GSGlUint GSGlShaders::CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint shader = gl.CreateShader(stage);
    if (shader == 0u)
    {
        return 0u;
    }

    const GSGlChar *srcPtr = source.c_str();
    const GSGlInt srcLen = static_cast<GSGlInt>(source.size());
    gl.ShaderSource(shader, 1, &srcPtr, &srcLen);
    gl.CompileShader(shader);

    GSGlInt compiled = 0;
    gl.GetShaderiv(shader, gs_gl_const::kCompileStatus, &compiled);
    if (compiled == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetShaderiv(shader, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetShaderInfoLog(shader, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Shader compile failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteShader(shader);
        return 0u;
    }
    return shader;
}

GSGlUint GSGlShaders::LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint prog = gl.CreateProgram();
    if (prog == 0u)
    {
        return 0u;
    }

    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);

    GSGlInt linked = 0;
    gl.GetProgramiv(prog, gs_gl_const::kLinkStatus, &linked);
    if (linked == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetProgramiv(prog, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetProgramInfoLog(prog, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Program link failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void GSGlShaders::QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    outLocs.uRtSize = gl.GetUniformLocation(program, "u_rtSize");
    outLocs.uXyOffset = gl.GetUniformLocation(program, "u_xyOffset");
    outLocs.uTexFlags = gl.GetUniformLocation(program, "u_texFlags");
    outLocs.uTexFunc = gl.GetUniformLocation(program, "u_texFunc");
    outLocs.uAlphaTest = gl.GetUniformLocation(program, "u_alphaTest");
    outLocs.uMiscFlags = gl.GetUniformLocation(program, "u_miscFlags");
    outLocs.uFogAndZ = gl.GetUniformLocation(program, "u_fogAndZ");
    outLocs.uFrameInfo = gl.GetUniformLocation(program, "u_frameInfo");
    outLocs.uTex0 = gl.GetUniformLocation(program, "u_tex0");
    outLocs.uClutTex = gl.GetUniformLocation(program, "u_clutTex");
    outLocs.uClutOffset = gl.GetUniformLocation(program, "u_clutOffset");
}

bool GSGlShaders::LoadOptionalOverrideFile(const std::string &dir,
                                           const char *filename,
                                           std::string &outText) const
{
    const std::string fullPath = dir + "/" + filename;
    std::ifstream ifs(fullPath, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return !outText.empty();
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h -----
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    // 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;

    // 环形 VBO 总容量（MiB），解析时 clamp 到 [2, 16] 且向上取 2 的幂
    uint32_t ringBufferMiB = 4u;

    // 单批最大顶点数，解析时 clamp 到 [300, 65532] 且向下取 3 的倍数
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；置 0 退回同步读回用于排障对照）
    bool enablePboReadback = true;

    // [待实测 / 未验证路径，默认 OFF] 上一帧 PBO 围栏未就绪时直接复用旧帧避免等待
    bool pboNonBlocking = false;

    // [默认 OFF] env: PS2X_GL_PBO_CROSS_SOURCE_SYNC=1
    // pboNonBlocking=true 且发生跨源 FBP 切换时，是否对新源首帧强制阻塞收割本帧 PBO；
    // 默认 0 走保守回退：跨源切帧先拉回显示区脏页再由 CPU 产出并回填权威 sourceFbp，零错帧零漏绘。
    bool pboCrossSourceBlockingHarvest = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage；实测未证明正收益前不翻默认
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 需核实仓库内 GSCpuBackend 的 GSZbufReg::zmask 位极性后方可开启
    bool enableDepthTest = false;

    // [默认 OFF] GL 3.3 Core 双源混合（index=0 写未缩放 Alpha，index=1 供 GL_SRC1_ALPHA 2x 混合）；
    // 关闭时 CT32 写 Alpha 的 SrcAlpha* 混合保序回退 CPU，确保目的 Alpha 不被翻倍破坏。
    bool enableDualSourceBlend = false;

    // [默认 0=呈现 alpha 归一化] PS2X_GL_PRESENT_KEEP_ALPHA=1 时保留 PBO 原始 alpha，
    // 用于 alpha 混合/双源输出契约测试；默认 0 与 GSCpuBackend 单 CRT 呈现一致（显示帧 alpha=255）。
    bool presentKeepRawAlpha = false;

    // [默认 OFF] 排障回退开关：置 1 时 RT host 脏页同步退回整张 RT 上传（仅在 RT 无 GPU 脏页时安全）
    bool enableFullRtHostSync = false;

    // [默认 0=不淘汰] 可选纹理缓存 LRU 上限（directTexCache_ / paletteTexCache_ 各自上限，设 >=64 启用）
    uint32_t maxCachedTextures = 0u;

    // 诊断开关默认 OFF；关闭时热路径仅做单次 bool 读 + 预测分支，不做字符串扫描
    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;

    // 故障注入探测钩子（PS2X_GL_FAIL_TEST=none|context|shaders|runtime_loss），默认关闭
    GSGlFailTest failTest = GSGlFailTest::None;

    // 可选外部 GLSL 覆盖目录（PS2X_GL_SHADER_DIR）；为空时使用内嵌着色器源码
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp -----
#include "runtime/gs/glhw/gs_gl_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace
{
std::string ToLowerAscii(const std::string &in)
{
    std::string out = in;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool GetEnvStr(const char *name, std::string &out)
{
    out.clear();
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return false;
    }
    out.assign(buf);
    std::free(buf);
    return !out.empty();
#else
    const char *v = std::getenv(name);
    if (v == nullptr || v[0] == '\0')
    {
        return false;
    }
    out.assign(v);
    return true;
#endif
}

bool GetEnvBool(const char *name, bool defaultVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    const std::string lower = ToLowerAscii(s);
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off")
    {
        return false;
    }
    return defaultVal;
}

uint32_t GetEnvU32(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
    {
        return defaultVal;
    }
    const uint32_t v = static_cast<uint32_t>(parsed);
    return std::clamp(v, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
{
    if (v <= 1u)
    {
        return 1u;
    }
    --v;
    v |= v >> 1u;
    v |= v >> 2u;
    v |= v >> 4u;
    v |= v >> 8u;
    v |= v >> 16u;
    return v + 1u;
}
} // namespace

GSGlConfig LoadGSGlConfigFromEnv()
{
    GSGlConfig cfg{};

    std::string pathStr;
    if (GetEnvStr("PS2X_GL_PATH", pathStr))
    {
        const std::string lower = ToLowerAscii(pathStr);
        if (lower == "auto")
        {
            cfg.requestedPath = GSGlPathMode::Auto;
        }
        else if (lower == "image43")
        {
            cfg.requestedPath = GSGlPathMode::Image43;
        }
        else
        {
            cfg.requestedPath = GSGlPathMode::Fbo33;
        }
    }

    const uint32_t ringMiB = GetEnvU32("PS2X_GL_RING_MB", 4u, 2u, 16u);
    cfg.ringBufferMiB = std::min(16u, RoundUpPow2(ringMiB));

    const uint32_t maxVerts = GetEnvU32("PS2X_GL_MAX_BATCH_VERTS", 12288u, 300u, 65532u);
    cfg.maxBatchVertices = (maxVerts / 3u) * 3u;

    cfg.enablePboReadback = GetEnvBool("PS2X_GL_PBO_READBACK", true);
    cfg.pboNonBlocking = GetEnvBool("PS2X_GL_PBO_NONBLOCK", false);
    cfg.pboCrossSourceBlockingHarvest = GetEnvBool("PS2X_GL_PBO_CROSS_SOURCE_SYNC", false);
    cfg.enablePersistentRing = GetEnvBool("PS2X_GL_PERSISTENT_RING", false);
    cfg.enableDepthTest = GetEnvBool("PS2X_GL_ENABLE_DEPTH", false);

    // 新增开关默认全部 OFF，保持保守回退口径
    cfg.enableDualSourceBlend = GetEnvBool("PS2X_GL_DUAL_SRC_BLEND", false);
    cfg.enableFullRtHostSync = GetEnvBool("PS2X_GL_FULL_RT_SYNC", false);
    // round11 Q1/Q2：默认归一化显示 alpha；置 1 保留 PBO 原始 alpha（alpha 混合契约测试）
    cfg.presentKeepRawAlpha = GetEnvBool("PS2X_GL_PRESENT_KEEP_ALPHA", false);
    const uint32_t maxTex = GetEnvU32("PS2X_GL_MAX_TEX_CACHE", 0u, 0u, 4096u);
    cfg.maxCachedTextures = (maxTex >= 64u) ? maxTex : 0u;

    cfg.enableDiagnostics = GetEnvBool("PS2X_GL_DIAG", false) || GetEnvBool("PS2X_GL_DEBUG", false);
    cfg.diagnosticsIntervalFrames = GetEnvU32("PS2X_GL_DIAG_INTERVAL", 120u, 10u, 3600u);

    std::string failStr;
    if (GetEnvStr("PS2X_GL_FAIL_TEST", failStr))
    {
        const std::string lower = ToLowerAscii(failStr);
        if (lower == "context")
        {
            cfg.failTest = GSGlFailTest::Context;
        }
        else if (lower == "shaders")
        {
            cfg.failTest = GSGlFailTest::Shaders;
        }
        else if (lower == "runtime_loss")
        {
            cfg.failTest = GSGlFailTest::RuntimeLoss;
        }
    }

    GetEnvStr("PS2X_GL_SHADER_DIR", cfg.shaderOverrideDir);
    return cfg;
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round11/code_q1/manifest_extract.txt -----
q_01_1_1_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 122B
q_02_1_1_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 2787B
q_03_1_1_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 384B
q_04_1_1_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 5508B
q_05_1_1_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 2478B
q_06_1_2_ps2xRuntime_src_lib_gs_glhw_gs_g.cpp <- inline reply_01.md | 1.2 `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` | 3196B
q_07_三_dx11_work_03_impl_smoke_gl_b1_b8_s.cpp <- inline reply_01.md | 三、`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 增量补丁（仅修真实调用/构造缺陷，不改期望值） | 826B
q_08_三_dx11_work_03_impl_smoke_gl_b1_b8_s.cpp <- inline reply_01.md | 三、`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 增量补丁（仅修真实调用/构造缺陷，不改期望值） | 5094B
q_09_三_dx11_work_03_impl_smoke_gl_b1_b8_s.cpp <- inline reply_01.md | 三、`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 增量补丁（仅修真实调用/构造缺陷，不改期望值） | 3542B
q_10_四_落地核验与编译_运行命令_所有结果均标_待真机实测.txt <- inline reply_01.md | 四、落地核验与编译/运行命令（所有结果均标「待真机实测」） | 313B
q_11_四_落地核验与编译_运行命令_所有结果均标_待真机实测.txt <- inline reply_01.md | 四、落地核验与编译/运行命令（所有结果均标「待真机实测」） | 193B
q_12_四_落地核验与编译_运行命令_所有结果均标_待真机实测.txt <- inline reply_01.md | 四、落地核验与编译/运行命令（所有结果均标「待真机实测」） | 76B
----- END FILE -----


----- FILE: dx11_work/02_agx/round11/code_q2/manifest_extract.txt -----
q_01_1_2_补丁_gs_gl_vram_h_新增只读查找声明.cpp <- inline reply_02.md | 1.2 补丁：`gs_gl_vram.h`（新增只读查找声明） | 339B
q_02_1_3_补丁_gs_gl_vram_cpp_实现_FindRenderT.cpp <- inline reply_02.md | 1.3 补丁：`gs_gl_vram.cpp`（实现 `FindRenderTarget` + 修正 `AcquireRenderTarget` 新建/扩容脏页初始化） | 3273B
q_03_1_4_补丁_gs_gl_hw_backend_cpp_完整替换_GSG.cpp <- inline reply_02_02r.md | 1.4 补丁：`gs_gl_hw_backend.cpp`（完整替换 `GSGlHwBackend::Present`） | 6361B
q_04_2_2_配置字段与环境变量落点_确认默认_0.cpp <- inline reply_02_02r.md | 2.2 配置字段与环境变量落点（确认默认 `0`） | 176B
q_05_2_2_配置字段与环境变量落点_确认默认_0.cpp <- inline reply_02_02r.md | 2.2 配置字段与环境变量落点（确认默认 `0`） | 121B
q_06_2_3_补丁_gs_gl_shaders_h_gs_gl_shaders.cpp <- inline reply_02_02r.md | 2.3 补丁：`gs_gl_shaders.h` & `gs_gl_shaders.cpp`（定点 `blendA` + 编译失败降级单源） | 144B
q_07_2_3_补丁_gs_gl_shaders_h_gs_gl_shaders.cpp <- inline reply_02_02r.md | 2.3 补丁：`gs_gl_shaders.h` & `gs_gl_shaders.cpp`（定点 `blendA` + 编译失败降级单源） | 1001B
q_08_2_3_补丁_gs_gl_shaders_h_gs_gl_shaders.cpp <- inline reply_02_02r.md | 2.3 补丁：`gs_gl_shaders.h` & `gs_gl_shaders.cpp`（定点 `blendA` + 编译失败降级单源） | 6833B
q_09_2_4_补丁_gs_gl_state_h_gs_gl_state_cpp.cpp <- inline reply_02_02r.md | 2.4 补丁：`gs_gl_state.h`、`gs_gl_state.cpp` & `gs_gl_hw_backend.cpp`（修正 `0x88FB` + 完整 `EvaluateGlBatch` + `Submit` 透传） | 366B
q_10_2_4_补丁_gs_gl_state_h_gs_gl_state_cpp.cpp <- inline reply_02_02r.md | 2.4 补丁：`gs_gl_state.h`、`gs_gl_state.cpp` & `gs_gl_hw_backend.cpp`（修正 `0x88FB` + 完整 `EvaluateGlBatch` + `Submit` 透传） | 263B
q_11_2_4_补丁_gs_gl_state_h_gs_gl_state_cpp.cpp <- inline reply_02_02r.md | 2.4 补丁：`gs_gl_state.h`、`gs_gl_state.cpp` & `gs_gl_hw_backend.cpp`（修正 `0x88FB` + 完整 `EvaluateGlBatch` + `Submit` 透传） | 12323B
q_12_2_4_补丁_gs_gl_state_h_gs_gl_state_cpp.cpp <- inline reply_02_02r.md | 2.4 补丁：`gs_gl_state.h`、`gs_gl_state.cpp` & `gs_gl_hw_backend.cpp`（修正 `0x88FB` + 完整 `EvaluateGlBatch` + `Submit` 透传） | 2884B
q_13_3_1_gl_b1_b8_selfcheck_cpp_增量_仅修开关读取.cpp <- inline reply_02_02r.md | 3.1 `gl_b1_b8_selfcheck.cpp` 增量（仅修开关读取与同步卫生，不改断言/阈值） | 3479B
q_14_3_2_编译运行命令_PowerShell.txt <- inline reply_02_02r.md | 3.2 编译运行命令（PowerShell） | 335B
q_15_3_3_预期日志与真机待复测项_不预宣称_PASS.txt <- inline reply_02_02r.md | 3.3 预期日志与真机待复测项（不预宣称 PASS） | 214B
q_16_3_3_预期日志与真机待复测项_不预宣称_PASS.txt <- inline reply_02_02r.md | 3.3 预期日志与真机待复测项（不预宣称 PASS） | 214B
----- END FILE -----

