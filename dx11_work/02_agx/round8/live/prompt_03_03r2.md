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


# Q3 二次续问（承接 c_20961a09907ece58）：补完 cpp 剩余方法 + 四处接线 + profiling/PGO/L3

上一轮 `recomp_feedback.h` 已完整，`recomp_feedback.cpp` 在 `ApplyAction`/`isAction` 处截断；后续四处接线、profiling、L2 PGO、L3 设计尚未交付。请继续，**避免重复已给的头文件与配置段**，新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁，给完整函数体/完整替换片段，不省略 include/成员/注释。

1. **补完 `recomp_feedback.cpp` 剩余方法**：`ApplyAction/TryApplyHotSwitch/RevertAction`、`RecordFrameAndTick/LastWindowAggregate`、`RecordBlockHit/RecordBlockFallback/LookupPromoted`、`enqueuePromotionRequest/workerThreadMain/CommitReadyPromotionsOnMainThread`、`evictLruPromotedIfNeeded`、`SavePgoProfile/LoadPgoProfileAndSeed`、`CaptureProfilingSnapshot`、`Reset/NotifyCodeInvalidated`。默认关懒分配；线程安全点交接；LRU 字节淘汰；退化回退。
2. **四处接线完整函数体**（标明落点文件/函数/插入位置）：EE 分派 LookupPromoted 命中/回退；EeScheduler 切片预算；VU1 Hit/Fallback；Present 遥测 + 白名单热切同步。关开关时零额外调用/分配。
3. **PS2Runtime 成员挂接**：`feedbackEngine_` 值成员声明、Initialize/Reset/Shutdown/设备丢失；GS 后端观察指针 `AttachFeedbackEngine` 摘除顺序；env 读取落点。
4. **离线 profiling**：`ProfilingSnapshot` 字段采集口径（收敛帧数、单帧采集+决策 µs、后台线程单核占用 ≤10%、产物 ≤2MB、切换频率）；合成 trace/smoke 断言判据；A/B 可复现口径。
5. **L2 PGO**：二进制头 48B（magic/version/codeImageHash64/CRC32）与负载；落盘/读取/失效回退；符号排序文件导出（MSVC `/ORDER:@` / LLD `--symbol-ordering-file`）与分支偏置；运行期预热 Candidate。
6. **L3 按需重编设计**：触发提升条件、产物形态（AOT 模板特化/原生块描述符+执行桩）、缓存键与失效、LRU 容量、后台生成与主线程安全点提交、失败回退；与 EE/VU1 守卫/UndoLog 衔接；2C4T/12GB UMA 预算；必须重启不得热切清单；最小原型接口草案。
7. 已实现部分标注「已实现，无需改动」；末尾给完整开关/env 清单（名称、默认值、读取落点、回退动作）。

约束：纯 CPU 确定性统计，排除 LLM/神经网络；默认关、失败回退现状；只调性能开关不改像素/语义；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。
