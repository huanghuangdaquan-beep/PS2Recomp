# 02_agx 代码包 v2 清单（manifest）

- 会话：agx conversationId `c_3f8e1cee3bcf9228`，v1 共 26 轮；v2 第二轮补读续问 **4 轮**（27–30，同一对话 `-r`）。
- 回执模型：v2 全部 **4 Neon（pro, effort=max, webchannel, remy）**；无 Hydrogen 冒充。逐轮坐标见 `../conversation.md` 与下文。
- v2 触发：第 1 棒补读完成（665/665 md、20/20 extract、45/45 分片、未读 0、1782 条 FINDING），上游真源码抽出至 `dx11_work/ref/zhz3_src/`（303 文件）；agx 按上游源码核对/借鉴，签名仍以本项目 16 纯虚基类为准。
- 抽码原则：截断文件后续问拼接；结论落地到对应文件并在文件头注明来源轮次与坐标；未脑补回执缺失内容。
- 目标：在 `ps2recomp`（raylib 5.5 FetchContent 前端，GS 后端仅 `GSCpuBackend`）之上增加实验性 DX11 GS 光栅后端 + 老电脑优化 + 全游戏适配回退；未验路径默认 OFF，设备/着色器失败自动完整回退 CPU。

## 一、v2 轮次回执坐标

| 轮次 | requestId | responseId | 模型 | 状态 | 产出 |
|---|---|---|---|---|---|
| 27 | r_039519957a854ba2 | rc_b5c441b1900dd82b | Neon | COMPLETED | 10 条结论决策表；v2 `gs_dx11_device.h` 整文件 |
| 28 | r_4f776ab275cdcc75 | rc_413583af57dbb531 | Neon | 片段拼接 | `gs_dx11_device.cpp` 上半部（构造/状态机/Initialize/TryRecover） |
| 29 | r_c5f0a34c1f2f41a6 | rc_a37b293a1fad4530 | Neon | 片段拼接 | device.cpp 尾部（CheckDeviceRemoved/ProbeCaps/#endif）；eval v2 决策（B1/B2/B3/B4） |
| 30 | r_8cef23fdbaf9eee3 | rc_c3ac688870acfa43 | Neon | COMPLETED | ReleaseMode.cmake 选项补丁；DXBC 缓存设计；前端接线核对确认 |

## 二、代码文件清单（落点相对 `ps2xRuntime/`）

> 行数为 v2 落盘统计；完整度：完整 / 片段拼接 / 含【实现待定】占位。v1 来源坐标见 `../code/manifest.md`。

### 1. 公有头（include/runtime/gs/dx11/）

| 文件 | 行 | 完整度 | v2 变更 / 台账 | 来源 |
|---|---|---|---|---|
| `gs_dx11_config.h` | 71 | 完整 | v2 追加 `enableShaderCache/presentFallback/skipVk/ringBytes` 四字段；v1 字段保留 | v1 r5/r21 + v2 r29 口径 |
| `gs_dx11_regs.h` | 95 | 完整 | 无 v2 变更 | v1 r6 |
| `gs_dx11_pages.h` | 88 | 完整 | 无 v2 变更 | v1 r6 |
| `gs_dx11_perf_ladder.h` | 158 | 完整 | 无 v2 变更 | v1 r6/r23 |
| `gs_dx11_eval.h` | 127 | 完整 | 枚举/签名无改动；`ZWriteOrTest`、`TextureEnabled` 保留；`hasZ` 字段沿用 | v1 r7/r26 + v2 r29 核对 |
| `gs_dx11_backend.h` | 90 | 完整 | 16 纯虚签名以真实基类为准；非虚辅助接口保留；无 v2 签名变更 | v1 r17 |

### 2. 实现（src/lib/gs/dx11/）

| 文件 | 行 | 完整度 | v2 变更 / 台账 | 来源 |
|---|---|---|---|---|
| `gs_dx11_config.cpp` | 128 | 完整 | v2 解析 `PS2X_DX11_SHADER_CACHE`（默认 OFF）、`PS2X_GS_PRESENT_FALLBACK`（默认 ON）、`PS2X_DX11_SKIP_VK`（仅口径）、`PS2X_DX11_RING_BYTES`（16–64 MiB 钳位）；v1 别名/解析保留 | v1 r5/r21 + v2 r29/r30 |
| `gs_dx11_device.h` | 83 | 完整 | **v2 重构**：默认构造 + `Initialize(cfg)`；4 态状态机 `Never/Ok/TransientFail/PermanentFail`；`kMaxInitRetries=10`、`kRetryBackoffCalls=120`；`IsDxReady()` 不读 env；补 SM5/UAV、DXGI 适配器、双源/NoOverwrite/结构化动态缓冲探测；`LastError()` 访问器 | v2 r27 |
| `gs_dx11_device.cpp` | 286 | 片段拼接（r28 上半 + r29 尾部） | FL 门槛仅 11_1/11_0，`<11_0` PermanentFail；transient/permanent 分类与有界退避；预算制设备移除检查；ProbeCaps 全量探测；诊断日志默认关、失败仅写 lastError | v2 r28/r29 |
| `gs_dx11_ring.h` | 66 | 完整 | 无 v2 变更；环复用默认 OFF | v1 r10 |
| `gs_dx11_ring.cpp` | 201 | 完整 | 无 v2 变更；DYNAMIC 缓冲走 Map，未对动态缓冲调 UpdateSubresource；未实现 fence 前不跨帧复用 | v1 r10 |
| `gs_dx11_vram.h` | 67 | 完整 | 无 v2 接口变更 | v1 r11 |
| `gs_dx11_vram.cpp` | 260 | 完整（A1 保留 / A4/A6 占位） | A1 步长 4u 保留；v2/A4：host 读写已由后端委托 cpu_ swizzle，本类线性偏移仅 UAV 侧占位；v2/A6：M1 不写深度，写 Z 收窄二期 HW_RT；swizzle 表移植【实现待定】 | v1 r12/r26 + v2 r29 口径 |
| `gs_dx11_eval.cpp` | 229 | 完整 | **B1/A5**：深度门收窄为 `zmask && ztst==1`，只读 Z/ztst0/2/3 全回退；**B2/A6**：M1 不写深度注释 + SV_Depth 二期规则；**B3**：`alphaOver128` 初值改 false 逐顶点判；B4 A2 tme 早拒/双源单 RTV/ATST 整数比较保留 | v1 r8/r26 + v2 r29 |
| `gs_dx11_shaders.h` | 55 | 完整 | 无 v2 接口变更 | v1 r16 |
| `gs_dx11_shaders.cpp` | 250 | 完整（待编译验证） | v2：SM5/UAV 能力兜底拒绝；DXBC 磁盘缓存开关与 FNV-1a 路径规范（Blob 落盘/回读二期）；vs_5_0/ps_5_0 编译、56B 输入布局、点/线性采样器、混合/深度状态缓存保留 | v1 r16 + v2 r29/r30 |
| `gs_dx11_backend.cpp` | 524 | 片段拼接（v1 r17/r18/r19 + v2 修订） | v2：设备默认构造 + `Initialize(cfg)`；`hasZ = zmask && ztst==1`；深度页随 zmask 跟踪；**A4** Read/WriteVram 委托 cpu_ swizzle 并标 HostNewer；**A7** CLUT 备忘录补比 tbp0/tbw/psm；`MarkLost(true,reason,0)`；Present 仍回 CPU 帧 | v1 r17/r18/r19 + v2 r27/r29 |

### 3. HLSL（src/lib/gs/dx11/shaders/）

| 文件 | 行 | 完整度 | v2 备注 | 来源 |
|---|---|---|---|---|
| `gs_uav_common.hlsl` | 190 | 完整 | `VsInput`(56B)/`GsDrawCB` 布局；HwAux cbuffer 16B 对齐，C++ 侧须 `static_assert` 1:1 | v1 r14 |
| `gs_uav_vs.hlsl` | 24 | 完整 | 二期 HW_RT：VS bbox 四边形 z 不得取 0.0；当前 M1 z=0.0 缺口见风险节 | v1 r15 |
| `gs_uav_ps.hlsl` | 181 | 完整（待编译验证） | M1 只写颜色 UAV 不写深度；二期 PS 输出 `SV_Depth=float(zv)/16777216.0`；dual-source SV_Target0 保留 raw As、SV_Target1.a 供 SRC1_ALPHA/INV_SRC1_ALPHA，OM 只绑 1 RTV | v1 r15 + v2 r29 |

### 4. 接入补丁（patches/）

| 文件 | 来源 | 说明 |
|---|---|---|
| `CMakeLists.ps2_runtime.patch.md` | v1 r23 更正 r20；v2 r30 追加 | `option(PS2X_ENABLE_DX11 OFF)`；7 个 dx11 .cpp 进 `ps2_runtime`；include/definitions/link `d3d11 dxgi d3dcompiler`；HLSL 拷贝 custom target；v2 注明编译选项由 `ReleaseMode.cmake` 选项驱动、运行期新开关解析位置。 |
| `ReleaseMode.cmake.patch.md` | v2 r30 `r_8cef23fdbaf9eee3/rc_c3ac688870acfa43` | 新增 `PS2X_FAST_MATH`（默认 OFF→`/fp:precise`）、`PS2X_AVX2`（默认 OFF→`/arch:AVX`）；保留 LTO/OPT/`/DNDEBUG`/`/Qspectre-`；保 VU1 bit-exact，免老 CPU SIGILL。 |
| `gs_frontend.cpp.wiring.patch.md` | v1 r20；v2 r30 核对 | 工厂回退 CPU；`BindDisplayRegistersIfSupported`；`GS::GS()`/`init()` 走工厂；`setRasterBackend` 原逻辑不改；v2 确认前端不新增 VK/SDL/SwapChain 调用，Present 交回 CPU 帧。 |

## 三、自审台账 A1–A10 v2 状态

| 编号 | 级别 | 问题 | v2 状态 | 方向 / 去向 |
|---|---|---|---|---|
| A1 | P0 | 结构化缓冲步长 16u vs HLSL `uint`(4B) | **已修（v1 r26 保留）** | 步长 4u、numElements=alignedSize/4u、UAV Format=UNKNOWN。 |
| A2 | P0 | tme 放行导致纹理三角形全黑 | **已修（v1 r26 保留）** | `tme` 靠前短路拒 `TextureEnabled` 回退 CPU；纹理缓存落地后放开。 |
| A3 | P0 | VRAM 读写参数个数 | **已人工核实真实签名** | ReadVram 5 参、WriteVram 6 参，后端声明对齐。 |
| A4 | P1 | Read/WriteVram 走 vram_ 线性占位而非 cpu_ swizzle | **部分落地（v2）** | 后端 Read/Write 已 PullGpu 后委托 cpu_ swizzle 并标 HostNewer；vram 内线性偏移仅占位；**PS2 页/块 swizzle 表与 `GSCpuBackend` 对齐移植【实现待定】**，留第 3 棒按真实源码补。 |
| A5 | P1 | `hasZ` 漏只读 Z 测试；深度门口径过宽 | **已修（v2）** | eval 门收窄 `zmask && ztst==1`；`hasZ` 与放行条件一致；深度页随 zmask 跟踪。 |
| A6 | P1 | 线性占位 + M1 UAV 放行写 Z | **部分落地（v2）** | M1 不写深度（PS 只写颜色 UAV）；写 Z 收窄二期 HW_RT；swizzle 表移植占位保留。 |
| A7 | P1 | CLUT 备忘录未比 tbp0/tbw/psm；compare refCpu_ 未接 | **部分落地（v2）** | 备忘录已补比 tbp0/tbw/psm；compare 模式 `refCpu_` 接线、LoadClut/BeginTransfer/UploadImage/Flush 全转发与 640 宽 stride 修正【实现待定】，留第 3 棒。 |
| A8 | P1 | device 状态机未同步到 .cpp | **已修（v2）** | 4 态状态机、Initialize(cfg)、MarkLost(permanent,...)、有界退避重试、ProbeCaps 全量探测、IsDxReady 不读 env 落地。 |
| A9 | P2 | `zDs/vZBits` 双路径冗余；eval 自枚举 switch 映射 D3D11 | **未出补丁（保留）** | 二期二选一收敛；Device/Shaders 层枚举映射现状由 shaders.cpp switch 承担。 |
| A10 | P2 | INV_SRC_ALPHA/反深度/TEX1.mmin/HIGHLIGHT/双源格式探测 | **一期漏斗拦截回退，待实测放开** | 不补代码；实测闭环后逐项评估。 |

## 四、v2 新结论落地核对（第 3 棒）

1. **FL 门槛**：仅 11_1/11_0；FL10.x 能建设备但建不成 SM5/UAV shader，PermanentFail 回退 CPU。
2. **性能墙口径**：HD4400 UAV 软光栅 ~1fps、uber-PS ~670ms/帧（~9.3M px/present）；null-PS 34k draws→3.5fps；逐图元 UAV draw 10.8µs；3.2% 非 W2 图元占 95% draw；tile 位集合批无效；HW_RT 被 ABE=0 拒 95%+。一期 M1 基线，HW_RT/合批/双通道/D1D2 全 OFF。
3. **环形/槽位**：上游 `kMaxBatchPrims=256`、`kRunMaxPrims=512`、槽 320B（80 uint32）、单 run 163,840B；ring 默认 32MiB（clamp 16–64MiB，320B 对齐）；溢出/跨帧 DISCARD rename，无 fence 不复用。v2 现状为小批量顶点/cb 环；大 run-buffer 环复用属二期。
4. **Present/设备丢失**：`PS2X_GS_PRESENT_FALLBACK` 默认 ON（非黑像素≤256 用上下文帧）；`PS2X_DX11_SKIP_VK` 本项目无 VK 仅口径；DX11 有界重建，VK DEVICE_LOST 永久锁存不实现；`IsDxReady()` 反映真实设备态；Present 仍回 raylib CPU 帧。
5. **构建**：`PS2X_FAST_MATH`/`PS2X_AVX2` 默认 OFF；基线 x86-64-v2（SSE4.2+POPCNT）；AVX 运行时 CPUID 探测回退 SSE4.2 二期。
6. **缓存**：DXBC 磁盘缓存默认 OFF；FNV-1a 64（offset 14695981039346656037，prime 1099511628211）；`%TEMP%\zhz3_dx11_cache\<name>_<16hex>.dxbc`；二期落地核对项见 `patches/ReleaseMode.cmake.patch.md` 同目录说明与 reply_30 §3。
7. **其余约束**：HwAux cbuffer 16B 对齐 `static_assert`；16-bit 原子半字 RMW 在 32-bit word 内移位；ATST 整数精确比较去 eps；CLUT 自 RT 取回退一期不做；LOCAL→HOST 不建模；诊断日志默认全关（上游 AGRESSIVE_LOGS 写 2.7GB、WriteFile 占 44%）。
8. **前端接线点**：`gs_frontend.cpp:108-112` 构造、`:114-123` init、`:1636-1663` setRasterBackend（原逻辑不改）；呈现链 `:527-576` 与 `ps2_runtime.cpp:462-553` 不动；公有头不得引 `d3d11.h/windows.h`。
9. **线程红线**：新增 GS/提交/探针/日志线程须 stop 原子 + CV + join，先封提交入口再 notify 再 join，禁 detach；本包当前后端单线程。
10. **ZMSK 保序红线**：不得据“ZMSK=0 禁回退”直接放行；未验证等价组合必须保序回退 CPU/UAV。图元覆盖：上游 GPU 接 triangles+sprites，本包仅三角/条带/扇形，sprite/line/point/transfer/CLUT/不支持格式回退 CPU。
11. **cbuffer/环布局**：`GsDrawCbCpu` 与 HLSL `GsDrawCB` 逐字段 1:1 并 `static_assert`；上游口径 uniform block 192B、槽距 256B 对齐、持久环 512KB。
12. **禁止逐游戏硬编码 hack**；未真机/全量构建验证等价的状态组合一律回退软件路径。
