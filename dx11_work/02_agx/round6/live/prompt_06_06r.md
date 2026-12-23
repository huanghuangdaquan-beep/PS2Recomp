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


# 续问（Q6）：上一条回复在"① 新建 V2 着色器完整文件"的 `gs_v2_common.hlsl` 内 `V2Addr32Swizzle(...)` 函数签名处中断（HLSL 未完），②③④⑤ 节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- 总裁决；① 48B 顶点布局 `GSDx11BatchVertexV2`、80B 批常量 `GSDx11BatchCbV2` + 64B 纹理常量 `GSDx11TexSampleCbV2`、SRV/UAV 槽位隔离表、FL11_1/HD4400 布局限制与退回 56B/416B 判据；V2 着色器 `gs_v2_common.hlsl` 起头（线性占位地址函数已给，32 位 swizzle 函数未完）。

请补齐以下内容，不省略 include/成员/常量/注释：

1. **续完 V2 着色器**：从 `V2Addr32Swizzle` 继续，给完整 `gs_v2_common.hlsl`，并补齐 V2 VS / PS 完整文件（`=== FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_vs.hlsl ===`、`gs_v2_ps.hlsl` 或标明落点）；顶点输入布局、CB 绑定、槽位分配与 ① 隔离表一致；与现有着色器共存，按开关分派。
2. **② 状态键 BatchKey 全集**：按 R2-30 列全（fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子 ta0/ta1/aem/tex 配置 tbp0/tbw/psm/tw/th/tcc/tfx/clutSlot/drawClutEpoch）；逐项标注当前 eval/backend 取值来源与类型；BatchKey 结构（位打包/哈希/相等判定）完整实现；`clutSlot`/`drawClutEpoch` 必须入键，杜绝跨 CLUT 误合批；key 缺字段保守拆批；同态批拆分规则（状态/CLUT/纹理页/bbox 冲突）。
3. **③ batcher 槽位分配与提交路径**：V2 后端成员挂载点（`gs_dx11_backend.h/.cpp`）；VB/IB/CB、实例化静态 IB；开关 `useBatcherV2`/`useBatcherV2SpriteIb`/`useBatcherV2UavInst` 默认 0；UAV 软路径三条提交（STRIP/FAN/SPRITE→LIST 展开、独立三角 VB `Draw(3*N)`、实例化盒静态 IB + `DrawIndexedInstanced` 含 StartInstanceLocation）；冲突拆批兜底；FL11_1/HD4400 实例化可用性核对与不支持时回退判据。
4. **④ 既有修复兼容**：显式保留接入 R6-1 单位换算、Q1 设备丢失、Q2 CLUT 校验与 `InvalidateVramCache`、`nullSrvs[4]={}` 栈越界修复、`tbw<2` 页宽对齐；新 config 字段定义、env 名、默认值、读取落点（`gs_dx11_config.cpp`/`.h`）；开关=0 走旧提交路径，旧行为零改动。
5. **⑤ 验收与风险**：avgBatch/Draw 次数目标区间为待实测不预设数字；跨 CLUT 不误合批、状态键不全拆批、HD4400 无 TDR/DeviceLost；WARP+HD4400 双端退出码 0；布局/槽位错位致 SLOTID 恒 0、状态键不全串扰、实例化弱驱动回退等风险与回退判据。

交付格式不变：完整文件 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`hlsl`）；函数级补丁标明落点与完整函数体；新路径默认关；禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化。请一次性输出到结束，不要中途停止。
