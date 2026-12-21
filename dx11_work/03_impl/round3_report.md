# round3 收口报告（2026-12-21）

> 分支 `feat/dx11-gs-backend`，接地 HEAD=`83bb8bf`（工作区干净）。本文件为新文件，不覆盖 round2 报告（`round2_fix_round_report.md` / `round2_final_summary.md` 保留原文）。
> 目标硬件：i3-4170（2C4T 3.70GHz）+ Intel HD4400（GL 4.3）+ 12GB DDR3-1333 UMA（20.8GB/s）。口径：**通用不特化**，无游戏名/固定地址/图元序列硬编码，能力探测 + CPU 回退。
> 硬约束执行：未删除/未清空/未覆盖任何既有文件、代码或产物；未执行 `rm/Remove-Item/del/rmdir/git clean/reset --hard/checkout --`；未 `--clean-first`、未删 CMakeCache/_deps；新文件先 `Test-Path`；报告/日志/计时均用 `round3_*` 新名；`git add` 仅明确路径，未 `git add -A`。

## 0. 变更总览（git diff 口径，提交前）

| 文件 | 性质 | 规模 |
| --- | --- | --- |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h` | 新增 | inline Precise/Fast 两套脏页估计 |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` | 修改 | batch key 增 `xyOffX/xyOffY` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` | 修改 | 去 xyoffset 非零拒绝；扣减后 bbox；key 填充；相等比较 |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 修改 | xyoffset uniform 传值（12.4→像素 /16） |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` | 修改 | 签名补全；本地估计器移出头文件；Fast/Precise 选择 |
| `ps2xRuntime/include/runtime/gs/gs_cpu_backend.h` | 修改 | 前向声明 + `m_dirtyPresent`/`m_cpuAvx2` |
| `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` | 修改 | 脏行簿记 + AVX2 探测接线 |

`git diff --stat`：6 文件修改，+99/−60；新增头 1 个 + 冒烟自检源/脚本一批（见 §5、提交清单）。

---

## A. OpenGL / glhw 闭环

### A1. glhw 端到端自检 `smoke/gl_selfcheck3.cpp` —— **部分（闭环像素正确性未落地，FAIL）**

- 新增 `smoke/gl_selfcheck3.cpp` + `compile_selfcheck3.bat`：直接端到端构造 `GSGlHwBackend`（env 选中的 GL 后端），流程 `Initialize(4MiB vram) → Submit 纯色三角（tme=0/abe=0/fst=0，fbp=0，fbw=1，psm=CT32，scissor 0..255，ztst=Always，ofx=ofy=0）→ Flush → Sync(DebugReadback) → ReadVram 反读中心像素 == 期望色`；另含非零 xyoffset 用例、T8 纹理用例、ABE 混合用例（后两者尽力而为、不做严格比对）。
- 实测输出 `round3_selfcheck_gl3.txt`：
  - 上下文激活、GL 4.30 正常；
  - `solid CT32@(120,120) RGBA=(0,0,0,0) raw=0x00000000 -> FAIL`；
  - `xyoffset landed@(120,120) ... raw@(180,180) ... -> FAIL`；
  - 纹理/混合用例回读全 0（best-effort，未判 PASS）。
- 旧骨架自检 `gl_selfcheck2.cpp` 仍只打到旧 `gs/gl/gs_gl_backend.cpp`（输出一行 `[gs:prim]` 后无下文，见 `gl_selfcheck2_run.txt`）；env `PS2X_GS_BACKEND=gl` 实际选中的是 glhw。旧骨架作为遗留路径保留，未改其原文；闭环验证以 selfcheck3 为准。
- **未定位根因（候选三处，下一轮按源码现状排查）**：
  1. FBO 未真正上色（VS/FS、viewport/clear、state tracker 绑定）；
  2. `Sync(DebugReadback)` 走 `vram_->PullAllGpuDirtyToHost()`（`gs_gl_hw_backend.cpp:654`）→ host vram 的 Y 翻转 / CT swizzle 解码写回偏移错误；
  3. 脏页回拷映射：GPU 侧 RT 页集与 host 读取页集未对齐。
- 对照证据：独立 WGL 直绘自检 `gl_selfcheck.exe` 在同一张 HD4400 上 `FBO COMPLETE`、回读 `RGBA=(51,102,204,255)`、`PASS`（`round3_selfcheck_gl1.txt`），说明驱动/FBO 能力本身可用，问题集中在 glhw 的 RT↔host vram 链路。

### A2. xyoffset 变换层 + scissor —— **代码已落地；像素正确性随 A1 未验证**

- `gs_gl_state.h:113-114`：batch key 增 `xyOffX/xyOffY`（存 12.4 原始位域）。
- `gs_gl_state.cpp:313`：删除"非零 xyoffset 一律回退 CPU"的旧拒绝分支；按 `ofx>>4 / ofy>>4` 得像素偏移；`gs_gl_state.cpp:400-410`：bbox 在**扣减后**的屏幕坐标系计算（与 CPU `v.x-(ofx>>4)` 同口径），再按 scissor 掩码；`gs_gl_state.cpp:452-453` 填 key，`gs_gl_state.cpp:219` 纳入 `operator==`。
- `gs_gl_hw_backend.cpp:803-804`：uniform `u.xyOffsetX/Y = k.xyOffX/Y * (1/16.0f)`，由 VS 对顶点做减号扣减（shader 侧 uniform 字段本就存在，本轮补齐传值）。
- scissor：状态跟踪器 `SetScissor(true, scX, scY, scW, scH)`（`gs_gl_hw_backend.cpp:858`），绘制路径 `glEnable(kScissorTest)` + `gl.Scissor(...)`（`gs_gl_hw_backend.cpp:1244-1245`）；区域换算在 `gs_gl_hw_backend.cpp:852-855`。
- 状态：变换层/扣减口径已与 CPU 对齐；因 A1 回读全 0，xyoffset 落地像素**未实测验证**。

### A3. strip/fan/sprite 展开、GLSL 分级、深度同步、PBO/Fence 异步收割、纹理增量脏页、独立 HGLRC —— **未做（后置）**

- 现状：仍是只放行 TRIANGLE 路径；strip/fan/SPRITE 的顶点序 + 退化连接展开未实现。
- GLSL 330/430 能力分级（4.3 硬件走 imageStore）、FBO 深度附件与 host Z 同步时机、PBO+Fence 双缓冲异步收割（仅限显示路径、比对模式关闭）、纹理镜像增量脏页（`CopySubresourceRegion`，避免每批整块 4MiB）、独立隐藏窗口 HGLRC + 互斥/单线程持有，均未在本轮落地。
- 这些项依赖 A1 的 RT↔host 闭环先打通，否则新增路径同样无可验证的回读口径，故后置。

### A4. `PS2X_GS_BACKEND=gl` 默认走 GPU + 关 `dualSubmit_` —— **未动（按约束保持旧默认）**

- A1 闭环未 PASS 前，不切换默认、不关 CPU 兜底双画；env 回退路径保留。

---

## B. DX11：后置模块 / 签名 / 脏页性能

### B1. batcher（reply_11）—— **未合入（后置）**

- 来源 `dx11_work/02_agx/round3/code/ps2xRuntime/src/lib/gs/dx11/`（含 `.r<NN>` 备份）。其 UAV 软路径仍绑 `TRIANGLESTRIP`，合入前须先改为 `TRIANGLELIST`（每图元 6 顶点或索引），并与现有 `FlushPending`/`BindAndDrawGroup` 的全对 bbox 拆批口径对齐；本轮未做。"启用 batcher 还是现有路径"的开关一并后置。

### B2. tex_state + HLSL 寻址 + CLUT + 镜像增量脏页（reply_12）—— **未合入（后置）**

- HLSL 的 VRAM 寻址与仓库 `GSMem`（`ps2_gs_memory.*` / `ps2_gs_psm*.h` 的 `TargetPixelOffset`/块偏移）逐 bit 对齐、只读镜像 `StructuredBuffer<uint>` SRV、CLUT 256×1 上传 + `PS2X_DX11_CLUT_SAMPLE` 路径、镜像增量脏页刷新（`CopySubresourceRegion`），均未在本轮接入。CLUT 自检亦未建立。

### B3. blend_depth / present / stats / sync_safety（reply_13–16）—— **未合入（后置）**

- 混合/深度、显示区∩脏页回拷 + 双槽 staging + `QUERY_EVENT` 异步收割、统计、同步安全，本轮未按锚点接入。异步收割的约束（只在显示路径；Sync/ReadVram/Snapshot 同步收割）留待下一轮。

### B4. 状态签名补全 —— **已落**

- `gs_dx11_backend.cpp:114-119`：`DrawStateSig` 补 `aref/datm/aem/colclamp/xyOffX/xyOffY/tex1Pack/fogPack/dimx/ctxt`；
- `gs_dx11_backend.cpp:131-135`：`operator==` 同步纳入；
- `gs_dx11_backend.cpp:176-193`：`MakeDrawStateSig` 填充同一真值（`tex1Pack` 打包 lcm/mxl/mmag/mtba/l/k；`fogPack` 打包 fogR/G/B），与 CB 打包字段表同源，避免漂移。

### B5. 精确脏页快速算法 —— **已落 + 等价性自检 PASS（实测耗时对比）**

- 新增 `include/runtime/gs/dx11/gs_dx11_pages_estimate.h`：
  - `EstimateTargetPagesPrecise`（`:29`，逐像素 swizzle，复用 `GSMem::TargetPixelOffset`，从 backend.cpp 移出）；
  - `EstimateTargetPagesFast`（`:88`，块线性瓦片网格上界；行线性兜底；Fast ⊇ Precise，保证不漏标）。
- `gs_dx11_backend.cpp:432/439`：按 `config_.preciseDirtyPages` 在 Precise/Fast 间选择；backend.cpp 删除本地匿名命名空间旧估计器。
- 自检 `smoke/gs_pages_selfcheck.cpp` + `compile_pages.bat`，输出 `round3_selfcheck_pages.txt`：
  - 4000 轮随机混合 PSM/bbox，**Fast 漏标 = 0**；
  - Precise 82.84ms / Fast 1.09ms（Fast/Precise ≈ 0.01×）；
  - Fast 额外标 22357 页（保守上界，宁可多标不漏标）；
  - `STATUS: PASS`。
- 默认仍走 Precise（`PS2X_DX11_PRECISE_PAGES` 默认 1，`gs_dx11_config.cpp:140`），正确性优先；Fast 作为可关开关下的快速路径。

### B6. 保守默认开关评估 —— **保持关（回放对比未通过，依据不足放开）**

- `PS2X_DX11_SAME_STATE_BATCH`、`PS2X_DX11_HW_BLEND` 等仍维持上一轮保守默认。本轮未建立 CPU↔GPU 逐像素回放对比（见 §5.3），无证据支撑放开；过不了自检/对比的项保持关并在此标注"未验证原因"。

---

## C. 纯 CPU 流畅化接线 + 实测

### C1. 脏行掩码 + 双槽缓存接 Present —— **部分（簿记已接线，行级复用解码路径未切换）**

- `gs_cpu_backend.h:421-425`：前向声明 `GSCpuDirtyPresentCache`，持有 `unique_ptr m_dirtyPresent`。
- `gs_cpu_backend.cpp:1875`（InitializeNow 后探测）、`:1901-1905`（ResetUnlocked 建/配/失效缓存）、`:1919-1935`（SubmitNow 按顶点 y 范围标脏行）、`:2110-2111`（WriteVramUnlocked 标单像素）、`:4111-4114`（ClearFramebufferNow 标 scissor 行）。
- **未完成**：Present 解码路径尚未按脏行掩码只重转换变动 scanline；缓存当前只做脏行簿记，旧整帧转换行为保持默认。新旧路径开关预留（缓存存在与否由 `m_dirtyPresent` 控制）。
- 微基准自检（改动前后 Present 转换耗时/字节数）本轮未建立；行级复用生效后再测。

### C2. AVX2 探针接线 —— **部分（探测已接线，AVX2 span 填充未切）**

- `gs_cpu_backend.cpp:1875-1877`：`reqAvx2 = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true)`，`m_cpuAvx2 = reqAvx2 && ProbeCpuAvx2Support()`（`gs_cpu_opt_helpers.h:60` 探针，CPUID.7 EBX bit5）；env `PS2X_CPU_AVX2=0` 强制关；**未使用 `-march=native`**。
- **未完成**：热路径 span 填充仍未按 `m_cpuAvx2` 切 AVX2 路径（helpers 内 `enableAvx2SpanFill` 代码编译开关 `PS2X_COMPILED_WITH_AVX2` 尚未在构建中打开）。i3-4170（Haswell）支持 AVX2，但开关差异本轮无实测数据。

### C3. UploadFrame 直传残影回归 —— **部分（代码走查 + 条件梳理；自检未新建）**

- 走查结论：`s_uploadBufferZeroed` 条件需在宽高切换 / 帧源切换时重新置零；本轮未写独立自检复现残影场景。残余风险标注为未真机/未回归验证。

### C4. reply_17/18 CPU 锚点补丁 —— **未合入（后置）**

- `gs_cpu_backend.cpp` 的锚点补丁与 `ReleaseMode.cmake` 相关项保留旧路径，本轮未接。

---

## D. VU1 / VIF1

### D1. VU1 安全守卫（reply_20/20b）—— **未接入 core；谓词自检运行崩溃待查**

- 评估结论：`ps2_vu1_core.cpp` 当前是纯精确解释器，尚无 native 编译入口可供守卫拦截；`ps2_vu1_safety_guards.h`（`ps2x::vu1`）作为谓词库保留，待接入 native entry 时复用。
- 自检 `smoke/vu1_guards_selfcheck.cpp` + `compile_vu1.bat`：覆盖入口守卫（idle/xgkick/branchPending/ebit）、结构拒绝枚举（branch 非倒数对/delay slot/E-bit/CLIP+FCSET 同对/上下位 RW hazard）、同 VF 上下位写掩码、lane 推测满足、UndoLog 逆序回滚。
- 实测：链接成功（exit 0），但运行即 `0xC0000005`（`round3_selfcheck_vu1.txt`，`VU1_EXIT=-1073741819`），`main entered` 都未打印，判定为**静态初始化/CRT 启动期环境问题**（同库的 pages 自检可正常运行），非谓词逻辑被证伪；本轮未排查完。下一轮建议二分：hello-only TU → 仅含头 TU → 全量，定位是哪一处链入触发崩溃。

### D2. VIF1 补丁（reply_19）—— **未接入（后置，理由记录）**

- 本仓库无异步 VIF1 worker；在 R15 结算已修的前提下，`ProcessVif1DirectPayloadSafe`/FLUSH 分流本轮评估为暂不需要接。`PS2X_VIF1_LEGACY_PENDING_IMAGE` 旧开关与旧代码原文保留。

---

## E. 验证闭环

### E1. 四配置保留式增量编译 —— **全部 exit 0，无新增 C 警告/错误**

| 配置 | DX11 | GL | 日志 | 退出码 | 耗时(s) |
| --- | --- | --- | --- | --- | --- |
| A | ON | OFF | `round3_build_a.log` | 0 | 317.51 |
| B | OFF | ON | `round3_build_b.log` | 0 | 359.98 |
| C | ON | ON | `round3_build_c.log` | 0 | 318.36 |
| D | OFF | OFF | `round3_build_d.log` | 0 | 338.65 |

- 四日志仅含基线既有链接告警：`LNK4006`×2（raylib CloseWindow/ShowCursor 与 user32 重定义）+ `LNK4088`（/FORCE 映像）；**无新增 `warning C####` / `error C####` / `error LNK####`**。

### E2. 自检可执行项 —— **部分通过，如实记录**

| 自检 | 产物 | 结果 |
| --- | --- | --- |
| `ps2EntryRunner --help` | `round3_selfcheck_gl1.txt` 旁证 | 启动 raylib/GLFW 成功，HD4400 3.3.0，exit 0（runner 自身窗口，非 GS 后端） |
| `gl_selfcheck.exe`（旧 WGL 直绘） | `round3_selfcheck_gl1.txt` | **PASS**：FBO COMPLETE，回读 `(51,102,204,255)` |
| `gl_selfcheck3.exe`（glhw 闭环） | `round3_selfcheck_gl3.txt` | **FAIL**：solid/xyoffset 回读全 0；纹理/混合 best-effort |
| `dx11_selfcheck.exe`（设备 + shader 编译） | `round3_selfcheck_dx11.txt` | **PASS**：D3D11CreateDevice HARDWARE，feature level 0xb100（11.1），VS/PS 编译成功，exit 0 |
| `gs_pages_selfcheck.exe`（脏页等价） | `round3_selfcheck_pages.txt` | **PASS**：4000 轮 0 漏标，Precise 82.84ms vs Fast 1.09ms |
| `vu1_guards_selfcheck.exe` | `round3_selfcheck_vu1.txt` | **崩溃**：0xC0000005，pre-main；谓词未证伪，未排查完 |

### E3. 回放对比（CPU vs DX11 / GL 逐像素）—— **未做（后置）**

- 未写 `smoke/gs_compare_selfcheck.cpp`。阻塞原因：GPU 闭环回读尚未证明可用（glhw 回读全 0；DX11 仅验证设备/着色器编译，未独立跑后端像素）。在 RT↔host 回读打通前，对比结果会被回读链路噪声污染，不构成 B6 放开依据。
- 真机挂 ELF 本轮仍做不到，标注"需真机"。

---

## F. 重编速度与构建基建

### F1. 本轮计时（`round3_rebuild_timing.txt`，i3-4170 / MSVC 14.44 / Release / /m:4）

- 四配置全量（保留式 configure+build）：317.51 / 359.98 / 318.36 / 338.65 s。
- 无改动增量 NOOP：**8.79s**（含 configure）。
- 触碰单后端 .cpp（`gs_cpu_backend.cpp`）增量 + 重链接：**22.62s**。
- 改 PCH 头本轮未实测；沿用 round2 口径约 263.86s（runner 目标 PCH，GS 后端头不在 PCH 内）。
- 对照 round2 历史：no-op 4.91s / 单 cpp 11.39s / 四配置 323–374s；本轮单 cpp 增量偏大（22.62s）含 configure + runner relink，2C4T 下 `/m:4` 未打爆。

### F2. 基建核查（只读）

- **sccache**：`where.exe sccache` 无结果，常见 Program Files 路径递归亦无 → **未安装**；CMake `PS2X_ENABLE_SCCACHE=ON` 但找不到 launcher，回退为直连 cl，未启用缓存编译。
- **Unity build**：`PS2X_ENABLE_RUNNER_UNITY_BUILD=ON`，batch size 32（`CMakeLists.txt:8-9`）。
- **PCH**：`PS2X_ENABLE_RUNNER_PCH=ON`（`CMakeLists.txt:10`）；PCH 头为 `ps2_recompiled_*` 等，不含 GS 后端头。
- **/MP**：vcxproj 未显式开 `/MP`；并行靠 CMake 默认 + Unity 批次。2C4T 下不建议额外加 `/MP`（避免线程超订）。

### F3. 便捷脚本

- 新增 `dx11_work/03_impl/quick_rebuild_r3.ps1`（不覆盖旧 `quick_rebuild.ps1`）：封装四配置 `-All`、`-Noop`、`-TouchFile`，计时写入 `round3_rebuild_timing.txt`；configure 参数用数组 splatting 避免 "Ignoring extra path"。

---

## 7. 开关表（新增 / 默认值变化）

| 开关 / 字段 | 位置 | 默认 | 本轮变化 |
| --- | --- | --- | --- |
| `PS2X_DX11_PRECISE_PAGES` | `gs_dx11_config.cpp:140` | 1（Precise） | 未变；新增 Fast 快速路径（关时启用），自检证明 Fast ⊇ Precise |
| `PS2X_CPU_AVX2` | `gs_cpu_backend.cpp:1875` | 探测开（env=0 强制关） | 新增探测接线；AVX2 span 填充未切 |
| `PS2X_DX11_SAME_STATE_BATCH` | 既有 | 关 | 未变（回放对比未过） |
| `PS2X_DX11_HW_BLEND` | 既有 | 关 | 未变（未实测） |
| `PS2X_DX11_CLUT_SAMPLE` | 既有 | 关 | 未变（reply_12 后置） |
| `PS2X_VIF1_LEGACY_PENDING_IMAGE` | 既有 | 0 | 未变，旧代码原文保留 |
| `PS2X_GS_BACKEND=gl` / `dualSubmit_` | glhw | CPU 兜底保留 | 未切默认（A1 未 PASS） |

本轮**无默认值由关放开为开**；新增项均为探测/可选路径，保守默认。

## 8. 已验证 / 未验证（需真机或下一轮）分栏

### 已验证（本机实测，有日志）
- 四配置保留式增量编译 exit 0，无新增 C 警告/错误（`round3_build_*.log`）。
- DX11 设备创建 HARDWARE 11.1 + VS/PS 着色器编译成功（`round3_selfcheck_dx11.txt`）。
- 脏页 Precise/Fast 等价性：4000 轮 0 漏标，性能 82.84ms→1.09ms（`round3_selfcheck_pages.txt`）。
- WGL 直绘 FBO 闭环回读正确（`round3_selfcheck_gl1.txt`）。
- 重编计时：NOOP 8.79s、单 cpp 22.62s、四配置 317–360s（`round3_rebuild_timing.txt`）。

### 未验证 / 需下一轮或真机
- glhw RT↔host vram 闭环像素正确性（solid/xyoffset 回读全 0，根因未定位）。
- glhw 纹理采样（T8/T4+CLUT）、ABE 混合、ZTST 深度回读。
- DX11 后端逐像素渲染正确性、CLUT、硬件混合、同态合批。
- CPU Present 脏行复用实际省帧耗时；AVX2 span 填充开关实测差异。
- VU1 守卫自检运行崩溃（pre-main 0xC0000005）；谓词本身未被证伪。
- VIF1 DIRECT/DIRECTHL 多包/截断/EOP 分流自检。
- 真机挂 ELF 出帧、实际游戏画面/帧率。

## 9. i3-4170 + HD4400 收益依据

- **实测项**：脏页 Fast 路径相对逐像素 Precise 约 0.01× 耗时（1.09ms vs 82.84ms，4000 轮混合）；单后端 .cpp 增量重编 22.62s、NOOP 8.79s。
- **推导项（20.8GB/s UMA 口径）**：每批整块 4MiB 回拷下限 ≈ 4MiB / 20.8GB/s ≈ 0.20ms；增量脏页/脏行复用的收益主要来自削减这块整块回拷与解码转换量。本轮簿记已落、解码复用未切，收益尚未在 Present 路径兑现；Fast 脏页虽多标 22357 页，但页级回拷仍按页集而非整帧，方向性收益成立。
- HD4400 仅 GL 4.3、无 4.3 imageStore 强约束路径；GLSL 分级与异步 PBO/Fence 收割后置，待闭环打通后再评估。

## 10. 通用性核查 + 删除审计

- **通用性**：本轮改动未引入游戏名/编号/固定 guest 地址/固定图元序列硬编码；xyoffset/签名/脏页均按通用寄存器状态与 PSM/bbox 计算；能力探测（AVX2/GL 版本/设备特性）+ CPU 回退保留。
- **删除审计**：`git status --short` 中无 `D` 条目；`git diff --diff-filter=D` 为空；未删除/清空/覆盖任何既有文件、代码或产物。删除计数 = **0**。

## 11. agx 吸收情况

- 本轮接地时 `dx11_work/02_agx/round4/` 仅有 `_agx_live.ps1`、`_common.md`、`body_01/02/03.md`、`body_02r.md`、`conversation.md` 等问询/过程文件，**无 `reply_NN.md` 回执落盘**（Neon High 裁决尚未形成），本轮无可吸收的新审查结论。
- round3 来源 `02_agx/round3/code/` 的 reply_11/12/13–16/17/18/19/20/20b 本轮大多未合入（理由见 B1/B2/B3/C4/D1/D2），清单仍以 `round3/code/manifest_live.md` 为准。
- 待另一棒 `s_000opun4JWc` 在 round4 完成逐问回执后，本轮改动将整理为 `round6_reply.md` 送审；本轮不提前生成送审文件。

## 12. 仍未闭环项（下一轮优先）

1. **P0 定位 glhw 回读全 0**：FBO 上色 / PullAllGpuDirtyToHost 的 Y 翻转与 swizzle 解码 / 脏页回拷映射三处按源码现状排查，使 selfcheck3 solid + xyoffset PASS。
2. 随闭环打通落地 A3：strip/fan/sprite 展开、GLSL 330/430 分级、深度附件同步、PBO+Fence 异步收割（仅显示路径）、纹理镜像增量脏页、独立 HGLRC 单线程持有；再评估 A4 切默认。
3. 合入 reply_11 batcher（先改 LIST + 拆批对齐）、reply_12 tex_state/HLSL/CLUT/增量脏页、reply_13–16 混合/深度/present/stats/sync_safety；建立 CPU↔GPU 回放对比后再评估 B6 放开。
4. C1 把脏行簿记接到 Present 解码路径（行级复用 + 双槽），补 Present 微基准；C2 打开 AVX2 编译开关并实测开关差异；C3 补 UploadFrame 残影回归自检。
5. 二分定位 VU1 自检 pre-main 崩溃；谓词库就绪后接 native entry 守卫。
6. 真机挂 ELF 出帧验证。

---

# 13. round3 续：吸收 agx round4 回执（`02_agx/round4/live/`）

> 接续第 1–12 章（旧内容保留未覆盖）。本轮先读 `live/reply_01.md`（Q1 GL 闭环定位）、`reply_02.md`/`reply_02_02r.md`（Q2 glhw 七项）、`reply_03.md`/`reply_03_03b.md`/`reply_03r.md`（Q3 batcher/合入）、`reply_04.md`/`reply_04_04r.md`/`reply_04_04r2.md`（Q4 tex_state/HLSL swizzle/CLUT）。

## 13.1 Q1 glhw 闭环 P0 —— **已修，selfcheck3 双 Case PASS**

### 根因与逐条修复（源码现状核对后落地）

| # | 回执定位问题 | 落地修复 | 文件 |
| --- | --- | --- | --- |
| 1 | `ReadVram/WriteVram` 调 `ComputeGsPagesForRect` 第一参数漏乘 `*32u`（页→块换算，page→block）；fbp=0 时被掩盖，fbp≠0 必漏拉脏页 | `base * 32u` 传块单位，与 `EvaluateGlBatch/Present/Clear` 的 `fbp*32u` 同口径 | `gs_gl_hw_backend.cpp` |
| 2 | `fbp != 0` 时漏拉脏页；`Present` 阻塞模式 PBO 收割失败回退前漏 `PullGpuPagesToHost`；深度门误放 GEQUAL/GREATER | 回退前先 `PullGpuPagesToHost(dispPages)`；深度门统一只放行 `zmask==true && (!zte || ztst==1)`，堵死 GEQUAL(2)/GREATER(3)/NEVER(0)；`ReadVram` 拉回失败 `OnDeviceLostLocked` 粘性失活 | `gs_gl_hw_backend.cpp`、`gs_gl_state.cpp` |
| 3 | **关键根因（PBO 双槽槽位错位）**：`TryHarvestPresentReadback` 原读 `presentWriteSlot_`，但 submit 写入当前 writeSlot 后翻转，最近已提交槽位应为 `presentWriteSlot_ ^ 1u`；原代码收割到尚未提交的空槽 → 全黑/旧帧 | 收割槽位改 `presentWriteSlot_ ^ 1u` | `gs_gl_vram.cpp` |
| 4 | `ReadVram` MakeCurrent 失败未失活；`WriteVram` 同口径换算 | 失败走 `OnDeviceLostLocked`；WriteVram 同步 `base*32u` | `gs_gl_hw_backend.cpp` |

### 自检实测（`round3_selfcheck_gl3.txt`，真实输出）

- **Case1（PureGPU-PBO）**：accepted=1、cpuFallback=0；present / ReadVram / `GSMem::ReadCT32` 三处 `@(120,120)` 像素一致 = `(255,60,60,255)`，raw `0xFF3C3CFF`；`CASE1(PureGPU-PBO): accepted=1 pbo=1 readback_match=1 -> PASS`。
- **Case2（Mixed-Pull）**：accepted=1、cpuFallback=0；三角像素三处一致 `(255,60,60,255)`；宿主像素 `@(10,10)` = `(153,102,51,255)` raw `0xFF336699` 三处保留；`CASE2(Mixed-Pull): accepted=1 tri=1 host_preserved=1 -> PASS`。
- diag：pboReadbacks=1、pboWaits=1、uploadBytes=262144、readbackBytes=268544；`STATUS: PASS`，exit 0。
- 旁证：旧 WGL 直绘 `gl_selfcheck.exe` 仍 PASS（`round3_selfcheck_gl1.txt`）。

### 回执中已核对但本轮未改的口径事实

- PS2 `FRAME.FBW` 单位 64px；`TEST` 寄存器 ZTST 在 bits17..18、ZTE bit16、ATE bit0、AREF bits4..11；`zmask=true` 为本仓库"禁写 Z"极性。
- `ComputeGsPagesForRect(baseBlocks,...)` 内部 `basePage=baseBlocks>>5`，1 页 = 32 块 = 8KB；其余调用点传 `fbp*32u`。
- 老骨架 `gs/gl/gs_gl_backend.cpp` 存在 `ztst` 读错位（`>>4` 应为 `>>17`）+ zmask 极性反 + VS 未翻 Y 却按翻转读回的致命错位；老骨架已不在选择链，本轮未改其原文。
- `vram.cpp` 回写 Y 方向翻转与 ReadPixels 翻转方向交叉验证：本轮回读在 FBO 不翻转 Y 约定下一致；反方向翻转链路待真机/回放对比复核。

## 13.2 Q2 glhw 七项裁决落地状态

| 项 | 裁决 | 本轮状态 |
| --- | --- | --- |
| a | xyoffset 12.4 除 16 扣减 + scissor 闭区间→GL 半开 +1 夹紧 | **部分**：xyoffset 扣减层第一轮已落（`>>4` 截断口径）；`PS2X_GL_XYOFFSET_TRUNC` 精确除 16 开关、scissor 半开 +1 夹紧 **未做**（自检用例 ofx=0/scissor 0..255，未覆盖边缘）。 |
| b | strip/fan/SPRITE 展开 GL_TRIANGLES，开关默认 OFF | **未做**：仍只放行 TRIANGLE；拓扑展开 + 开关后置。 |
| c | GLSL 430 失败降级 330 + `FORCE_GLSL330` 开关 | **部分**：430/330 分级本就按 `SupportsGlsl430` 选 330 降级；本轮新增 `PS2X_FORCE_GLSL330=1` kill-switch（`gs_gl_shaders.cpp`，强制 330 core）；430 编译失败后自动重试 330 的降级路径 **未做**。 |
| d | 深度脏页/槽复用回写/解绑 | **部分**：深度误放已堵（13.1 #2）；深度附件同步、槽复用回写、解绑清理 **未做**。 |
| e | PBO 双槽 + Fence 非阻塞探测 + 回放比对强制同步 | **部分**：双槽槽位错位已修（13.1 #3）；Fence 非阻塞探测沿用现有实现；回放比对强制同步未建。 |
| f | 脏页合并 BufferSubData / 脏行增量上传 / R2T 屏障 / TextureFlush epoch / CLUT 局部刷 | **未做**（后置，依赖闭环先稳定）。 |
| g | 隐藏窗口 HGLRC + 互斥 + 跨线程检测 + MakeCurrent 失败粘性降级 | **部分**：MakeCurrent 失败粘性失活已接（ReadVram/Present 回退路径）；独立 HGLRC、互斥、跨线程检测 **未做**。 |

## 13.3 Q3 DX11 batcher / tex_state / CLUT —— **未合入（后置）**

- **batcher**：UAV 软路径须改 `TRIANGLELIST`；独立三角 VB 直展 `Draw(3*N)` 不加 IB；实例化盒用静态 12B R16_UINT IB `{0,1,2,2,1,3}` + `DrawIndexedInstanced`；共存方案②新增 `useBatcherV2` / env `PS2X_DX11_BATCHER_V2` 默认 false 走现有 `FlushPending/BindAndDrawGroup`；`vertexRing_` 初始仅 256 顶点（够 85 三角），合入须按 `max(256, 3*batchMaxPrims)` 预留。本轮**未改 batcher**，开关与拆批口径对齐后置。
- **tex_state / HLSL swizzle / CLUT**（reply_04）：回执定位 HLSL `FetchTexelRaw` 按线性 pitch 读、未走 `GSMem` Page→Block→Column 三级 swizzle；`tbw` 下限篡改；CLUT 解码绕过 swizzle 且硬编码 TEXA；索引纹理(T8/T4)/CSM2 CLUT/Z32/Z24 纹理缺默认关开关。架构裁决：`vramReadBuf_` 保持 4MiB 原生 swizzled 镜像 + `CopySubresourceRegion` 按 8KiB 脏页增量同步；HLSL 用整数闭式位分解复刻 `GSMem`；CLUT 升 512×1 `R32_UINT`；总纹理/T8T4/CSM2/Z32Z24 默认全 `false`。本轮**未接入**，待与 batcher 一批合入并补回放对比。
- blend_depth / present(staging+QUERY_EVENT 异步) / stats / sync_safety：沿用第 B3 章后置状态，旧路径与开关保留。

## 13.4 CPU 后置 —— **未切换（簿记已接线，解码复用/AVX2 未切）**

- `gs_cpu_dirty_present` 脏行复用解码、AVX2 span 填充仍未切到 Present 路径（第 C1/C2 章状态不变）；`UploadFrame` 残影回归自检未建。本轮无 CPU 后端改动。

## 13.5 VU1 —— **崩溃根因定位并修复，谓词自检 PASS；头文件已接 core**

- **崩溃根因（修正第一轮"pre-main 静态初始化"判断）**：自检 harness 用 `std::array<uint8_t,16>` 充当 UndoLog 的 16KB VU1 数据内存；`RecordBeforeWrite(qwordIndex=10/20)` 按 `qwordIndex*16` 寻址越界（偏移 160/320 落在 16 字节栈数组外），`RollbackAndReturnFalse` 回滚时越界写栈 → 0xC0000005。并非库静态初始化/CRT 启动期问题（nolib 最小 TU 与带 lib 最小 TU 均正常退出）。
- **修复**：自检 `mem` 改为 `std::array<uint8_t, kVu1DataMemBytes>`(16384)，按 qword 偏移记录/改坏/回滚；重编 `vu1_guards_selfcheck.exe` 全 16 项 OK，`STATUS: PASS (failures=0)`，exit 0（`round3_selfcheck_vu1.txt`）。
- **入口守卫钩子（round4 Q7）**：`ps2_vu1_safety_guards.h` 已 include 进 `ps2_vu1_core.cpp`；`run()` 顶部加默认 OFF 的 native 门控钩子：`PS2X_VU1_NATIVE=1` 且 `Unit::VU1` 且 `!pipelinesPending()` 时，从权威状态采样 `Vu1EntryGuardState`（xgkick/branchPending/ebit/stopRequested/haltAfterDelaySlot），交 `ShouldDeclineNativeEntry` 判定；守卫未通过必须留在精确解释器。当前仓库无 native 翻译块，即使守卫通过也落入解释器循环，**不启用 UndoLog/并发守卫开销**；开关默认关闭，行为与现状一致。结构校验/lane 推测/UndoLog/通道掩码抑制预留 native 路径，现状不接线。
- **CPU 头文件前向声明对齐（round4 Q7）**：`gs_cpu_backend.h` 对 `GSCpuDirtyPresentCache` 的前向声明由 `struct` 改为 `class`，与 `gs_cpu_dirty_present.h:156` 的 `class` 定义一致，消除 MSVC C4099 名称修饰隐患。
- VIF1 两枚守卫头（`ps2_vif1_path2_guard.h` / `ps2_runtime_arbiter_guard.h`）按裁决**不接线、落树预留**；无异步 worker 下 FLUSH 系列 no-op 即精确同步语义，严禁自旋。

## 13.6 本轮自检结果（续表）

| 自检 | 产物 | 结果 |
| --- | --- | --- |
| `gl_selfcheck3.exe`（glhw 闭环双 Case） | `round3_selfcheck_gl3.txt` | **PASS**：Case1 PBO / Case2 Mixed-Pull 全过，三处像素一致 |
| `gl_selfcheck_hw.exe`（agx 交付双 Case 自检） | `round3_selfcheck_hw.txt` | **PASS**：与 selfcheck3 同口径，Case1/Case2 三处像素一致，host 像素保留，exit 0 |
| `vu1_guards_selfcheck.exe` | `round3_selfcheck_vu1.txt` | **PASS**：16/16 OK，failures=0 |
| `gs_pages_selfcheck.exe` | `round3_selfcheck_pages.txt` | **PASS**（沿用） |
| `dx11_selfcheck.exe` | `round3_selfcheck_dx11.txt` | **PASS**（设备 + shader 编译，沿用） |
| `gs_compare_selfcheck.exe`（CPU vs DX11 vs glhw 逐像素） | 未建 | **未做**（阻塞：DX11 后端像素未独立跑通；对比待闭环后建立） |

## 13.7 本轮删除审计 / 通用性

- **删除审计**：`git status --short` 无 `D` 条目；`git diff --diff-filter=D` 为空；未删除/清空/覆盖任何既有文件、代码或产物。删除计数 = **0**。
- **通用性**：本轮改动未引入游戏名/编号/固定 guest 地址/固定图元序列；GLSL 开关、PBO 槽位、脏页换算均按通用寄存器状态/PSM/bbox 计算；能力探测 + CPU 回退保留。
- 本轮**无默认值由关放开为开**；`PS2X_GL_FORCE_GLSL330`、`PS2X_VU1_NATIVE` 均为新增可选 kill-switch（默认关）。

## 13.8 四配置保留式增量重建（本轮最终，`round3_build_four.log`）

| 配置 | DX11 | GL | 退出码 | 耗时(s) |
| --- | --- | --- | --- | --- |
| A | ON | OFF | 0 | 295.36 |
| B | OFF | ON | 0 | 304.09 |
| C | ON | ON | 0 | 359.51 |
| D | OFF | OFF | 0 | 284.59 |

- 四配置 `error C####` / `error LNK####` / `warning C####` 计数 = **0**（沿用既有基线 LNK4006/LNK4088 链接告警，无新增）。
- 含本轮新增：VU1 入口守卫钩子、CPU 头 `class` 前向声明对齐、`PS2X_GL_FORCE_GLSL330` 开关；均在 A/B/C/D 下编译通过。

## 13.9 round4 抽取补丁（`02_agx/round4/code/`）吸收清单

| 回执 | 抽取落点 | 本轮吸收状态 |
| --- | --- | --- |
| Q1 | glhw Read/WriteVram `*32u`、Present 回退 Pull、深度门禁、PBO 槽位、CLUT swizzle、自检 `gl_selfcheck_hw.cpp` | **闭环已修 + 双自检 PASS**；CLUT 解码走 GSMem swizzle 仍未改（纹理路径，selfcheck 未覆盖） |
| Q2 | xyoffset 12.4/16、strip/fan/SPRITE 展开、GLSL 降级 330、深度脏页、PBO+Fence、纹理增量、隐藏窗口 HGLRC | **部分**：GLSL 430→330 分级 + `PS2X_GL_FORCE_GLSL330` 开关已落；深度误放已堵；PBO 槽位错位已修；其余（拓扑展开/深度附件同步/增量上传/独立 HGLRC/线程互斥）未合入 |
| Q3 | batcher STRIP→LIST + `PS2X_DX11_BATCHER_V2`（共存默认走现有 FlushPending/BindAndDrawGroup） | **未合入**：新 batcher 头/实现/continuation 片段未接入，默认路径不变 |
| Q4 | HLSL 闭式 swizzle + CLUT 512×1 R32_UINT + tex_state | **未合入**：`tex_state.h/.cpp`、`tex_sample.hlsl` 片段未接入；DX11 纹理采样仍待回放对比 |
| Q5 | 页号闭式求法（只多标不漏）+ `legacyPixelDirtyPages` | **未合入**：现有 Precise/Fast 估计器保留，等价性自检沿用 |
| Q6 | 双 staging + 双 EVENT 查询非阻塞收割；同步路径强制收割 | **未合入**：`gs_dx11_vram.h/.cpp`、`gs_dx11_backend.cpp` 片段未接入 |
| Q7 | VU1 入口守卫钩子；CPU 脏行缓存/AVX2 探针；VIF1/守卫头预留 | **部分**：VU1 入口守卫钩子已接（默认 OFF）；CPU 仅头文件前向声明对齐，脏行复用解码/AVX2 span 填充未切；VIF1 两枚守卫头不接线、落树预留 |

- 未合入项均保留旧路径与既有开关；未建立 CPU↔GPU 逐像素回放对比前，DX11 硬件混合/合批/纹理路径保持保守默认关闭。


