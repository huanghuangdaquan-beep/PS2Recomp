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

## 11.9 round11b：MPEG 零拷贝池接主线（最小可落子集）

### 11.9.1 落地内容（默认 `PS2X_MPEG_ZERO_COPY=0`，关时逐行走旧转换）

- 备份：`dx11_work/03_impl/backup_round11b_mpeg/`（MPEG.cpp、`ps2_mpeg_frame_pool.{h,cpp}`、`ps2_ffmpeg_config.{h,cpp}`）。
- `ps2_ffmpeg_config`：新增 `mpegAbVerify`（`PS2X_MPEG_AB_VERIFY`，仅在零拷贝开启时生效）与 `mpegPoolCapacity`（`PS2X_MPEG_POOL_CAPACITY`，默认 4，钳制 [2,8]）；`mpegZeroCopy` 仍要求运行期核心 DLL 齐备且默认 false。
- `ps2_mpeg_frame_pool`：固定 `std::array<Slot,4>` 改为可配置 `std::vector<Slot>`；新增 `capacity()`、`framesReleasedOnReset/poolMissFull/poolMissAlloc` 计数、故障注入；缩放与旧 `MpegFfmpegDecoder::convertFrame` 统一为 `SWS_BILINEAR`。原有 RAW8 接口保留。
- `MPEG.cpp`：
  - `MpegDecodedFrame` 增加 `fromZeroCopyPool`（默认 false）。
  - 解码收到 YUV420P/YUVJ420P 且池启用、未满、AVFrame 移动成功时，只写入帧元数据并把像素引用移入环形池；**不立即 sws_scale、不 `av_frame_unref` 已转移的帧**。池满、分配失败、格式不支持或开关关闭时，`m_frame` 保持有效，立即走原 `convertFrame` RGBA 路径。
  - 消费点 `sceMpegGetPicture` 取出帧后调用 `materializeZeroCopyFrame`：用池缓存的 `SwsContext` 写紧凑 RGBA 并置 alpha=0x80；失败时用 decoder 自身 `SwsContext` 再兜底一次；仍失败则输出零 RGB/alpha=0x80 的黑帧并强制 `popFront()`，避免槽位泄漏和 FIFO 错位。
  - `reset()` 无条件 `resetQueue()`，与 `decodedFrames.clear()` 对齐；flush 不提前清空，排空帧仍按 FIFO 消费。
- 自检：`dx11_work/03_impl/smoke/round11b_mpeg_zero_copy_selfcheck.cpp`（由回执 `test_mpeg_zero_copy_ab.cpp` 落地；输出 exe 为 `baseline_build/ps2xRuntime/Release/round11b_mpeg_zero_copy_selfcheck.exe`，因 DLL 探针使用应用目录/系统目录，不在 smoke 目录），编译脚本 `compile_round11b_mpeg_zero_copy.bat`。

### 11.9.2 真实结果

- 编译：`round11b_build_mpeg_runtime.log` **EXIT=0 / 31.4s**；自检链接 `round11b_build_mpeg_selfcheck.log` **EXIT=0 / 8.1s**（首次缺 FFmpeg include，补 `ffmpeg_external/include` 后通过）。
- 运行：`round11b_mpeg_zero_copy_selfcheck_default.txt` **EXIT=0，[ALL PASS]**：
  - 322x242 非对齐 + 64B stride：`maxDiff=0 diffPixels=0`。
  - 24 帧穿 4 槽、8 次满池回退：`pushed=16 popped=16 missFull=8 swsRebuilds=4`，PTS FIFO 与逐像素比较通过。
  - reset：`releasedOnReset=3`；故障注入（push alloc/sws context/scale）与缺 swscale DLL 降级通过。
- 测试中的 `0xCC` 输出哨兵会把 FFmpeg 对非 16 对齐尾列不写入的零值误判为差异；生产消费点与旧路径均由 `vector::resize` 零初始化，故改为与生产一致的零缓冲后逐像素为 0。该差异不是池化缩放误差。
- 回归（新 ps2_runtime 重链；`round11b_selfcheck_reg_*.txt`）：VU 默认与 `PS2X_VU1_NATIVE=1` 均 **128 PASS/0 FAIL**，hash `0x68be8e93b860bb2b`；EE、feedback 4 链、GL hw/gl2/gl3、cpu_present（2.610ms/帧，pixel_match PASS）、gs_compare、FFmpeg 缺库降级均 PASS。
- DX11 默认关：`G_CT16/H_CT16S` 仍 `diff=0/65536 c16Fallback=1 PASS`，F/I PASS；A/B 仍只在既有 `EDGE_COVERAGE=1+TEX_MIRROR_LAYOUT=1` 下全 PASS（`round11b_selfcheck_reg_dx11_edge.txt` EXIT=0）。
- GL B1/B3/B6/B5 数字与 round11 完全一致（B1=10560、B3=82、B6=1830、B5=2500/fallback=1），B7/B4 PASS；本轮未改 GL 算法，等 Q6 回执。

### 11.9.3 仍未闭合（不把离线池测试说成真机端到端）

1. `PS2X_MPEG_AB_VERIFY=1` 的**运行时逐帧 AB 钩子**尚未接进 `sceMpegGetPicture`；当前 A/B 等价覆盖的是池转换、FIFO、容量/故障路径，不是真实 MPEG 码流解码后的整帧写客体内存。
2. 没有真实 MPEG 样本/回放自检，feed→flush→reset 的端到端时序仍需后续码流或现有 MPEG 测试夹具验证。
3. `PS2X_MPEG_PERF_LOG` 的周期性性能日志（q03 的 `maybeEmitMpegPerfLog`/计数器结构）未接；`sceMpegGetPictureRAW8/RAW8xy` 仍为 TODO，RAW8 直通未启用。
4. 因此默认 `PS2X_MPEG_ZERO_COPY=0` 时 `ensureZeroCopyPool()` 返回空、`fromZeroCopyPool` 恒 false，实际解码/转换/写帧路径与 round10c/round11 相同；启用路径目前仅在合成帧和编译/回归层面验证。

## 11.10 round11c：Q6 GL 定向适配 + Q7 MPEG 边界小修

### 11.10.1 落地与备份

- GL 备份：`dx11_work/03_impl/backup_round11c_q6/`（`gs_gl_state.cpp/.h`、`gs_gl_hw_backend.cpp`、`gs_gl_shaders.cpp/.h`、`gl_b1_b8_selfcheck.cpp`）。
- MPEG 备份：`dx11_work/03_impl/backup_round11c_mpeg/`（`MPEG.cpp`、`ps2_mpeg_frame_pool.cpp`）。
- GL 增量：
  - `kGlOneMinusSrc1Alpha` 从误写的 `0x88FA`（`GL_ONE_MINUS_SRC1_COLOR`）改为 `0x88FB`（`GL_ONE_MINUS_SRC1_ALPHA`）。
  - `EvaluateGlBatch` 增加 `dualSourceActive` 入参；仅当运行期真实双源 FS/Program 可用时启用 `GL_SRC1_ALPHA` 路径。`PS2X_GL_DUAL_SRC_BLEND=1` 但 shader 编译/链接失败时自动降级单源 Program，且 `dualSourceActive_` 只在原始双源 Program 链接成功时为 true。
  - 双源 FS 先把输出 alpha 量化为 8-bit 整数，再按 PS2 的 `aByte/128` 计算因子；保留 B5 的 alpha 写回逻辑。
  - 未纹理化且顶点 alpha `>0x80` 的混合批次继续 CPU 回退：PS2 因子可超过 1，而 GL 固定功能/双源输出会饱和，不能逐像素等价。
  - CLUT 解码改走 `GSMem::ReadCT32/ReadCT16/ReadCT16S`，并按 CSM1 T8/T4 与 CSM2 坐标规则处理；`WriteVram` 对挂起批次的纹理页、CLUT 页和单像素写页做交集冲刷，增加 `vramWriteEpoch_` 失效。
  - 自检 `MakePresentReq` 补 `dispfb1`；`CompareFrames` 增加默认关闭的 `PS2X_GL_DUMP_DIFF=1` 分类（`oneLsb/edgeZeroVsNonZero/other`），未改任何 PASS 条件或期望值。
- MPEG 增量：
  - `receiveFrames` 在 `av_frame_move_ref` 前捕获 `repeat_pict`，修复入池后恒为 0 的时序问题。
  - feed 失败重置 decoder 前，按 FIFO 将 `decodedFrames` 中仍带 `fromZeroCopyPool` 的帧物化；无效尺寸、`vector` 分配异常时也弹出对应池槽，避免 FIFO 错位。
  - 零拷贝池满时，`mpegDemuxBackpressured` 额外感知 `isZeroCopyPoolFull()`，不改变既有 `kMaxDecodedPicturesAhead=8` 语义。
  - 帧池在 `PS2X_MPEG_ZERO_COPY=0` 或核心 DLL 不可用时不再预分配 `AVFrame` 壳体；`pushDecodedFrame` 拦截空 `data[0]`/非正尺寸，`convertFrontToRgba32` 校验 `occupied && data[0]`，`popFront` 清零 PTS/DTS 与 occupied。
  - 未接 Q7 中更重的运行时逐帧 AB 钩子、`PS2X_MPEG_PERF_LOG` 周期输出和 RAW8；RAW8 仍保持 `TODO_NAMED`。

### 11.10.2 GL 实测（同一 `ps2_runtime` + 重链自检）

编译：runtime 首次 **10.550s**；修复 GLSL `static_cast`/vertex shader 生命周期问题后 runtime+selfcheck 合计 **10.804s**（`round11c_build_runtime*.log`、`round11c_build_gl_selfcheck*.log`）。

| 用例 | 默认 `DUAL=0,KEEP=0` | `DUAL=1,KEEP=0` | `KEEP_ALPHA=1` 旧归一化关闭对照 |
|---|---:|---:|---:|
| B1_B2 | **diff=8528**；首差 `(64,0)` CPU `33,22,11,FF` vs GL `00,00,00,FF`；readvram `0xFFE04020 vs 0xFF112233`；分类 `edgeZeroVsNonZero=8528` | 同默认，**8528** | **65536**，首差 `(0,0)` CPU `00,00,00,FF` vs GL `00,00,00,00`（旧 alpha 行为复现） |
| B3 | **82**，首差 `(151,141)` CPU `FE,28,28,FF` vs GL `FF,28,28,FF`；分类 **82 个均为 1-LSB** | 同默认，**82** | **65536**，alpha 差异主导 |
| B6 | **1830**，首差 `(79,20)` CPU `FF,00,00,FF` vs GL `00,FF,00,FF`；分类 `edgeZeroVsNonZero=1770/other=60` | 同默认，**1830** | **98304**，alpha 差异主导 |
| B5_B8 | **diff=0**，`dstAlpha=0x40 fixR=200 fallback=1`，用例 PASS | **diff=0**，`dstAlpha=0x40 fixR=200 fallback=1`，用例 PASS | diff=0、`fallback=1`，用例 PASS |

日志：`round11c_selfcheck_gl_default2.txt`、`round11c_selfcheck_gl_dual1_2.txt`、`round11c_selfcheck_gl_keepalpha1_final.txt`、逐像素分类 `round11c_gl_dump_default.txt`。

**未达成“B1/B3/B6 全 0、DUAL=1 fallback=0”的验收口径，也未通过改断言凑数。** 已证实：

1. B1 从 10560 降到 8528、首差从 `(128,0)` 移到 `(64,0)`，说明 `dispfb1` 与页交集冲刷有真实效果；但 CPU/GL 对同一非零 FBP/纹理/CLUT 数据仍有大片源纹理未命中或写后失效，`ReadVram` 也仍不一致。Q6 中“CPU 写后缓存失效”没有可直接套用的独立补丁，需继续核对 CPU `WriteVram/ReadVram` 缓存与纹理上传 epoch。
2. B3 的 82 像素全部是内部/边缘颜色 1-LSB，不是大面积错色；但当前不能安全断言应改 CPU 截断还是 GL 舍入。Q6 未给 CPU 侧定点舍入补丁，盲改 Gouraud/alpha 混合可能影响 `cpu_present` 与真机精度。
3. B6 的 1830 个像素中 1770 个属于“一边黑/一边非黑”的几何覆盖边界、60 个为其他颜色差异；首差仍是红绿通道互换的几何/顶点归属现象。Q6 明确建议优先查 CPU TRISTRIP 奇片 provoking vertex，本轮未取得可验证的 CPU 最小修复，因此未盲改 GL。
4. B5 的 `fallback=1` 来自 Q6 明确裁决的 `FIX=0xC0>128` 源 alpha 系数超限保护；在当前双源定点 shader 下硬件输出仍会饱和。因此该计数不能按“DUAL=1 必须为 0”通过改断言或删除保护来伪造；若要消除，需要先证明对应 PS2 混合公式在该输入下的合法定点行为并补 CPU/GL 等价实现。

### 11.10.3 MPEG 复测

- 编译：`round11c_build_mpeg.log` **EXIT=0 / 13.138s**；现有 A/B 自检链接 `round11c_build_mpeg_selfcheck.log` **EXIT=0 / 4.791s**。
- 运行：`round11c_mpeg_zero_copy_selfcheck.txt` **EXIT=0 / [ALL PASS]**：`322x242 maxDiff=0 diffPixels=0`；24 帧穿 4 槽 `pushed=16 popped=16 missFull=8 swsRebuilds=4`；reset `releasedOnReset=3`；故障/缺 DLL 降级 PASS。
- Q7 恢复的独立测试：
  - 已复制为 `smoke/test_mpeg_zero_copy_ab.cpp` 与 `compile_mpeg_zero_copy_ab_q7.bat`（编译 EXIT=0，`round11c_build_mpeg_q7ab.log`）。
  - Layer1 离线状态机：`round11c_mpeg_q7ab_test_mpeg_zero_copy_ab_offline.txt` **EXIT=0 PASS**。
  - Layer2 真机 FFmpeg 层在 `PS2X_MPEG_ZERO_COPY=1/PS2X_MPEG_AB_VERIFY=1` 下运行到合成 YUV 逐像素断言（`round11c_mpeg_q7ab_ffmpeg_zero1.txt`，EXIT=`0xC0000409`）。该断言与 round11b 已定位的非对齐尾列/测试缓冲初始化问题同类：Q7 独立测试使用 `0xCC` 填充，而生产 `vector::resize` 为零初始化；本轮未放宽或修改其断言。生产路径自身的零缓冲 A/B 自检仍为 0 差异。

### 11.10.4 回归

运行时间均为进程墙钟；日志前缀 `round11c_reg_`：

- VU 默认与 `PS2X_VU1_NATIVE=1`：均 `STATUS: PASS (failures=0)`，末例 hash `0x68be8e93b860bb2b`（`vu.txt`、`vu_native1.txt`）。
- EE：PASS failures=0；feedback：`all 4 chains verified`。
- GL：`gl_hw`、`gl2`、`gl3` 均 EXIT=0；`gl3` 的 PBO、Mixed-Pull、NonZero-Base、Strip-4v、Sprite-2v 均 PASS。
- `cpu_present`：30 帧、`3.252ms/帧`、`pixel_match=PASS`。
- `gs_compare`：A/B/C/D/I 等用例 PASS；C_ABE 为既有合法 CPU fallback，`diff=0`。
- DX11 默认关：EXIT=4，仍是既有 A/B opt-in 边覆盖/镜像项；C/D/E/F/G/H/I PASS，其中 G/H `diff=0/65536 c16Fallback=1`。日志 `dx11_default.txt`。本轮未改 DX11 代码，未把 EDGE+MIRROR 实验组合计为默认 PASS。
- MPEG 默认开关为 0；未发生开关默认值或 CPU/手写路径行为翻转。

### 11.10.5 仍未解决

1. GL B1 的非零 FBP/CLUT/WriteVram 缓存一致性、B3 定点舍入归属、B6 奇片几何/provoking vertex 仍需下一轮针对 CPU 后端的最小补丁与逐像素真机/dump 验证；本轮不宣称四组清零。
2. B5 高源 alpha 的 CPU 回退在数值上合法；若产品口径要求 `fallback=0`，必须先给出超过 1 的 PS2 alpha 混合定点实现，不能通过断言或伪造计数满足。
3. MPEG 真实码流端到端、运行时逐帧 AB 钩子、`PS2X_MPEG_PERF_LOG`、RAW8/RAW8xy 仍未闭合；Q7 Layer2 的 `0xCC` 合成测试断言需由回执方确认是否改为生产一致的零初始化，本轮未改断言。
