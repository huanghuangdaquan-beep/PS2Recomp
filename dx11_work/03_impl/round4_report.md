# round4 收尾报告（ps2recomp / feat/dx11-gs-backend）

基线 HEAD：`80895f9`（round6 已提交）。本轮范围：剩余"能实测的接线项"——CPU 脏行 Present 复用、AVX2 探针、glhw 拓扑展开、CPU↔glhw 回放对比、四配置增量编译与全量自检。
硬约束遵守：不删任何既有文件/代码/产物；不清缓存、不 `--clean-first`；报告/日志/计时用 round4 新名；git 只 add 明确路径；不入库 build/二进制/`01_experience`/`02_agx`/`agx_review`/`*.obj`/`smoke/shaders/`。

## 1. 逐项状态（已修 / 部分 / 未做 + 文件:行 + 自检证据）

### 任务 1 — CPU 脏行 Present 行级复用：**部分**（簿记已接线；生产 Present 复用切换被架构卡点，列入下一轮）
- 已落地：脏行簿记 `GSCpuDirtyPresentCache`（`ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h`）在 Submit / ClearFramebuffer / UploadImage / Local→Local 写路径标脏（round6 R6-6 已修：扣 xyoffset、floor/ceil、scissor 裁剪、块单位 base）。
- 本轮新增 harness 微基准 `smoke/cpu_present_selfcheck.cpp`（编译 `compile_cpu_present.bat`）：同一 4MiB vram 交替"全幅红三角 / 小蓝三角"，对比整帧解码与脏行复用重建，逐像素断言一致，并测量耗时与转换字节数。
- 实测（`round4_selfcheck_cpu_present.txt`，i3-4170）：
  - AVX2 probe：supported（探针含 OSXSAVE + XGETBV(0)&0x6==0x6 + CPUID.7 EBX bit5，见任务 2）。
  - frames=30；整帧解码字节 7,864,320；复用仅解码脏行 593,920（占整帧 **7.6%**）；命中缓存行 7,008,256 B；整帧 Present ≈ 3.327 ms/frame；`pixel_match=PASS`。
- **未做（卡点）**：生产 `GSCpuBackend::Present` 经 `thread_local GSCpuBackend snapshotBackend`，每帧 `Initialize → ResetUnlocked → InvalidateAll` 清空脏行簿记；live backend 记录的脏行掩码没有传递到 snapshot backend，跨帧解码缓存被清空。因此本轮**未**把 Present 解码路径切到脏行复用，`PS2X_CPU_DIRTY_PRESENT` 保持默认 **0**（旧整帧路径）。要真正接线需重构：解码像素缓存与脏行掩码脱离 Initialize reset，并在 Present 时把 live 后端脏行投影到显示帧。列入下一轮。
- 证据：`round4_selfcheck_cpu_present.txt`（exit 0，pixel_match=PASS）。

### 任务 2 — AVX2 span 填充 opt-in：**部分**（探针 + 回退齐备；热路径未接入）
- 探针 `ProbeCpuAvx2Support()`（`ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h:60-103`）：先验 OSXSAVE(CPUID.1 ECX bit27) + AVX(bit28)，再 `XGETBV(0)&0x6==0x6`，最后 CPUID.7(0) EBX bit5(AVX2)；AVX1-only 或 OS 无 YMM save 直接返回 false，防 SIGILL。
- 端口填充 `FillCt32Span32(dst,count,rgba,enableAvx2)`（同文件 :172-191）：仅在 `PS2X_COMPILED_WITH_AVX2` 且 `enableAvx2` 时走 `_mm256_set1_epi32` 8 元素块，尾部标量回退；宏未定义时整段编译为标量。
- **未做**：未在栅格水平 span 填充热路径调用 `FillCt32Span32`；`m_cpuAvx2` 仅在 Initialize 探测。未全局加 `/arch:AVX2`（避免非 AVX2 机器崩溃）。MSVC 无 GCC 式函数级 `target` 属性，要上热路径需单独编译单元（`/arch:AVX2`）+ 运行时函数指针分派；本轮按任务允许保持"仅探针不改热路径"。i3-4170 实测 scalar vs avx2 开关差异：**N/A**（热路径未接，探针报告 supported）。
- 证据：`round4_selfcheck_cpu_present.txt` 首行 `AVX2 probe: supported`。

### 任务 3 — glhw 拓扑展开（strip/fan/SPRITE → GL_TRIANGLES）：**完成**
- 改动 `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp`：
  - 准入（:299-339）：TRIANGLE 恒放行；`TRISTRIP/TRIFAN/SPRITE` 仅在 env `PS2X_GL_TOPO_EXPAND` 非 0（默认开）时放行，`=0/false` 回退旧行为（其余类型 `UnsupportedPrimType`）。顶点数校验：SPRITE 必须 2；STRIP/FAN 必须 3 或 4；TRIANGLE 必须 3；不符 `InvalidVertexCount`。
  - 展开段（:536-599）：SPRITE 两顶点 → tl/tr/br/bl 两三角 6 顶点；STRIP `(0,1,2)` + 第二片 `(2,1,3)`；FAN `(0,1,2)` + 第二片 `(0,2,3)`；TRIANGLE 3 顶点。`expandedVertCount=expIdx`，上限 6（超出保序回退 CPU）。
  - bbox 循环 `vCount = batch.vertexCount`（:421），不再用 `isSprite?2:3`；cull 已禁用，绕序不影响可见性。
- 头文件 `ps2xRuntime/include/runtime/gs/gs_types.h:252-257`：`GSPrimitiveBatch::vertices` 容量由 `std::array<GSVertex,3>` 放宽到 `8`（生产前端 `buildDrawBatch` 仍 clamp 到 3，行为不变；仅自检构造 4 顶点 strip 需要）。
- 自检 `smoke/gl_selfcheck3.cpp` 新增 CASE4(Strip-4v)、CASE5(Sprite-2v) + 工厂 `MakeTopoBatch/RunTopoCase`。
- 实测（`round4_selfcheck_gl3.txt`，HD4400 / GL 4.30）：
  - CASE1 PureGPU-PBO PASS；CASE2 Mixed-Pull PASS；CASE3 NonZero-Base PASS；
  - CASE4 Strip-4v：accepted=1，verts=6，重心像素三路径一致 → PASS；
  - CASE5 Sprite-2v：accepted=1，verts=6，一致 → PASS；`STATUS: PASS`（exit 0）。
- 限制：strip/fan 仅支持 3/4 顶点（1-2 三角）；>4 顶点的长带/扇未展开，回退 CPU。

### 任务 4 — CPU↔glhw 回放对比自检：**完成**（harness；差异如实记录）
- 新增 `smoke/gs_compare_selfcheck.cpp`（编译 `compile_compare.bat`）：同一 4MiB vram、同一组 GSBatch，分别喂 `GSCpuBackend`（参考）与 `GSGlHwBackend`（B 配置 GL=ON），Submit→Flush→Present，逐像素比较帧矩形 CT32（256×256=65536），打印每 Case 差异数/总数/首差异坐标与 GL 诊断（accepted/fallback）。
- 实测（`round4_selfcheck_compare.txt`）：

| Case | 场景 | GL accepted | GL fallback | 差异 | 结论 |
|------|------|-------------|-------------|------|------|
| A | 纯色三角 | 1 | 0 | 0/65536 | PASS |
| B | CT32 纹理三角（tme=1，简单 UV） | 1 | 0 | 0/65536 | PASS |
| C | ABE 混合（SrcAlphaInvSrcAlpha） | 0 | 1 | 0/65536 | PASS（GL 拒绝→CPU 兜底，像素一致） |
| D | 非零 xyoffset（16/16） | 1 | 0 | 0/65536 | PASS |

- 说明：Case C ABE 当前未被 GPU 加速（`UnsupportedAlphaBlend` 保序回退 CPU），故差异为 0；这不是 GL 混合正确的端到端证据，仅证明回退路径不偏。**GL 默认是否放开**：本轮证据不足以在生产默认启用 GL，建议继续以 CPU 为默认、GL 为 opt-in。
- 证据：`round4_selfcheck_compare.txt`（exit 0，`STATUS: PASS`）。

### 任务 5 — 四配置增量编译 / 全量自检 / 报告 / commit
- 四配置保留式增量编译（`build_four_r4.ps1`，复用 `baseline_build`，不清缓存）：

| 配置 | DX11 | OpenGL | EXIT | 耗时(s) |
|------|------|--------|------|---------|
| A_DX11_ON_GL_OFF | ON | OFF | 0 | 409.33 |
| B_DX11_OFF_GL_ON | OFF | ON | 0 | 371.58 |
| C_DX11_ON_GL_ON | ON | ON | 0 | 302.21 |
| D_BOTH_OFF | OFF | OFF | 0 | 277.46 |

- C 级新增警告/错误：**0**（`round4_build_four.log` 中 `warning C####/error C####/error LNK` 计数=0；仅有上游 CMake deprecated 与 raylib LNK4006/LNK4088 既有链接提示）。
- 自检重跑结果（exit 0 / PASS）：

| 自检 | 产物日志 | 结果 |
|------|----------|------|
| gl_selfcheck3（5 Case） | `round4_selfcheck_gl3.txt` | PASS |
| gl_selfcheck_hw（双 Case） | `round4_selfcheck_hw.txt` | PASS |
| gl_selfcheck2（GL1 路径） | `round4_selfcheck_gl1.txt` | exit 0 |
| gs_pages（4000 轮） | `round4_selfcheck_pages.txt` | PASS：Fast 漏标=0，precise 23426，extra 8113，Precise 84.97ms / Fast 0.92ms |
| vu1_guards | `round4_selfcheck_vu1.txt` | PASS（failures=0） |
| gs_compare | `round4_selfcheck_compare.txt` | PASS（A/B/D 一致，C 回退一致） |
| cpu_present | `round4_selfcheck_cpu_present.txt` | PASS（pixel_match，7.6% 解码字节） |
| dx11_selfcheck | `round4_selfcheck_dx11.txt` | HARDWARE 0xb100，VS/PS COMPILED（沿用 round6 已构建 exe，DX11 源码本轮未改） |
| ps2EntryRunner --help | — | exit 0（raylib 初始化正常） |

## 2. 开关表变化（本轮新增/沿用）

| 开关 | 作用 | 默认 | 本轮状态 |
|------|------|------|----------|
| `PS2X_GL_TOPO_EXPAND` | glhw strip/fan/SPRITE 展开为 GL_TRIANGLES；=0 回退旧准入 | 开（非 0） | 新增，CASE4/5 验证 PASS |
| `PS2X_CPU_DIRTY_PRESENT` | CPU 脏行 Present 行级复用 | **0**（旧整帧） | 沿用；生产切换未做（见任务 1） |
| `PS2X_CPU_AVX2` | AVX2 span 填充（需编译宏 + 探针） | false | 沿用；仅探针，热路径未接（见任务 2） |
| `PS2X_CPU_FAST_QUEUE` | 页位集快队列 | false | 沿用，本轮未改 |
| `PS2X_GL_FORCE_GLSL330` / `PS2X_GL_FAIL_TEST` | GLSL 降级 / 故障注入 | 关 | 沿用，本轮未改 |
| `PS2X_VU1_NATIVE` | VU1 原生路径 | 关 | 沿用，本轮未改 |

## 3. 已验证 / 未验证

- 已验证（本机 i3-4170 + HD4400，GL 4.30 / GLSL 4.30，WGL Core 4.4）：
  - strip 4 顶点→2 三角、sprite 2 顶点→2 三角在 GPU 路径被接受且像素正确；
  - 纯色 / CT32 纹理 / 非零 xyoffset 三场景 GL 与 CPU 逐像素一致；
  - 脏行复用重建与整帧解码逐像素一致（harness 层）；
  - 四配置编译干净，pages 4000 轮零漏标，vu1 守卫 16/16。
- 未验证 / 未覆盖：
  - ABE 混合的 GPU 端到端正确性（当前回退 CPU）；
  - >4 顶点长 strip/fan 展开；
  - 生产 Present 脏行复用的真实帧间收益（架构重构后复测）；
  - AVX2 热路径实测加速比；
  - render-to-texture 写后读同步、CLUT 512×1 R32_UINT、双 staging/双 EVENT 异步（见下）。

## 4. 通用性与硬件中立
- 探针在运行时按 CPUID/XCR0 判定，不假设 AVX2；代码不特化 HD4400 或 i3-4170。
- 拓扑展开、脏行簿记、页号估算均为纯算法，平台无关；GL 路径按能力分级降级。
- 未加入任何全局 `-march=native` / `/arch:AVX2`；非 AVX2 机器走标量回退。

## 5. 删除审计
- 本轮 `git diff --diff-filter=D` 为空：**删除文件 = 0**；未覆盖/重命名既有产物。

## 6. 下一轮遗留（本轮未并，避免勉强）
- DX11 batcher V2（`PS2X_DX11_BATCHER_V2`）、tex_state / HLSL 闭式 swizzle / CLUT 512×1 R32_UINT。
- 双 staging + 双 EVENT 查询非阻塞收割（Sync/ReadVram/WriteVram/Snapshot/回放比对强制同步保留）。
- glhw 纹理增量脏页、深度同步、独立 HGLRC。
- CPU Present 脏行复用生产切换（缓存脱离 Initialize reset + 脏行掩码传递）；AVX2 span 填充接入热路径（独立 /arch:AVX2 编译单元 + 运行时分派）。
- VIF1 path2/arbiter 守卫接线（当前仅 VU1 入口钩子，FLUSH no-op 精确语义保留）。
- ABE 混合 GPU 加速（补可精确等价的混合组合并端到端验证）。
