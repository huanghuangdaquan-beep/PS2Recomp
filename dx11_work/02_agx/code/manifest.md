# 02_agx 代码包清单（manifest）

- 会话：agx conversationId `c_3f8e1cee3bcf9228`，共 **26 轮**（同一对话续问 `-r`）。
- 回执模型：全部 **4 Neon（pro, effort=max, webchannel, remy）**；无 Hydrogen 冒充。逐轮 requestId/responseId/截断状态见 `../conversation.md`。
- 抽码原则：回执被截断的文件以后续“整文件重发”为准；补篇驱动的字段/补丁追加到对应基础文件并在文件头注明来源轮次与坐标；未在代码里脑补任何回执缺失内容。
- 目标：在 `ps2recomp`（上游干净克隆 HEAD a25c97a，raylib 5.5 FetchContent 前端，GS 后端仅 `GSCpuBackend`）之上增加实验性 DX11 GS 光栅后端 + 老电脑优化 + 全游戏适配回退；未验路径默认 OFF，设备/着色器失败自动完整回退 CPU。

## 一、代码文件清单

> 行数为落盘时统计；“完整度”分：完整 / 片段拼接（多段回执）/ 含占位标注（【实现待定】）。
> 落点路径相对 `ps2xRuntime/`。

### 1. 公有头（include/runtime/gs/dx11/）

| 文件 | 行 | 完整度 | 依赖 | 来源轮次 / 回执坐标 | 备注 / 台账 |
|---|---|---|---|---|---|
| `gs_dx11_config.h` | 77 | 完整（含追加字段） | 无 | r5 `r_3feae65422dedc5e/rc_c0616bb33dbe25d3` + r21 `r_fb9772423daa866e/rc_7ad6b01671118d6a` | 环境变量全集 + 补篇追加开关；`backend/compare/failTest/HwRt/Batch/RingReuse/D1D2/GpuTiming/clutSlots/perfProbe/diagInterval/errCheckBudget/perfLadder/targetFps/cpuAsync/warp`，补篇 `batchMaxPrims/skipEmptyMask/dynamicRing/perfProbeMode/frameDiag/primDiag/coveredPx/hwRtSurvey/surveyEvery/updDiag/updEvery`。**二期/未落地开关（头未存字段，cpp 解析或占位）**：`PS2X_DX11_RUNBATCH`（整轮 run 级槽位上传）、`PS2X_DX11_INST_SLOT`（静态实例 VB）、`PS2X_DX11_PRESENT_INTERVAL`（二期交换链）；`PS2X_DX11_STAT_EVERY` 已解析并存入 `diagIntervalFrames`（统计周期）。别名 `PS2X_GS_DX11=1` 与 `PS2X_DX11=1` 同义启用 DX11。未落地项运行时行为【实现待定】。 |
| `gs_dx11_regs.h` | 105 | 完整 | 无 | r6 `r_063421df0364ed08/rc_bfa01ccd048b2404` | PS2 寄存器位域解码辅助类型（PSM/Test/Alpha/Clamp/Tex1/TEX0 等）。 |
| `gs_dx11_pages.h` | 104 | 完整 | 无 | r6 `r_063421df0364ed08/rc_bfa01ccd048b2404` | `GSDx11PageSet`：8KB 页粒度位图，`pagesForRect/orWith/clearAll/isEmpty`。 |
| `gs_dx11_perf_ladder.h` | 174 | 完整（两口径并列） | 无 | r6 `r_09ea1c3e25821a43/rc_1f14e95f2852cde7` + r23 `r_36927193618e4233/rc_912e3ec2b93fca70` | 自适应分辨率梯子状态机；两份口径（任务书“auto=坏” vs gpu-performance 实测 92%/97%/15s 锁）并列，一期 `PERF_LADDER=0` 默认关。 |
| `gs_dx11_eval.h` | 145 | 完整（含追加理由） | config/regs/pages/gs_types | r7 `r_38d48eb1817d208b/rc_75565f37b87333d6` + r26 `r_30a72e870a7b4206/rc_f9db10f56011582b` | 28 项拒绝理由枚举（Ok…`TextureEnabled`）；`hwEvaluate/computePrimBbox/mapBlend/mapDepthFunc`；`GSDx11EvalContext/EvalResult/Bbox/BlendMapping/BlendOp/BlendFactor/ComparisonFunc/PathMode`。 |
| `gs_dx11_backend.h` | 104 | 完整 | config/eval/pages/gs_backend | r17 `r_faec27f7eac6785c/rc_4938017e8c48cb9d` | `GSDx11Backend final : GSRasterBackend`；16 纯虚签名以真实基类为准；非虚 `SetDisplayRegisters/SetCpuRasterThreads/IsDxReady/IsDeviceLost/LastError`；工厂 `CreateGSDx11Backend/CreateGSRasterBackendFromEnv`。 |

### 2. 实现（src/lib/gs/dx11/）

| 文件 | 行 | 完整度 | 依赖 | 来源轮次 / 回执坐标 | 备注 / 台账 |
|---|---|---|---|---|---|
| `gs_dx11_config.cpp` | 137 | 完整（含追加解析） | config.h | r5 `r_3feae65422dedc5e/rc_c0616bb33dbe25d3` + r21 `r_fb9772423daa866e/rc_7ad6b01671118d6a` | 环境变量解析；别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1` 同义启用 DX11；clutSlots 8..256 向上取 2 幂；补篇新项解析与钳位。 |
| `gs_dx11_device.h` | 86 | 完整（**A8 未同步**） | config.h | r9 `r_b035b1a438e1be16/rc_a92bac5374b65e20` + r21 `r_fb9772423daa866e/rc_7ad6b01671118d6a` | `GSDx11LifecycleState{Never,Ok,TransientFail,PermanentFail}` 与 `state_/transientRetries_/nextRetryMs_` 已声明；**A8：device.cpp 的 Initialize/MarkLost 未同步状态机**。 |
| `gs_dx11_device.cpp` | 185 | 完整（旧逻辑） | device.h | r9 `r_b035b1a438e1be16/rc_a92bac5374b65e20` | D3D11 设备/上下文创建、能力探测（双源混合/结构化 SRV/动态缓冲/WARP）、`NoteFlush/CheckDeviceRemoved/MarkLost/Shutdown`；**A8 待补状态机迁移**。 |
| `gs_dx11_ring.h` | 78 | 完整 | device.h/config.h | r10 `r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6` | `GSDx11RingBuffer/RingSlice`：`Alloc/UnmapSlice/EnsureCreated/EndFrame/Shutdown`；未验环复用默认 OFF。 |
| `gs_dx11_ring.cpp` | 225 | 完整 | ring.h | r10 `r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6` | 动态缓冲 Map(WRITE_DISCARD)、切片生命周期、环统计；未实现跨帧复用。 |
| `gs_dx11_vram.h` | 82 | 完整 | device.h/pages.h | r11 `r_2c6c945f7d7b2349/rc_09b9ba59a2af5f67` | `GSDx11Vram`：双副本 + 页集；`PushGpu/PullGpu/HostNewer/GpuColorPages/GpuZPages/ReadVram/WriteVram/SnapshotVram/Srv/Uav/UnbindUav/MarkUavBound/Ready/Reset/Shutdown`。 |
| `gs_dx11_vram.cpp` | 295 | 完整（**A1 已修 / A4/A6 占位**） | vram.h/ring? | r12 `r_ec61fd0eef49aed9/rc_8ecc6877c22a444a`（注：r13 为截断碎片，已被 r14 取代；vram.cpp 主体为 r12）+ r26 `r_30a72e870a7b4206/rc_f9db10f56011582b` | **A1 已修**：结构化缓冲 `StructureByteStride=4u`、`numElements=alignedSize/4u`，UAV Format=UNKNOWN。**A4/A6 占位**：Read/Write/偏移为线性占位，PS2 页/块 swizzle 未与 `GSCpuBackend` 对齐；swizzle 对齐前 M1 仅放行无写 Z。 |
| `gs_dx11_eval.cpp` | 254 | 完整（**A2 已修 / 口径待补**） | eval.h/regs | r8 `r_38d48eb1817d208b/rc_75565f37b87333d6`（整文件）+ r26 `r_30a72e870a7b4206/rc_f9db10f56011582b` | **A2 已修**：`st.prim.tme` 靠前短路拒 `TextureEnabled`（t0/t1 SRV 为 null，避免采样黑块）。待补：`alphaOver128` 初值误取 `prim.tme`（应逐顶点 As>128）；`hasZ` 漏只读 Z 测试（A5）。 |
| `gs_dx11_shaders.h` | 68 | 完整 | device.h/config.h/eval.h | r16 `r_433d51c846193e42/rc_17035554fbe9ddd6` | `GSDx11Shaders`：`Initialize/Shutdown/Vs/Ps/Layout/PointSampler/LinearSampler/GetBlendState/GetDepthState/Ready/Failed/LastError/Stats`；`GSDx11ShaderStats{compileCount,blendCacheHits,depthCacheHits}`。 |
| `gs_dx11_shaders.cpp` | 270 | 完整（待编译验证） | shaders.h | r16 `r_433d51c846193e42/rc_17035554fbe9ddd6` | HLSL 编译（vs_5_0/ps_5_0，row-major/opt3）、7 元素输入布局（总步长 56B，与 `VsInput` 对齐）、点/线性采样器、混合/深度状态缓存；`LocateShaderDir()` 探测 `PS2X_GS_DX11_SHADER_DIR`→exe 目录 `shaders/`→相对 `shaders/`。 |
| `gs_dx11_backend.cpp` | 570 | 片段拼接（r17+r18+r19） | backend.h/device/ring/shaders/vram/regs/cpu_backend | r17 `r_faec27f7eac6785c/rc_4938017e8c48cb9d`；r18 `r_2f12e359454646ea/rc_d653f635c36a915f`；r19 `r_1f1c83d7da94c84a/rc_daff58ffdc8463e0`（COMPLETED） | 段 1：构造/析构/Initialize/Reset/PrepareEvalContext/Submit/LoadClut/BeginTransfer；段 2：UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/读写 VRAM/Snapshot/GetTransferSnapshot/BindAndDrawBatch 前半；段 3：BindAndDrawBatch 尾部/FlushPending/OnDeviceLost/两工厂。段间衔接已逐行核对。 |

### 3. HLSL（src/lib/gs/dx11/shaders/）

| 文件 | 行 | 完整度 | 来源轮次 / 回执坐标 | 备注 / 台账 |
|---|---|---|---|---|
| `gs_uav_common.hlsl` | 210 | 完整 | r14 `r_5cb8f14a4dfdf1f6/rc_20850cfdd5fa1644` | `VsInput`(56B)、`GsDrawCB`、公共常量/掩码/页寻址辅助；r13 截断碎片已被 r14 取代。 |
| `gs_uav_vs.hlsl` | 28 | 完整 | r15 `r_01345860203e581d/rc_3b425eec3a8e4ac2` | 顶点着色器；VS z=0.0 / PS 不写 SV_Depth 的整数 Z 缺口见风险节。 |
| `gs_uav_ps.hlsl` | 200 | 完整（回执自检完整，待编译验证） | r15 `r_01345860203e581d/rc_3b425eec3a8e4ac2` | 片元着色器：UAV 直写 VRAM、16-bit 原子半字 RMW、纹理采样/钳制/过滤；线性过滤条件 `g_texClamp.w < 2u`。 |

### 4. 接入补丁（patches/）

| 文件 | 来源 | 说明 |
|---|---|---|
| `CMakeLists.ps2_runtime.patch.md` | r23 §I `r_36927193618e4233/rc_912e3ec2b93fca70`（更正 r20 `r_ba67c62449fa518c/rc_ceeefa869eb09c12` 占位目标） | `ps2xRuntime/CMakeLists.txt` 追加 `option(PS2X_ENABLE_DX11 OFF)`；7 个 dx11 .cpp 进 `ps2_runtime`，include/definitions/link `d3d11 dxgi d3dcompiler`；HLSL 拷贝 custom target 被 `ps2_runtime` 依赖；`else()` 完全排除。真实目标 `ps2_runtime`（CMakeLists:378），非占位 `ps2xRuntime`。 |
| `gs_frontend.cpp.wiring.patch.md` | r20 §2 `r_ba67c62449fa518c/rc_ceeefa869eb09c12` | 匿名命名空间 `CreateDefaultRasterBackend/BindDisplayRegistersIfSupported`；`GS::GS()`/`init()` 走工厂；`setRasterBackend` 原逻辑不改；include 包在 `#if defined(PS2X_ENABLE_DX11)`。 |

## 二、自审台账 A1–A10 状态

| 编号 | 级别 | 问题 | 状态 | 方向 / 去向 |
|---|---|---|---|---|
| A1 | P0 | `gpuBuf_` StructureByteStride=16u 与 HLSL `RWStructuredBuffer<uint>`(4B) 不匹配 | **已修（r26 补丁并入 vram.cpp）** | 步长 4u、numElements=alignedSize/4u、UAV Format=UNKNOWN。 |
| A2 | P0 | t0/t1 绑 null 但 eval 放行 `tme`，纹理三角形全黑 | **已修（r26 补丁并入 eval.cpp）** | `tme` 靠前短路拒 `TextureEnabled`，完整回退 CPU；纹理缓存落地后再放开。 |
| A3 | P0 | VRAM 读写参数个数 | **已人工核实真实签名**（gs_backend.h:13–33） | ReadVram 5 参、WriteVram 6 参，后端声明已对齐。 |
| A4 | P1 | Read/WriteVram 走 vram_ 线性占位而非 cpu_ swizzle | **未出补丁** | PullGpu 后统一转 cpu_ 并标 HostNewer；留第 3 棒按真实源码修。 |
| A5 | P1 | `ctx.hasZ = !zmask` 漏只读 Z 测试（ztst!=1） | **未出补丁** | 改 `(!zmask)||(ztst!=1)`；留第 3 棒。 |
| A6 | P1 | AddrLinearBytes 线性占位 + M1 UAV 放行写 Z | **未出补丁（占位标注在 vram.cpp）** | swizzle 对齐前 M1 仅放行无写 Z。 |
| A7 | P1 | CLUT 备忘录未比 tbp0/tbw/psm；compare 模式 refCpu_ 未接 | **未出补丁** | 备忘录补比位域；compare 模式接线【实现待定】。 |
| A8 | P1 | device 新增 lifecycle state_ 后 .cpp 未同步 Initialize/MarkLost | **未出补丁（头已声明，cpp 旧逻辑）** | 将状态机迁移进 Initialize/MarkLost/重试退避；留第 3 棒。 |
| A9 | P2 | `VsInput.zDs` 与 `g_vZBits[3]` 双路径冗余；eval 自枚举靠 switch 映射 D3D11 | **未出补丁** | 二选一收敛；Device/Shaders 层做枚举映射。 |
| A10 | P2 | INV_SRC_ALPHA/反深度/TEX1.mmin/HIGHLIGHT/双源格式探测 | **一期漏斗拦截回退，待实测放开** | 不补代码；实测闭环后逐项评估。 |

## 三、CMake / 接入核对要点（交第 3 棒）

1. 真实静态库目标 `ps2_runtime`（`ps2xRuntime/CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`，GS 源显式列 378–399）；raylib 为 FetchContent（78–84），`ps2_host_backend` INTERFACE 库链接 raylib（约 238）。
2. 7 个 dx11 .cpp：backend/config/device/eval/ring/shaders/vram；HLSL 三件套随构建拷到 `shaders/`，与 `LocateShaderDir()` 探测顺序一致。
3. 已有 `/FORCE:MULTIPLE`（577–580）解决 raylib 与 WinAPI `CloseWindow` 冲突；本包不改动。
4. 编译基线风险：`ReleaseMode.cmake` 现带 `/arch:AVX2` 与 `/fp:fast`；纪要口径为基线 x86-64-v2、**禁 `/fp:fast`**（保护 VU1 浮点 bit-exact）、AVX 运行时 CPUID 探测失败回退 SSE4.2；落地前复核该项。
5. 后端公有头不得引 `d3d11.h/windows.h`；`d3d11_1.h/dxgi1_2.h` 仅在 device 等实现侧头出现。
6. 前端接线点：`gs_frontend.cpp:108-112` 构造、`:114-123` init、`:1636-1663` setRasterBackend（原逻辑不改）；呈现链 `:527-576` 与 `ps2_runtime.cpp:462-553` 不动。
