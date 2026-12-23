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


# Q2b 续跑（截断续写，RESUMABLE）

上一条回复在 F1 条目 `dest=0xC` 处截断（阶段 RESUMABLE、围栏 0、正文未完成）。请从断点继续，**不要重发已给的「总结裁决」两类根因**（链接库过期 + `LowerSpecial` 漏置 `| 0x3Cu` 与缺 E-bit 停机），直接逐条完成 F1–F9。

每条给：结论（编码错 / 实现错 / 夹具错 / 旧库过期）、正确 ISA 口径、HEAD 落点 file:line、夹具修正或最小补丁片段、可断言期望值。

## 待续写条目

- **F1**：接着 `dest=0xC` 位序说明写完：X/Y/Z/W 位对应、HEAD 提交路径 lane 隔离口径、夹具应断言的 `vf3` 期望值（`(2,2,9,9)` 还是其它）。
- **F2**：MADD 是否写 ACC；三轮后 acc 各 lane 期望值；mac/status 位级布局。
- **F3**：CLIP special 0x1F 正确编码（字段位域 + 24-bit 移位历史口径）；正确机器码构造与 clip 期望值。
- **F5**：MFIR（lower funct2=0x3D）正确 opcode/funct2 编码；`LowerSpecial` 补 `| 0x3Cu` 后的夹具写法；上下校同 VF 碰撞 suppress 保留侧口径。
- **F6**：ITOF0/FTOI0 special 0x10/0x14 正确位域编码；转换口径与期望 vf2/vf3。
- **F7**：ERSQRT/ERCPR/EEXP 正确 lower 编码（含 0x3Cu 直接位）；P 队列写回与延迟；4.0 输入期望 p/vf。
- **F8**：XGKICK 正确 lower 操作码/位域；headless 桩 GS 下守卫状态与 m_vuMemory 边界安全断言。
- **F9**：IBNE/IBEQ 分支回绕掩码与期望 pc；branchDelay/branchPending 口径。
- **F4**：CLIP 红旗/历史位与 FCSET 语义（并入 F3 即可）。

## 交付

- 夹具修正片段（`UpperSpecial/LowerSpecial/UpperWord/LowerWord` 或构造常量）若需要，给完整函数/常量体；解释器未实现的指令明确标 reserved/未实现，不臆造硬件行为。
- 结尾给一张 F1–F9 汇总表：条目 / 根因归类 / 修正落点 / 期望断言值。
