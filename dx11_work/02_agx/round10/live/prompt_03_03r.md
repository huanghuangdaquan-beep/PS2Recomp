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


# 续问（round10 Q3，承接上一条截断回复）

上一条回复在第 3 点「**D9（DX…**」处截断（仅 557 tok，未给任何代码围栏）。请**从截断点继续**，先补完第 3 点 D9 裁决，然后按下列清单给完整可编译代码（完整文件 `=== FILE: ps2xRuntime/... ===` 围栏，函数级补丁给完整函数体；不省略 include/成员；围栏成对闭合）。不要重述已给的 S2/S3 裁决结论。

### ① S2 最小分派/查表层（完整补丁 + headless 断言）
- 新增文件/类：`EeFastDispatchTable`（直映 4096 槽、键 4 字节对齐 EE PC、代数失效 O(1)）；给出头文件与实现完整内容。
- 接入 HEAD 真实链路：`PS2Runtime::lookupFunction/hasFunction/replaceFunction/notifyEeCodeModified`、`dispatchGuestBranch`、`EeScheduler::run`；查询顺序 promoted artifact → 新分派表 → 现有稠密表；未命中/守卫拒绝回退基线并 `RecordBlockFallback`；SMC 代码页写/SYNCI 失效清槽挂接点按 HEAD 现有 `NotifyCodeInvalidated`/`markSmcDirty` 口径。
- 开关复用 `ee_recomp_config.h` 现有 `fastDispatch`（env `PS2X_RECOMP_FAST_DISPATCH`，默认 0），受 `RecompRuntimeGate::eeKillSwitch` 熔断；关时热路径不查表、与 HEAD 逐项等价；中断/异常态(EXL)/COP0/延迟槽守卫沿用现有判据。
- headless 断言：空表查找回退基线、插入后命中、开关关时不查表、失效清槽；给编译/运行命令。

### ② S3 `ps2_vu1_core` 成员与签名补全 + native 槽接入
- 按你上一条裁决的嵌套 Pimpl `NativeState`（定义在 `ps2_vu1_core.cpp`，避免与 `ps2_vu1.h` 循环 include）：补 `m_nativeBlockCache`、`m_microCodeGeneration`、`m_vuData`、`m_nativeInFlight(atomic<bool>)`、`m_undoLog(Vu1QwordUndoLog)`、`m_nativeStats(Vu1NativeRunStats)`、`m_nativeStickyDisabled`，以及 `ExecuteCompiledPairBridge`、`hasPendingFmacOrDivOrEfuPipeline`、`hasPendingXgkick` 签名。
- UndoLog 严格 HEAD 口径：`BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`；禁止旧 `Reset()`/`Rollback(vuData,dataSize)`。
- 接入 `ps2_vu1_core.cpp:1682-1699` 区域 native 槽：默认 0 `PS2X_VU1_NATIVE`；守卫条件（无管线残余、无分支/XGKICK/停机位/标志读、无 4 拍读写冒险）；命中走 bridge，未命中/编译失败/断言不过立即回退精确解释器；`WriteVu1DataQwordWithUndo` 保证违例/强回放 16KB 数据区+寄存器+管线状态位级无损回滚。
- 必须过 V00–V12b 位级断言；`Vu1NativeRunStats` 哪些进 headless 断言、哪些仅遥测，写明；给编译/运行命令。

### ③ D9 present helper 集成
- 在 HEAD DX11 当前 Present 路径集成 `gs_dx11_present_helper.{h,cpp}` 脚手架；默认 0 开关（如 `PS2X_DX11_PRESENT_HELPER`，env/字段/默认值/读取落点齐全）；关时走原 CPU-delegate 路径；说明当前 HEAD 无线性 RGBA 帧源，helper 一期只做能力封装/自检，不改默认呈现。

### ④ 自检断言与验证命令
每项给断言名称/判定/期望条件、编译命令、离线 smoke 命令；标明可 headless 验证项与待真机复核项。
