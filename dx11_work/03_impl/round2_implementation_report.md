# round2 实现报告（PS2 recomp / GS 光栅后端增量）

- 分支：`feat/dx11-gs-backend`；基线 HEAD `ad1f68c`。
- 日期：2026-12-21；环境：Windows + PowerShell 7.6.4，VS2022 BuildTools 14.44.35207，CMake 4.4.4。
- 构建目录：`dx11_work\baseline_build`（复用既有 `_deps`，未删缓存、未 `--clean-first`、未清理 build 目录）。
- 本报告为新文件，**未覆盖** `dx11_work\03_impl\implementation_report.md`。

## 0. 硬性红线执行情况（删除操作审计）

- 本轮**未删除/清空/覆盖任何既有文件、目录、代码、文档、日志、构建产物或历史产物**。
- 未使用 `rm / Remove-Item / del / rmdir / git clean / git reset --hard / git checkout -- .`；未删 CMakeCache、`_deps`、build 目录或临时/日志文件。
- 既有 DX11 后端、GSCpuBackend 的旧路径全部保留；新行为以 env/开关条件分支接入，旧代码原文留在分支里。
- 新增源码/文档用新路径；修改既有文件均为保留式修改（原逻辑保留，新逻辑并列或开关接入）。
- 删除操作计数：**0**。

## 1. 文件清单（新增 / 修改，行数）

### 1.1 新增（OpenGL GS 后端，`PS2X_ENABLE_OPENGL` 默认 OFF）

| 绝对路径 | 行数 | 角色 |
| --- | --- | --- |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\gl\gs_gl_functions.h` | 80 | GL3.3 最小函数指针表（不引第三方库；`wglGetProcAddress` + opengl32.dll 自取） |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\gl\gs_gl_context.h` | 41 | WGL 上下文声明（隐藏窗口 + 自有 HGLRC，保存/恢复先前上下文） |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\gl\gs_gl_context.cpp` | 258 | 上下文实现：legacy 取 ARB 入口 → 逐级 4.6/4.3/3.3 core；GDI Generic / <3.3 / 着色器失败 → `ready_=false` 粘性回退；非 WIN32 桩返回 false |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\gl\gs_gl_backend.h` | 66 | `GSGlBackend` 声明 + `CreateGSGlBackend` / `IsGlBackendRequestedFromEnv` |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\gl\gs_gl_backend.cpp` | 318 | 后端实现：持有 `GSCpuBackend cpu_`，16 虚方法默认委托 CPU；GPU 光栅 `PS2X_GL_GPU_RASTER=1` 解锁（默认关）；保守 `AcceptableForGl`；VS/FS GLSL 330，VBO+VAO，顶点累积；Present 仍走 `cpu_->Present` |

### 1.2 修改（保留式，git diff numstat：增/删）

| 绝对路径 | 增 | 删 | 说明 |
| --- | --- | --- | --- |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\CMakeLists.txt` | 19 | 0 | `option(PS2X_ENABLE_OPENGL ... OFF)`；gl 两源加入 `ps2_runtime`；编译定义 `PS2X_ENABLE_OPENGL=1`；WIN32 链 `opengl32` |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\dx11\gs_dx11_backend.h` | 15 | 0 | 计数只读访问器、`BindAndDrawGroup`/`MaybeLogStats` 声明、`gpuWroteSinceSync_`(mutable) |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\dx11\gs_dx11_config.h` | 19 | 0 | 7 个 round2 配置字段（含默认值注释） |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include\runtime\gs\dx11\gs_dx11_eval.h` | 1 | 0 | `GSDx11EvalContext.enableTextureSample` 字段 |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\dx11\gs_dx11_backend.cpp` | 311 | 21 | 去每图元排空、精确脏页、合批 Draw、门控、Present 跳拷、统计日志；新增 `FillCbFromBatch`/`FillVertsFromBatch`/`DrawStateSig`/`MakeDrawStateSig`/`EstimateTargetPagesPrecise` |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp` | 9 | 0 | 7 个新 env 解析（静态单次缓存） |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\dx11\gs_dx11_eval.cpp` | 3 | 4 | tme 早拒门控：`tme && !ctx.enableTextureSample` |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\gs\gs_frontend.cpp` | 13 | 0 | GL include/工厂分支/`dynamic_cast` 绑显示寄存器；原有 cpu/dx11 路径保留 |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\ps2_runtime.cpp` | 44 | 11 | `UploadFrame` 上传优化（直传省全帧拷贝；按需清零；`s_uploadBufferZeroed` 标志） |
| `C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\src\lib\ps2_vif1_interpreter.cpp` | 60 | 6 | pending-image 吞块加 legacy 开关；DIRECT/DIRECTHL R15 欠账结算；FLUSH 语义注释 |

> 说明：numstat 的“删”为同文件内被替换的行，**不是文件删除**；既有实现未被整段移除。

## 2. P0-A 新增 OpenGL GS 后端（落点）

- 工厂入口：`gs_frontend.cpp` `CreateDefaultRasterBackend`（`:117-120`）：`#if defined(PS2X_ENABLE_OPENGL)` 下先判 `IsGlBackendRequestedFromEnv()`（`PS2X_GS_BACKEND=gl` 或 `PS2X_GS_GL=1`），命中才 `CreateGSGlBackend(regs)`；否则走原有 DX11/CPU 路径。
- 上下文：`gs_gl_context.cpp` `Initialize()`（`:55-141`）注册隐藏窗口 → 选像素格式 → legacy `wglCreateContext` 取 `wglCreateContextAttribsARB` → 逐级 `{4,6},{4,3},{3,3}` core；`DetectVersion()`（`:143-158`）解析 renderer/version，`GDI Generic` 或 major<3 / (3, <3) 判不可用；`LoadFunctions()`（`:160-243`）必需核心入口缺一即回退。`MakeCurrent()`（`:245-255`）保存线程原 HDC/HGLRC，`ReleaseCurrent()`（`:257-267`）恢复。
- 后端：`gs_gl_backend.cpp`
  - 构造（`:72-77`）建 `cpu_`；读 `PS2X_GL_GPU_RASTER`（默认关）、`PS2X_GL_DEBUG`（默认关）。
  - `Initialize()`（`:98-125`）先 `cpu_->Initialize`；GL 上下文/管线任一失败即 `glReady_=false`，后续全部委托 CPU。
  - `AcceptableForGl()`（`:205-228`）保守放行：无纹理/无混合/无 FGE/无 AA1/无 pabe/无 fst/无 dthe/colclamp 开；FB PSM 仅 CT32/CT24/CT16/CT16S；深度仅 Z 关闭或 ZTST=Always；其余回退 CPU。
  - `Submit()`（`:265-273`）未就绪/未解锁/不可接受 → `cpu_->Submit`；否则 `AppendQuad` 累积。`FlushPendingGl()`（`:248-263`）在 Flush/TextureFlush/Sync/BeginTransfer/UploadImage/Present 边界冲刷，不在每图元上传/回拷/`glFinish`。
  - 其余 12 个虚方法（LoadClut/BeginTransfer/UploadImage/ClearFramebuffer/Consume/ReadVram/WriteVram/Snapshot/GetTransferSnapshot 等）默认委托 `cpu_`。
- CMake：`ps2xRuntime/CMakeLists.txt` `:446-460`。
- 未做（缺口，见 §8）：纹理采样/CLUT 查表、深度附件 FBO、PBO 轮换 + `GL_SYNC_FENCE` 延迟取帧、按完整状态键合批、PSM/swizzle 写入口径对齐。当前 GPU 路径仅渲染无纹理纯色图元的占位管线，且默认关闭。

## 3. P0-B DX11 六项根因修复（落点；每项配 kill-switch，旧代码保留）

### 3.1 去每图元排空（R2-1）
- 旧行为：`BindAndDrawBatch()` 每图元 `cpu_->Flush(); cpu_->Sync(Finish); vram_->PushGpu();`。
- 新行为：`FlushPending()`（`gs_dx11_backend.cpp:772-793`）在进入绘制循环前做一次 CPU 排干 + `PushGpu()`；`BindAndDrawBatch`（`:566-581`）内仅在 `batchFlushDrain=false` 时走旧逐图元排空。
- 开关：`PS2X_DX11_BATCH_DRAIN`（默认 1；=0 回退旧行为）。

### 3.2 精确脏页（R2-2）
- 旧 `EstimateTargetPages`（`:53-61`）按整行 `fbw*64*bpp` 标脏，小三角形标脏大片页。
- 新增 `EstimateTargetPagesPrecise`（`:66-86`）：逐行按 bbox `[minX, maxX+1)` 像素区间换算到 8K 页并合并；`Submit`（`:364-383`）按 `preciseDirtyPages` 分支。旧函数保留。
- 开关：`PS2X_DX11_PRECISE_PAGES`（默认 1；=0 回退整行估算）。

### 3.3 合批 Draw（R2-3）
- 新增 `DrawStateSig`（`:90-107`）+ `MakeDrawStateSig`（`:109-130`）：状态键覆盖 fbp/fbw/psm/zbp/zpsm/tex0(tbp0/tbw/psm/tw/th/csa)/tex1.mmin/alpha/prim/flags/scissor/ztst/zmask/ate/atst/afail。
- `BindAndDrawGroup`（`:695-770`）：同签名连续图元累积进顶点环，一次 `Draw(4*n)`；环分配失败返回 false。`FlushPending`（`:796-817`）按 `sameStateBatching` 分组，失败回退逐图元 `BindAndDrawBatch` 并按序委托 CPU。
- 开关：`PS2X_DX11_SAME_STATE_BATCH`（默认 1；=0 回退逐图元 Draw）。
- 待审风险：状态键是否遗漏影响 OM/纹理/混合/深度的字段（如 CLUT slot/失效序号、colclamp、date、pabe、fba、dthe、fbmsk、abae），见 §8 与 agx prompt 第 1 条。

### 3.4 纹理 / 混合 / 深度门（R2-4）
- `PrepareEvalContext`（`:298-328`）：`ctx.enableHwBlend=config_.hwBlendOpen`、`ctx.enableTextureSample=config_.enableTextureSampling`。
- `gs_dx11_eval.cpp:191`：tme 早拒改为 `if (st.prim.tme && !ctx.enableTextureSample)`；纹理 PSM/重叠判定保留为路径放开时使用。
- 混合：`eval.cpp:226-238`，`!ctx.enableHwBlend` 时仍拒 `AbeUnsupported`；`mapBlend`/blend state 既有路径保留。
- 深度门保持保守：仅放行 `ZMSK=1 && ZTST==1(Always)`（`eval.cpp:205-209`）；未证明安全的只读 Z 测试 / ztst=0,2,3 一律回退 CPU；未用常数 z=0 冒充深度测试。
- 开关：`PS2X_DX11_TEXTURE_SAMPLE`（默认 0）、`PS2X_DX11_HW_BLEND`（默认 0）。
- 未做（缺口）：只读 SRV 采样副本（`CopyResource` 或双 buffer 轮换）尚未接入；CLUT 缓存槽 GPU 上传待定。

### 3.5 Present 少拷贝（R2-5）
- 新增 `gpuWroteSinceSync_`（`backend.h:116`，mutable，`mtx_` 保护）。`Present`（`backend.cpp:483-504`）：`regionPresentPull=true` 且自上次回拷以来无 GPU 写入时跳过 `PullGpu()`；有 CPU 回退图元 / ReadVram / Snapshot / 区域外脏页由对应路径主动 `PullGpu()`（`BeginTransfer:416-430`、`UploadImage:432-439`、`ReadVram:529-536`、`SnapshotVram:552-558`、`WriteVram:538-550`、`ClearFramebuffer:506-519`）。`Sync`（`:463-481`）回拷后清标志。
- 开关：`PS2X_DX11_REGION_PULL`（默认 1；=0 恢复整块回拷）。
- 拷贝量级（设计目标，未真机计量）：旧路径 Present 先 `PullGpu()` 整块 4 MiB 回 host，再 `cpu_->Present` 生成 `std::vector<uint8_t>` 交 `UpdateTexture`（`ps2_runtime.cpp:547/585`），每帧至少一次 4 MiB 量级双向拷贝；新路径在无 GPU 写入时跳过该次整块回拷，仅按显示区域/脏页子集处理。

### 3.6 可观测性 + 线程安全（R2-6）
- 公开只读访问器：`AcceptedCount()/FallbackCount()/ClutSkipCount()/RejectCount(reason)`（`backend.h:62-68`）。
- `MaybeLogStats()`（`backend.cpp:847-865`）：`statsLogging=true` 时按 `diagIntervalFrames`（`PS2X_DX11_DIAG_INTERVAL`，默认 60）周期 stderr 打印 accepted/fallback/clutSkip 与各 reject 计数；默认关，关闭时热路径无额外采样。
- 解绑：legacy 与 group 路径绘制结束均清 t0..t3 SRV（`backend.cpp:670-671`、`:745-746`、`:691`、`:768`）并 `UnbindUav`，防止状态粘连。
- 锁序保持 `GS::m_stateMutex → backend mtx_ → GSCpuBackend 内部锁`；未引入新的 EE/VIF1 等待阻塞点。设备丢失 sticky 语义保留：`OnDeviceLost`（`:867-877`）置 `deviceLost_/dxReady_=false` 并关停环/着色器/vram/device；错误码含 DEVICE_HUNG/DRIVER_INTERNAL_ERROR 的既有判定未改。
- 开关：`PS2X_DX11_STATS`（默认 0）。

## 4. P0-C VIF1 DMA 卡死 + VU1 审查（落点）

### 4.1 VIF1（R2-36..R2-40）
- 文件：`ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`。
- 旧顶部吞块（原 `:311-336`）包进 `if (LegacyPendingImageEnabled() && m_vif1PendingPath2ImageQwc != 0u)`（`:330-355`）。`LegacyPendingImageEnabled()`（匿名 namespace，`:12-19`）读 env `PS2X_VIF1_LEGACY_PENDING_IMAGE=1`，**默认 false**；旧吞指令流行为仅诊断/对照时显式恢复。
- 默认 R15 语义：DIRECT/DIRECTHL 分支（`:510-572`）先用 `settleQw=min(pending, qwCount)` 从本包载荷开头切出补包 IMAGE 提交（`:531-547`），剩余 `remainQw` 才作为本包 DIRECT 解析（`:549-562`）；pending 欠账只在 DIRECT 间兑现，不再吞 UNPACK/MSCAL/FLUSH/NOP。截断（truncated）时 `pos=sizeBytes` 退出（`:566-570`）。
- `pendingGifImageQwc()`（`:50-…`）按 tag NLOOP/FMT 解析多包 IMAGE qwc；保留旧逻辑分支。
- FLUSHE/FLUSH/FLUSHA（`:422-428`）保持 no-op：核对本仓库无异步 VIF1 worker/信号量队列（`PS2X_VIF1_ASYNC`、`g_waitTicks` 在源码中不存在），指令即收即提交，无需阻塞；注释写明结论，未引入等待/自旋。
- 等待/自旋点排查：`ps2_memory.cpp` `processVIF1Data` 调用点、`Kernel/Stubs/DMA.cpp`、`EeScheduler.cpp`、`ps2_runtime.cpp` 未发现针对 VIF1/DMA 完成的忙等自旋；GS.cpp 四处既有忙等循环（`:1277/:1286/:1295/:1304`）已带 `kTimeout=0x1000000` 有界等待，本轮未改。

### 4.2 VU1（R2-51..R2-64）
- 已审计范围：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`、`upper/`、`lower/`、`detail/`，`include/runtime/ps2_vu1.h`。
- 逐项核对结论（本轮**未做高置信度改动**，git status 无 VU1 文件修改）：
  - microAddressMask：VU1=0x3FFF、VU0=0x0FFF，口径一致；
  - E-bit 延迟槽、同 pair 上下位写同一 VF 时 upper 优先/lower 写抑制（`suppress_lower_vf`）路径与设计一致；
  - MSCAL/MSCNT 的 TOP/DBF 双缓冲切换、XTOP/XITOP 口径一致；
  - MAXi/MINIi clamp、I 寄存器 lane 读取、ESIN/EFU 多项式与角度约化、分支 hazard 未发现与 digest 条目直接冲突的明显自相矛盾处。
- 已知缺口（待真机/单测闭环，见 §8）：I 寄存器按 float 存储是既有设计（牵动 FTOI/ITOF），本轮未改；ESIN/EFU 精度、I 读不干净 lane、上下位 hazard 在无自动化单测覆盖下不下结论。

## 5. P1 无独显 / 纯 CPU 流畅化（落点）

- 文件：`ps2xRuntime/src/lib/ps2_runtime.cpp` `UploadFrame`（`:532-586`）。
- env `PS2X_UPLOAD_OPTIMIZE`（静态一次性解析，热路径不反复 getenv；默认开，=0 回退旧行为）。
- 满宽高且行连续：`UpdateTexture(tex, s_scratch.data())` 直传，省一次全帧 RGBA 转换/拷贝与整帧清零（`:540-548`）。
- 非直传路径：非满宽或缓冲未清零才整帧 `std::fill`；满宽但高度不足时只清零尾部行（`:557-582`）；`s_uploadBufferZeroed` 跟踪缓冲清零状态。
- 未做（缺口，§8）：GSCpuBackend Present 侧脏行/扫描线缓存转换；AVX2 opt-in + CPUID.7 EBX bit5 探测（基线便携不动，禁 `-march=native`）；未重复 digest R2-7 已证伪的实验（std140 UBO 替代 glUniform、整条管线状态缓存跳过 setter、TEXFLUSH no-op、DYNAMIC_RING 翻开）。

## 6. 开关 / 环境变量表

| env 名称 | 默认 | 作用 | 回退方式 |
| --- | --- | --- | --- |
| `PS2X_GS_BACKEND` | `cpu` | 选 GS 光栅后端：`cpu`/`dx11`/`gl`（`gl` 需 `PS2X_ENABLE_OPENGL=ON` 编译） | 不设或 `cpu` → GSCpuBackend |
| `PS2X_GS_GL` | `0` | =1 等价 `PS2X_GS_BACKEND=gl` | — |
| `PS2X_GL_GPU_RASTER` | `0` | 解锁 GL GPU 光栅路径；关则 GL 后端全部委托 CPU | 不设 → 纯 CPU |
| `PS2X_GL_DEBUG` | `0` | GL 初始化/着色器诊断 stderr 输出 | — |
| `PS2X_DX11_BATCH_DRAIN` | `1` | 批边界一次性排空；=0 回退旧逐图元 Flush/Sync/PushGpu | 旧路径保留 |
| `PS2X_DX11_PRECISE_PAGES` | `1` | 按 bbox 像素区间精确脏页；=0 回退整行估算 | 旧 `EstimateTargetPages` 保留 |
| `PS2X_DX11_SAME_STATE_BATCH` | `1` | 同状态键合批 `Draw(4*n)`；=0 回退逐图元 Draw | 旧 `BindAndDrawBatch` 保留 |
| `PS2X_DX11_TEXTURE_SAMPLE` | `0` | 解锁纹理采样只读副本路径（本期副本未接入，开启仍保守回退） | 关 → tme 回退 CPU |
| `PS2X_DX11_HW_BLEND` | `0` | 放开硬件混合门（走既有 mapBlend/blend state）；不支持组合仍回退 | 关 → abe 回退 CPU |
| `PS2X_DX11_REGION_PULL` | `1` | Present 无 GPU 写入时跳过整块 PullGpu；=0 恢复整块回拷 | 旧行为保留 |
| `PS2X_DX11_STATS` | `0` | 周期打印 accepted/fallback/clutSkip/reject 计数 | — |
| `PS2X_VIF1_LEGACY_PENDING_IMAGE` | `0` | =1 恢复旧顶部吞 IMAGE qword 行为（诊断对照）；默认 R15 语义 | 关 → R15 |
| `PS2X_UPLOAD_OPTIMIZE` | `1` | 上传直传 + 按需清零；=0 回退整帧清零 + 逐行 memcpy | 旧路径保留 |

既有 env（未改动）：`PS2X_GS_DX11`/`PS2X_DX11`（DX11 别名）、`PS2X_GS_COMPARE`、`PS2X_GS_FAIL_TEST`、`PS2X_DX11_BATCH`、`PS2X_DX11_CLUT_SLOTS`、`PS2X_DX11_DIAG_INTERVAL`、`PS2X_DX11_CPU_ASYNC`、`PS2X_DX11_WARP` 等。

## 7. 构建 / 冒烟 / 自检结果

### 7.1 四配置增量编译（复用 `baseline_build`，未删缓存/`_deps`/build 目录）

| 配置 | CMake 缓存项 | 结果 | 日志（绝对路径） |
| --- | --- | --- | --- |
| A | `PS2X_ENABLE_DX11=ON`, `PS2X_ENABLE_OPENGL=OFF` | **通过**；0 新增 C 编译警告/错误 | `C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round2_build_dx11_on_gl_off.log` |
| B | `PS2X_ENABLE_DX11=OFF`, `PS2X_ENABLE_OPENGL=ON` | **通过**；0 新增 C 编译警告/错误 | `C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round2_build_dx11_off_gl_on.log` |
| C | `PS2X_ENABLE_DX11=ON`, `PS2X_ENABLE_OPENGL=ON` | **通过**；0 新增 C 编译警告/错误 | `C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round2_build_dx11_on_gl_on.log` |
| D | `PS2X_ENABLE_DX11=OFF`, `PS2X_ENABLE_OPENGL=OFF` | **通过**；0 新增 C 编译警告/错误 | `C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round2_build_both_off.log` |

- 既有基线链接警告（非本轮引入，不计新警告）：`LNK4006` ×2（raylib/USER32 `CloseWindow`/`ShowCursor` 重复定义）、`LNK4088`（/FORCE 生成映像）。
- 备注：A 配置首轮编译曾出现 `C2039 texa 不是 GSContext 成员` 与 `C4805 bool|int`，已修正（状态键改用 `test.ate`、bool 显式转 `1u/0u`）；二次增量编译干净。日志中保留首轮历史行，最终编译无新增警告。
- 最终 `CMakeCache.txt` 值：`PS2X_ENABLE_DX11:BOOL=ON`，`PS2X_ENABLE_OPENGL:BOOL=OFF`（即配置 A）。
- 测试目标：`ps2x_tests` 在基线缓存中 `PS2X_BUILD_TEST:BOOL=OFF`，对应 `.vcxproj` 未生成，构建返回 `MSB1009 项目文件不存在`（日志 `C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round2_build_tests.log`）；本轮未翻转该缓存开关。

### 7.2 冒烟 / 自检（本机实测，非真机出帧）

- **runner 冒烟（已验证）**：`ps2EntryRunner.exe --help` 正常初始化 raylib 5.5 / GL 后端，无 0xC0000005 崩溃、无挂起；退出码 0。
- **DX11 自检（已验证）**：`dx11_selfcheck.exe`（源码 `dx11_work\03_impl\smoke\dx11_selfcheck.cpp`，二进制不入库）：device OK（HARDWARE，feature level `0xb100`=11.1）；VS shader COMPILED；PS shader COMPILED；退出码 0。说明本轮改动未破坏既有 DX11 设备/着色器编译链路。
- **GL 自检（已验证）**：`gl_selfcheck.exe`（源码 `dx11_work\03_impl\smoke\gl_selfcheck.cpp`，二进制/obj 不入库）：
  - context OK：renderer=`Intel(R) HD Graphics 4400`，version=`4.3.0 - Build 20.19.15.4531`；
  - VS COMPILED、FS COMPILED；program LINKED；FBO COMPLETE（0x8CD5）；
  - 离屏清屏读回像素 RGBA=(51,102,204,255)（= 清屏色 0.2/0.4/0.8×255）；**STATUS: PASS**，退出码 0。
- 自检 exe/obj 位于 smoke 目录与 Release 构建目录，未纳入 git 提交。

## 8. agx 审查回执

- prompt：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\agx_review\round4_prompt.md`（变更清单 + 6 条审查重点 + 本地验证清单）。
- 回执：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\agx_review\round4_reply.md`（另存 `round4_reply_attempt2.md`）。
- **结论：agx 上游阻断，未取得审查。** 两次请求均返回 `code=1060 Precondition check failed.`（上游前置条件瞬时拒绝；diag：channel=webchannel http_status=200，bl=boq_gemini-web-uiserver_20261218.13_p0，proxy=127.0.0.1:65532）。回执原文已落盘，待主控安排独立审查子代理复核后再修。

## 9. 已验证 / 未验证（需真机）分栏

### 已验证（本机编译/自检）
- 四种 CMake 配置增量编译通过、0 新增 C 警告；链接仅历史 LNK 警告。
- runner `--help` 冒烟不崩不挂。
- DX11 设备创建（HARDWARE 11.1）+ VS/PS HLSL 编译通过。
- GL 上下文创建（Intel HD 4400，GL 4.3）+ GLSL 330 编译/链接 + FBO 离屏 + 读回像素正确。
- 代码路径接线：env 工厂、GL/DX11/CPU 三分支绑定、VIF1 legacy 开关与 R15 结算分支可编译可达。

### 未验证（需真机 / 实游戏闭环）
- GL / DX11 GPU 光栅**出帧正确性**：纯色/几何覆盖、RGBA 色彩、与 CPU 后端逐像素对比（`PS2X_GS_COMPARE`）。
- 纹理采样与 CLUT：CT32/CT24/CT16/CT16S/T8/T4 解码、CLUT 256×1 查表、CLUT 失效序号并入纹理缓存键；DX11 只读 SRV 副本未接入。
- 混合：alpha 组合、双源混合、alpha>128 路径；深度：Z 写入/只读测试、反深度归一化（HW_RT 未完成前深度门保持保守回退）。
- GL 独立 HGLRC 与 raylib 上下文**长期共存**（反复 MakeCurrent/恢复）、PBO 轮换 + Fence 延迟取帧未实现。
- 真实游戏 VIF1 DMA 流：DIRECT/DIRECTHL 欠账结算、MSCAL/MPG/UNPACK 序列、VU1 程序上传与执行；EE 是否仍卡在 GS/VIF1 同步、vsync 是否推进、是否黑屏，需真机观察。
- VU1：I 寄存器 float 存储口径、ESIN/EFU 精度、I 读不干净 lane、上下位 hazard 未被自动化单测覆盖。
- 纯 CPU 上传优化的帧耗时/带宽收益未做基准测量；GSCpuBackend 脏行缓存转换、AVX2 opt-in 未实现。

## 10. 已知缺口与建议下一步

1. **审查闭环**：agx 1060 阻断期间，优先由独立审查子代理核对 §3.3 状态签名完备性、§4.1 VIF1 结算边界、§3.6 线程安全与设备丢失 sticky。
2. **GL 后端补齐**：纹理/CLUT 采样表、深度附件 FBO、完整状态键合批、双 PBO + `GL_SYNC_FENCE` 延迟取帧、PSM/swizzle 写入口径对齐 CPU 后端；每步保留回退 CPU 路径。
3. **DX11 后端补齐**：只读 SRV 采样副本（`CopyResource`/双 buffer 轮换）打通 t0/t1；CLUT 槽 GPU 上传；在真机对比基础上逐步放宽混合/深度门。
4. **VIF1/VU1 单测**：翻转 `PS2X_BUILD_TEST=ON` 构建 `ps2x_tests`，补充 DIRECT 欠账结算、截断多包、典型 VU1 指令序列（XGKICK 结束条件、pair 写抑制、MAX/MIN clamp）用例。
5. **CPU 流畅化**：GSCpuBackend Present 脏行/扫描线缓存转换；AVX2 仅 opt-in + CPUID 探测，基线便携不动；禁止 `-march=native`。
6. **观测性**：把 `AcceptedCount/FallbackCount/RejectCount` 接入 debug 面板（当前仅 stderr 周期日志，`PS2X_DX11_STATS=1`）。
