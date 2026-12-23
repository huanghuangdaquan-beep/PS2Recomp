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


# 续问（Q3）：上一条回复在"②6 日常迭代脚本草案 `dev_build_ninja.ps1`"处中断于 `$useSccache = (-`（脚本未完），且 ③ 量化验收口径整节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给结论与片段（不要重复）：
- 方案 A 切 Ninja（独立 `ninja_build` 目录，推荐 #1）；方案 B VS 生成器 target 级 `COMPILE_LAUNCHER` 裁决不通；方案 C VS 保留 + cl shim（次选 #2，`launch-cl.cmd` 必须补 `cl.exe` token）；三方案排序与选型判据已给。
- ②1 只构建目标 exe；②2 PCH/`/Zi`/`/FS`/`/Z7` 口径；②3 并行度与 Unity 批大小；②4 LTO/`/GL`/LTCG 门控；②5 配置项清单已起头。

请补齐以下内容，不要省略注释与完整片段：

1. **续完 ②6 `dev_build_ninja.ps1` 草案**：从被中断的 `$useSccache = ...` 继续，给完整脚本——导入 VS2022 x64 工具链环境、定位 sccache.exe、独立 build 目录 configure（`-G Ninja`、`PS2X_ENABLE_DX11/OPENGL` 口径、launcher 传入）、`cmake --build ... --target ps2EntryRunner -j4`、结束后 `sccache --show-stats` 取样；脚本标注建议落盘 `dx11_work/03_impl/dev_build_ninja.ps1`（不改现有 03_impl 文件）；不删任何既有缓存/工程。
2. **③ 量化验收口径（整节，上一条未输出）**：
   - 确认 sccache 真被调用的判据：`sccache --show-stats` 的 Compile requests / executed / hits / misses / hits rate / Non-cacheable 应出现非零值；给验收步骤（clean TU 触碰 → 首编 miss → 再触同文件应 hit 的预期计数变化）。
   - 计时口径：no-op（0 TU）、单 TU touch 重编+链接、两趟连续同 TU 对照；与现有基线 restore1 10.29s / no-op 4.08s 同口径记录（Stopwatch、exit code、日志路径）。
   - 缓存失效键可靠性：MSVC 头文件路径、编译器版本、`/D` 宏、`/arch`、Unity 批内容变化时 sccache 如何哈希；Non-cacheable 升高时怎么定位（宏/时间戳/绝对路径）。
   - 风险与回退：`PS2X_ENABLE_SCCACHE=OFF` 即不挂 launcher；缓存损坏/命中率异常时只 `--zero-stats` 清计数器、不删缓存文件的处置口径。
3. 若 ②5 配置项清单有遗漏（Ninja/Unity/PCH/LTO/sccache 相关 option 的字段定义、默认值、读取落点），一并补齐。

交付格式不变：CMake 片段标 `cmake`，脚本标 `ps1`/`c`；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点与完整片段；所有新构建开关可关（`PS2X_ENABLE_SCCACHE=OFF` 回退 cl.exe 直连）；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
