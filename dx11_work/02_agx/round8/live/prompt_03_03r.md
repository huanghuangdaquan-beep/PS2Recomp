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


# Q3 续问（承接 c_20961a09907ece58）：补全引擎实现、四处接线、profiling/PGO/L3

上一轮已给出裁决（单一引擎归属 PS2Runtime、销毁顺序、配置项表、`recomp_feedback_config.h` 完整段、`recomp_feedback.h` 开头），但在引擎头文件处被截断，围栏未闭合。请按裁决把剩余部分补全，不要重写已给结论；新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁（标明落点文件/函数/插入替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。

1. **`recomp_feedback.h` / `recomp_feedback.cpp` 完整实现**：续全被截断的引擎类成员与方法；`RecordFrameAndTick/RecordBlockHit/RecordBlockFallback/LookupPromoted/ApplyAction/RevertAction/Reset/NotifyCodeInvalidated/SavePgoProfile/LoadPgoProfileAndSeed/ProfilingSnapshot 采集/后台 worker 线程闭环/LRU 字节淘汰/退化回退`。补齐上一轮指出的 4 个失败点：默认关不占热点表内存（懒分配）、无 LRU 字节上限、缺后台线程 CPU 占用采集、缺离线量化指标。
2. **四处接线完整函数体**（把 round7 片段补成可编译）：
   - EE 分派 `LookupPromoted` 命中走快路径、守卫拒绝记 Fallback 落回基线；
   - EeScheduler 检查点读 `CurrentHotState().eeSliceBudget`；
   - VU1 块完成/回退记 Hit/Fallback；
   - Present 末尾填 `FrameTelemetrySample` 调 `RecordFrameAndTick`，帧边界安全同步白名单开关（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull），compare 模式不放宽 asyncPull。
   标明每处落点（文件、函数、插入位置）；关开关时这些路径不产生额外调用/分配。
3. **引擎成员挂接**：`PS2Runtime` 值成员 `feedbackEngine_` 的声明、Initialize/Reset/Shutdown/设备丢失接线；GS 后端观察指针 `AttachFeedbackEngine(nullptr)` 摘除顺序；env 读取落点。
4. **离线 profiling 方案**：合成 trace/smoke 输出收敛帧数、单帧采集+决策开销 µs（目标 <0.2ms/帧）、后台线程占用（≤一核 10%）、缓存/产物体积（≤2MB）、切换频率上限；A/B 对照与可复现口径；`ProfilingSnapshot` 字段与判通过/失败断言。
5. **L2 离线 PGO**：二进制 schema（magic/version/codeImageHash64/CRC32/负载）、落盘/读取路径与失效回退；编译期符号排序文件导出（MSVC `/ORDER:@` 或 LLD `--symbol-ordering-file`）、分支偏置；运行期 PGO 预热 Candidate。
6. **L3 按需重编设计**：热点触发提升、产物形态（AOT 模板特化/原生块描述符+执行桩）、缓存键与失效、LRU 容量、后台生成与主线程安全点提交、失败回退；与 EE/VU1 快路径守卫/UndoLog 衔接；2C4T/12GB UMA 预算；必须重启不得热切的清单；最小原型接口草案。
7. 若上一轮已有部分实现，标注「已实现，无需改动」避免重复；末尾给完整开关/env 清单（名称、默认值、读取落点、回退动作）。

约束不变：纯 CPU 确定性统计，排除 LLM/神经网络；默认关、无数据/失败回退现状；只调性能开关不改像素/guest 语义；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。
