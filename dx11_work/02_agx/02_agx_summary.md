# 02_agx 取码总结（第 2 棒：agx → 代码包）

- 产物目录：`C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\`
- 代码包：`C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\code\`（清单见 `code\manifest.md`）
- 会话：agx conversationId `c_3f8e1cee3bcf9228`，**26 轮**同一对话续问；回执模型全部 **4 Neon（pro, effort=max）**，无 Hydrogen 冒充。
- 目标：在 `ps2recomp`（上游干净克隆 HEAD a25c97a，raylib 5.5 FetchContent 前端，GS 后端仅 `GSCpuBackend`）之上增加实验性 DX11 GS 光栅后端 + 老电脑优化 + 全游戏适配回退。

## 1. 方案要点

1. **包裹式后端**：新建 `GSDx11Backend` 实现 `GSRasterBackend`，内部持有一个 `GSCpuBackend` 作为完整回退；GPU 路径失败/被漏斗拒绝时按序交回 CPU，不重写 GS 全量光栅。
2. **VRAM 双副本 + 页粒度**：4MB GS 本地内存放一个 structured UAV buffer；`gpuColor_/gpuZ_`（GPU 写过待下载）、`hostNewer_`（CPU 写过待上传），8KB 页粒度 `PageSet`；`PushGpu/PullGpu` 按脏页同步。
3. **SM5 无 interlock 的保序**：无 fragment interlock、无 fp64；每图元一次 `Draw(4,1)` 单图元对每像素最多光栅化一次，draw 内 per-word RMW 无竞争；16-bit PSM 保留掩码用 16-bit 原子半字 RMW；Z 用 double-single（双单精度）插值。
4. **准入漏斗（eval）**：28 项拒绝理由；设备未就绪、图元类型（仅三角/条带/扇形）、scissor、PSM、mask、scanmsk、Z 写/测、DATE、ATE、AFail、PABE、FBA、FGE、DTHE、COLCLAMP、AA1、ABE、纹理 PSM/配置/页重叠、退化剔除、能力缺失、混合状态、bbox 重叠、纹理未落地等任一不满足即回退 CPU。
5. **未验路径默认 OFF**：HW_RT、批处理合批、环复用、D1D2 双通道、GPU 时间戳/重叠历史、GPU 清屏、纹理反馈页；设备/着色器初始化失败自动回退 CPU；不按单游戏硬编码 hack；不改纯虚签名。
6. **呈现边界**：一期 DX11 后端 Present 不建独立交换链；GPU 脏页 PullGpu 回拷 host 后，由被包裹 CPU 后端产出 `PresentationFrame` 交 raylib；二期再议 `IDXGISwapChain1`。

## 2. 文件 → 落点映射

落点根：`ps2xRuntime/`。完整度/坐标/台账标注见 `code\manifest.md`。

| 包内文件 | 落点 |
|---|---|
| `include/runtime/gs/dx11/gs_dx11_config.h` | `include/runtime/gs/dx11/` |
| `include/runtime/gs/dx11/gs_dx11_regs.h` | 同上 |
| `include/runtime/gs/dx11/gs_dx11_pages.h` | 同上 |
| `include/runtime/gs/dx11/gs_dx11_perf_ladder.h` | 同上 |
| `include/runtime/gs/dx11/gs_dx11_eval.h` | 同上 |
| `include/runtime/gs/dx11/gs_dx11_backend.h` | 同上 |
| `src/lib/gs/dx11/gs_dx11_config.cpp` | `src/lib/gs/dx11/` |
| `src/lib/gs/dx11/gs_dx11_device.h` / `.cpp` | 同上 |
| `src/lib/gs/dx11/gs_dx11_ring.h` / `.cpp` | 同上 |
| `src/lib/gs/dx11/gs_dx11_vram.h` / `.cpp` | 同上 |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 同上 |
| `src/lib/gs/dx11/gs_dx11_shaders.h` / `.cpp` | 同上 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 同上 |
| `src/lib/gs/dx11/shaders/gs_uav_common.hlsl` | 同上 `shaders/` |
| `src/lib/gs/dx11/shaders/gs_uav_vs.hlsl` | 同上 |
| `src/lib/gs/dx11/shaders/gs_uav_ps.hlsl` | 同上 |
| `patches/CMakeLists.ps2_runtime.patch.md` | 改 `ps2xRuntime/CMakeLists.txt` |
| `patches/gs_frontend.cpp.wiring.patch.md` | 改 `src/lib/gs/gs_frontend.cpp` |

## 3. 必须按真实源码核对/改写的不一致点

1. **CMake 目标名**：agx 初稿占位 `ps2xRuntime` 是错的；真实静态库目标为 `ps2_runtime`（`CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`，GS 源显式列 378–399）。补丁已按 `ps2_runtime` 更正。
2. **基类纯虚签名**（人工核实 `gs_backend.h:13–33`，逐字为准）：`Present` 返回 `PresentationFrame`（非 void）；`ClearFramebuffer(const GSContext&, uint32_t rgba)` 返回 `bool`；`ConsumeLocalToHostBytes(uint8_t*,uint32_t)` 返回 `uint32_t`；`ReadVram` 5 参；`WriteVram` 6 参。后端头/实现已对齐，落地前再比对一次。
3. **顶点/常量缓冲布局**：C++ `VsInputCpu`(56B) / `GsDrawCbCpu` 必须与 HLSL `VsInput` / `GsDrawCB` 逐字段对齐；`VsInput.uv` 是 uint2 而 `GsvIn.uv` 是 float2；输入布局 7 元素（POSITION float2@0 / COLOR float4@8 / TEXCOORD0 float2@24 / TEXCOORD1 float@32 / TEXCOORD2 uint2@36 / TEXCOORD3 float@44 / TEXCOORD4 float2@48）。
4. **双路径待二选一**：顶点输入存在 cbuffer 三顶点数组与环缓冲 `VsInput` 两套路径；`zDs/vZBits` 双路径冗余（A9）。
5. **枚举映射**：eval 头自枚举镜像 D3D11 值，Device/Shaders 层需做 `ToD3DBlendOp/ToD3DBlendFactor/ToD3DCompFunc` 映射（shaders.cpp 已含转换函数，落地前核对取值）。
6. **工厂读环境变量口径**：`CreateGSRasterBackendFromEnv` 内部重读 `LoadGSDx11ConfigFromEnv()`，未使用传入 config；`CreateGSDx11Backend(config)` 收到 config。属 agx 回执口径，落地前确认是否统一。
7. **私有头污染**：后端公有头不得引 `d3d11.h/windows.h`；`d3d11_1.h/dxgi1_2.h` 只在 device 实现侧头。

## 4. 未验证 / 高风险点（交第 3 棒重点核）

- **A4**：Read/WriteVram/偏移为线性占位，PS2 页/块 swizzle 未与 `GSCpuBackend` 对齐；落地前必须对齐，否则纹理/读写错乱。
- **A5**：`hasZ = !zmask` 漏只读 Z 测试（ztst!=1）；应 `(!zmask)||(ztst!=1)`。
- **A6**：M1 UAV 放行写 Z 口径偏宽；swizzle 对齐前 M1 仅放行无写 Z。
- **A7**：CLUT 备忘录未比 tbp0/tbw/psm；compare 模式 refCpu_ 未接。
- **A8**：device 生命周期状态机（Never/Ok/TransientFail/PermanentFail）头已声明，`.cpp` 的 Initialize/MarkLost 未同步；瞬态失败重试退避未落地。
- **整数 Z 缺口**：HLSL VS z=0.0、PS 不写 SV_Depth；双单精度 Z 插值/比较方向依赖反深度前提，待实测。
- **混合 alpha>128 路径未贯通**：backend 调 `mapBlend` 未逐顶点判 As>128；eval 内 `alphaOver128` 初值误取 `prim.tme`。
- **纹理/CLUT 缓存未落地**：t0/t1 SRV 当前绑 null，eval 已对 `tme` 早拒回退 CPU；CLUT 自 RT 取回退一期不做。
- **结构化动态缓冲 SRV 探测格式 UNKNOWN**；双源混合探测未绑 RT 格式；`SampleTex` 线性过滤条件 `g_texClamp.w < 2u`。
- **编译基线**：`/fp:fast` 破坏 VU1 浮点 bit-exact；纪要口径禁 `/fp:fast`、基线 x86-64-v2、AVX 运行时 CPUID 探测失败回退 SSE4.2；现有 ReleaseMode.cmake 需复核。
- **网关不稳定**：26 轮中多次 SSL(35)/空载荷，等待 15–30s 重试成功；长文件截断后续问拼接，回执未冒充完整。

## 5. 明确不做 / 降级部分

- 一期不做：EE 调度、DMA 通道、IOP、VU1 微码、JIT/静态重编译器、音频解码、FMV 播放优化（超出 GS 后端范围）。
- 未验路径默认 OFF：HW_RT、批处理合批、环复用、D1D2、GPU 时间戳、GPU 清屏、纹理反馈页特殊处理、per-frame 探针/调研开关。二期/未落地开关（头未存字段，cpp 解析或占位）：`PS2X_DX11_RUNBATCH`（整轮 run 级槽位上传）、`PS2X_DX11_INST_SLOT`（静态实例 VB）、`PS2X_DX11_PRESENT_INTERVAL`（交换链同步间隔）；`PS2X_DX11_STAT_EVERY` 已解析并存入统计周期 `diagIntervalFrames`；别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1` 同义启用 DX11。未落地项运行时行为【实现待定】。
- 回退 CPU：图像传输、CLUT 加载、线段、点、不支持格式；精灵（sprite）一期在漏斗内回退 CPU（上游 GPU 路径待纹理缓存解锁后再议）。
- Present：一期不建 DXGI 交换链，不交 GPU 直出帧；`PS2X_DX11_PRESENT_INTERVAL` 留二期。
- LOCAL→HOST 不建模：`ConsumeLocalToHostBytes` 口径按直达 store；Read/Write/Snapshot 供调试面板/GS recorder。

## 6. 验证步骤（建议第 3 棒顺序）

1. **静态接入**：按补丁把 7 个 .cpp 与 include/definitions/link 加入 `ps2_runtime`；HLSL 拷到输出 `shaders/`；`-DPS2X_ENABLE_DX11=ON` 配置。
2. **编译闭环**：先 ReleaseMode 无 `DX11` 构建确认 CPU 路径零改动；再开 DX11 编译，消除头/布局/枚举映射错误。
3. **着色器编译**：`D3DCompileFromFile` vs_5_0/ps_5_0 通过；输入布局与 `VsInput` 56B 步长一致；点/线性采样器创建成功。
4. **回退优先验证**：`PS2X_GS_BACKEND=cpu` 行为与原版一致；DX11 设备/着色器失败时自动回退 CPU，画面不退化为黑块。
5. **漏斗计数**：跑简单图形，核对 accepted/fallback/各拒绝理由计数；确认 `tme` 图元被拒并走 CPU。
6. **VRAM 一致性**：compare 模式（`PS2X_GS_COMPARE=1`）逐 present 比对 VRAM；A4/A6 swizzle 对齐前不得开放纹理/写 Z 路径。
7. **老电脑基线**：记录各分辨率/档位帧率、批次数、驱动调用数、VU1/EE/IOP 线程耗时，作为优化前后对照。

## 7. 补读同步的新结论及对代码的影响

> 背景：第 1 棒初版纪要仅引用约 205/665 个 md；补读产出 `experience_digest_supplement.md`（补篇）与 `coverage_665.md`（全量清单）。补篇结论已在 agx 轮次 21（A–F）、22（G 头）、23（G 尾/H/I）回灌，并并入对应 code\ 文件。

1. **环境变量全集与别名**：补篇补全上游开关（`PS2X_DX11_BATCH_MAX/STAT_EVERY/SKIP_EMPTY/DYNAMIC_RING/PERF_PROBE/NULL_PS/FRAME_DIAG/PRIM_DIAG/COVERED_PX/HW_RT_SURVEY/SURVEY_EVERY/UPD_DIAG/UPD_EVERY/INST_SLOT/PRESENT_INTERVAL`）与别名 `PS2X_GS_DX11=1`。**影响**：`config.h/.cpp` 已追加字段与解析/钳位；一期默认 OFF，诊断开关关闭时零 QPC。
2. **合批口径**：上游包围盒闭区间不相交才合批、`DrawInstanced(4,N)`；一期 `BATCH=0` 恢复逐图元路径。**影响**：`enableBatching` 默认 false，backend `FlushPending` 逐图元发射；槽位/实例化 VB（`INST_SLOT`）一期不做。
3. **图元回退清单**：transfers/CLUT loads/lines/points/不支持格式明确回退 CPU；sprite 一期漏斗回退。**影响**：eval 仅放行三角/条带/扇形，其余 `PrimType` 拒绝。
4. **设备生命周期状态机**：`Never/Ok/PermanentFail/TransientFail` 替代旧版一次性 tried 锁存；瞬态失败有界重试。**影响**：`device.h` 已加枚举与字段；**A8 未同步进 device.cpp**，重试退避待第 3 棒补。
5. **VRAM 读取口径**：LOCAL→HOST 不建模；Read/Write/Snapshot 直达 store；CLUT 自 RT 取回退一期不做。**影响**：backend Read/Write/Snapshot 分发按此口径；LoadClut 标注 CLUT 纹理上传【实现待定】。
6. **自适应分辨率梯子**：两份口径并列（任务书“auto=坏” vs 实测 92%/97%/15s 锁），不预设 auto 可用。**影响**：`perf_ladder.h` 两口径并列，`PERF_LADDER=0` 默认关。
7. **老电脑优化补充项**：空图元/退化/bbox 零像素先 CPU 剔除（`skipEmptyMask`，一期只计数不剔除）；Present 仅在有脏颜色页时 PullGpu、不拉 gpuZ_；FINISH 单次冲刷往返；线程必须 stop 原子+CV+join、禁 detach；编译基线 x86-64-v2、禁 `/fp:fast`、AVX 运行时探测回退 SSE4.2。**影响**：config 增 `skipEmptyMask`；backend Sync/Present 按脏页回拷；线程红线记入后端注释；编译风险列入第 4 节。
8. **CMake 目标名更正**：占位 `ps2xRuntime` 更正为真实 `ps2_runtime`。**影响**：补丁 `CMakeLists.ps2_runtime.patch.md` 已按更正版写；agx 片段占位写法弃用。
9. **差异遗留（未出代码）**：backend 主类未实现上游独立交换链/SDL-Vulkan 保留路径（本项目无 Vulkan 设备可保留，失败只能回退 raylib/rlgl）；compare 模式 refCpu_ 未接线（A7）；CLUT 自 RT 取回退未做。这些在 summary 第 4/5 节标注，留后续轮次或第 3 棒按真实源码补。

## 8. 轮次台账（模型 / 截断）

逐轮 requestId/responseId/命令/疑点见 `../conversation.md`。回执模型全部 4 Neon；截断状态：

| 轮次 | 模型 | 截断 | 轮次 | 模型 | 截断 |
|---|---|---|---|---|---|
| 1 | 4 Neon | 否 | 14 | 4 Neon | 否（取代 r13 碎片） |
| 2 | 4 Neon | 否 | 15 | 4 Neon | 否（PS 待编译验证） |
| 3 | 4 Neon | 否 | 16 | 4 Neon | 回执 STREAMING，正文自检完整 |
| 4 | 4 Neon | 否 | 17 | 4 Neon | 是（backend.cpp 截断） |
| 5 | 4 Neon | 否 | 18 | 4 Neon | 是（BindAndDrawBatch 截断） |
| 6 | 4 Neon | 否 | 19 | 4 Neon | 否（COMPLETED） |
| 7 | 4 Neon | 否 | 20 | 4 Neon | 否（COMPLETED） |
| 8 | 4 Neon | 否 | 21 | 4 Neon | 是（补篇同步 A–F） |
| 9 | 4 Neon | 否 | 22 | 4 Neon | 是（补篇同步 G 头） |
| 10 | 4 Neon | 否 | 23 | 4 Neon | 否（COMPLETED，G 尾/H/I） |
| 11 | 4 Neon | 否 | 24 | 4 Neon | 是（自审台账 A1–A10） |
| 12 | 4 Neon | 否 | 25 | 4 Neon | 是（签名校正） |
| 13 | 4 Neon | 截断碎片（已弃用） | 26 | 4 Neon | 否（COMPLETED，A1/A2 补丁） |

## 9. code\ 文件清单（行数）

公有头 6：config.h 77 / regs.h 105 / pages.h 104 / perf_ladder.h 174 / eval.h 145 / backend.h 104。
实现 11：config.cpp 137 / device.h 86 / device.cpp 185 / ring.h 78 / ring.cpp 225 / vram.h 82 / vram.cpp 295 / eval.cpp 254 / shaders.h 68 / shaders.cpp 270 / backend.cpp 570。
HLSL 3：common.hlsl 210 / vs.hlsl 28 / ps.hlsl 200。
补丁 2：`patches/CMakeLists.ps2_runtime.patch.md` 59 / `patches/gs_frontend.cpp.wiring.patch.md` 86。
清单与台账：`code/manifest.md`。

## 10. 最关键取码结论（5–10 条）

1. DX11 后端应做成包裹 `GSCpuBackend` 的分发层，GPU 只接三角形；传输/CLUT/线/点/不支持格式全部回退，避免重写 GS 光栅。
2. SM5 无 interlock/fp64 下，保序靠每图元一次 Draw + 16-bit 半字原子 RMW + double-single Z；不要假设可做 fragment interlock 或 fp64 插值。
3. 未验路径（HW_RT/合批/环复用/D1D2/GPU 时间戳/清屏）必须默认 OFF，漏斗拒绝即回退 CPU；不按单游戏硬编码 hack。
4. 真实 CMake 目标是 `ps2_runtime`，不是 agx 初稿的 `ps2xRuntime`；7 个 dx11 .cpp 进该静态库，link `d3d11 dxgi d3dcompiler`。
5. 基类纯虚签名以 `gs_backend.h` 逐字为准：Present/ClearFramebuffer/Consume 返回值与 Read/WriteVram 参数个数曾被 agx 早期回执宽松化，已人工核实校正。
6. 纹理/CLUT 缓存尚未落地，t0/t1 SRV 为 null；一期 eval 对 `tme` 早拒回退 CPU，避免采样黑块（A2 已修）。
7. VRAM swizzle 未与 CPU 后端对齐（A4/A6）是当前最大正确性缺口；对齐前不得开放纹理/写 Z 路径，compare 模式逐 present 比对验证。
8. 设备生命周期状态机头已声明但 cpp 未同步（A8）；瞬态失败有界重试退避未落地，一期靠 deviceLost 粘性回退 CPU。
9. 编译禁 `/fp:fast`（保 VU1 bit-exact），基线 x86-64-v2，AVX 运行时 CPUID 探测失败回退 SSE4.2；现有 ReleaseMode.cmake 的 `/arch:AVX2 + /fp:fast` 需复核。
10. 一期 Present 不建交换链，GPU 脏页回拷 host 后交 CPU 后端出帧；上游 SDL/Vulkan 保留与回退接线在本项目无对应点，不可照搬。

## 11. v2 第二轮补读同步的新结论及对代码的影响（2026-12-20）

> 详见 `code_v2/manifest.md` 与 `02_agx_sync_v2.md`；本节为摘要。v2 在 v1 `code/` 基线复制后修订，落盘 `code_v2/`。

**新结论落地：**
1. **FL 硬门槛**：上游 FL 列表虽含 10_x，但 shader 硬编码 vs_5_0/ps_5_0 且 PS UAV 写 VRAM，FL10.x 能建设备建不成 shader；本项目 device 仅要求 11_1/11_0，`<11_0` PermanentFail 回退 CPU，并探测 SM5/UAV/双源/NoOverwrite/结构化动态缓冲。
2. **设备生命周期 v2 落地（A8 已修）**：4 态状态机 `Never/Ok/TransientFail/PermanentFail`；`kMaxInitRetries=10`、退避 `kRetryBackoffCalls=120`（~2s@60Hz）；`IsDxReady()` 仅看真实设备态、不读 env；预算制设备移除检查保留。
3. **深度门收窄（A5/A6 已修/部分落地）**：eval 仅放行 `ZMSK=1 && ZTST==1(Always)`；M1 UAV 不写深度；写 Z 收窄二期 HW_RT（PS 写 `SV_Depth=float(zv)/16777216.0`，VS bbox z 不得取 0.0）。
4. **VRAM 读写委托（A4 部分落地）**：host 侧 Read/WriteVram 在 PullGpu 后走 `cpu_` swizzle 地址解析并标 HostNewer；vram 内线性偏移仅 UAV 占位；PS2 页/块 swizzle 表与 `GSCpuBackend` 对齐移植仍【实现待定】。
5. **CLUT 备忘录（A7 部分落地）**：补比 tbp0/tbw/psm；compare 模式 refCpu_ 接线、全调用转发、640 宽 stride 修正留第 3 棒。
6. **构建老电脑优化**：CMake 选项 `PS2X_FAST_MATH`（默认 OFF→`/fp:precise`，保 VU1 bit-exact）、`PS2X_AVX2`（默认 OFF→`/arch:AVX`，x86-64-v2 基线）；补丁见 `code_v2/patches/ReleaseMode.cmake.patch.md`。
7. **DXBC 磁盘缓存（设计，默认 OFF）**：`PS2X_DX11_SHADER_CACHE`；FNV-1a 64 键；`%TEMP%\zhz3_dx11_cache\<name>_<16hex>.dxbc`；Blob 落盘/回读二期。
8. **Present/设备丢失**：`PS2X_GS_PRESENT_FALLBACK` 默认 ON；`PS2X_DX11_SKIP_VK` 本项目无 VK 仅口径；前端不新增 VK/SDL/SwapChain，Present 仍回 raylib CPU 帧。
9. **性能墙口径**：HD4400 UAV 软光栅 ~1fps、uber-PS ~670ms/帧；null-PS 34k draws→3.5fps；逐图元 UAV draw 10.8µs；一期 M1 基线，HW_RT/合批/双通道/D1D2 默认全 OFF。
10. **其余约束**：HwAux cbuffer 16B 对齐 `static_assert`；16-bit 原子半字 RMW；dual-source 单 RTV；ATST 整数比较；诊断日志默认全关；RT-CLUT/LOCAL→HOST 一期不做。

**遗留（交第 3 棒）**：A4 swizzle 表移植、A7 compare 接线、A9 双路径收敛、A10 待实测放开、二期 HW_RT/环复用/fence/AVX CPUID/DXBC Blob 落盘；编译与 HLSL 实编验证未在本棒执行。
