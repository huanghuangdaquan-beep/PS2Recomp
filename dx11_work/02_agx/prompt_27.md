# 第二轮补读同步 v2（第 27 轮）：结论决策表 + device 修订文件

你是本会话已有的 DX11 GS 后端取码协作模型。前 26 轮已产出 v1 代码包（类型命名见下）。本轮基于第二轮补读（665/665 md、20/20 extract、45 分片 done、未读 0、1782 条 FINDING）与上游真源码参照（`ref/zhz3_src/`，含 `ps2_dx11_gs_backend.cpp` 8087 行、`ps2_dx11_present.cpp`、`gs_frontend.cpp`、`gs_cpu_backend.cpp`、`gs_backend.h`）做 v2 修订。

## 硬约束（本项目为准，禁止照搬上游）
- 本项目 `gs_backend.h`：16 纯虚 + 虚析构，**无 SubmitRun / GSRunPrim**。逐字签名：
  - `void Initialize(uint8_t*, uint32_t)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch&)`
  - `void LoadClut(const GSTex0Reg&, const GSTexClutReg&)`
  - `void BeginTransfer(const GSTransferCommand&)`
  - `void UploadImage(const uint8_t*, uint32_t)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason)`
  - `PresentationFrame Present(const GSPresentationRequest&)`（非 void）
  - `bool ClearFramebuffer(const GSContext&, uint32_t rgba)`（非 void）
  - `uint32_t ConsumeLocalToHostBytes(uint8_t* dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`（5 参）
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`（6 参）
  - `void SnapshotVram(std::vector<uint8_t>&) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- 目标 HD4400 Haswell Gen7.5，仅原生 DX11.1，无 Vulkan ICD；无 SDL/Vulkan 交换链；Present 仍由被包裹 `GSCpuBackend` 产出 `PresentationFrame` 交 raylib，二期再议 swapchain。
- 后端包裹 `GSCpuBackend`；GPU 路径失败/漏斗拒绝即完整回退 CPU；未验路径默认 OFF；不按单游戏硬编码 hack；不改纯虚签名；公有头不得引 `d3d11.h/windows.h`（`d3d11_1.h/dxgi1_2.h` 仅实现侧头可用）。
- 保持 v1 类型命名：`GSDx11Config/LoadGSDx11ConfigFromEnv`、`GSDx11BackendChoice`、`GSDx11FailTestMode`、`GSDx11PageSet`、`GSDx11EvalContext/EvalResult/RejectReason/BlendMapping/Bbox/BlendOp/BlendFactor/ComparisonFunc/PathMode`、`GSDx11Device/DeviceCaps`、`GSDx11RingBuffer/RingSlice/RingStats`、`GSDx11Vram/VramStats`、`GSDx11Shaders/ShaderStats`、`GSDx11Backend`、`CreateGSDx11Backend/CreateGSRasterBackendFromEnv`。

## 新结论（逐条给：采纳 / 拒绝(理由) / 留待实测；结论写进代码注释）
1. **HD4400 实测性能墙**：UAV 软光栅 ~1fps；uber-PS ≈670ms/帧主墙（~9.3M px/present）；null-PS 34k draws→3.5fps；逐图元 UAV draw 10.8µs/次，3.2% 非 W2 图元占 95% draw；tile 位集合批无效；HW_RT 漏斗被 ABE=0 拒 95%+（逐图元 ABE=1 占 99.98%）。→ 一期 M1 UAV 基线，HW_RT/合批/双通道/D1D2 全 OFF；注释写明实测口径，不做乐观性能假设。
2. **设备能力门槛**：上游 FL 列表 11_1..10_0，但 shader 硬编码 vs_5_0/ps_5_0 且 PS 经 UAV 写 VRAM，FL10.x 能建设备却建不成 shader。本项目 device 初始化必须要求 `D3D_FEATURE_LEVEL_11_0`（SM5/UAV），不满足即 PermanentFail 并回退 CPU；探测 dual-source、NoOverwrite structured SRV、structured dynamic buffer 能力。
3. **COMPARE 路径**：COMPARE=1 必须绕开 RUNBATCH/HW_RT 快路径（`needPerPrim = ref_!=nullptr || !dxReady`）；ref_ 必须转发 `LoadClut/BeginTransfer/UploadImage/Flush`（漏转发导致 CPU 帧全黑）；compare 帧步长按实际 640 宽，不得用 512；compare 模式 refCpu_ 接线一期【实现待定】，但转发接口要补齐。
4. **M2/HW_RT Z 正确性**：DepthEnable=TRUE 时 PS 必须输出 `SV_Depth = float(zv)/16777216.0`；bbox 四边形 VS z=0 会导致整批像素系统性错拒。v1 缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z）本轮给出修法与二期标注；M1 门仅放行 ZMSK=1 且 ZTST=Always（ztst==1）。
5. **环形/槽位**：`kMaxBatchPrims=256`、`kRunMaxPrims=512`、槽 320B（80 uint32）、单 run 512×320=163,840B；ring 默认 32MiB（clamp 16–64MiB，320B 对齐）；溢出/跨帧走 DISCARD rename，无 fence 前不得跨帧复用；DYNAMIC 缓冲禁止 UpdateSubresource。
6. **DXBC 磁盘着色器缓存**：可选，默认 OFF；FNV-1a 64 位键，`%TEMP%\zhz3_dx11_cache\<name>_<16hex>.dxbc`；开关 `PS2X_DX11_SHADER_CACHE=0` 关闭；一期只给设计与开关位，编译结果缓存实现标注二期。
7. **Present/设备丢失**：`PS2X_GS_PRESENT_FALLBACK=0` 可消除转场垃圾（默认开：非黑像素≤256 时用上下文帧）；`PS2X_DX11_SKIP_VK=1`（需同时 `PS2X_DX11=1`、`PS2X_GS_DX11=1`）跳过 Vulkan；DX11 markDeviceLost 有界重建，VK DEVICE_LOST 永久锁存（本项目无 VK，不实现）；`ps2x_dx11_present_active()` 只读 env 不反映真实状态——本项目 `IsDxReady()` 必须反映实际 DX11 就绪态，不能只看 env。
8. **构建/老电脑**：`ReleaseMode.cmake` 现写死 `/fp:fast` + `/arch:AVX2`（无 AVX2 老 CPU 直接 SIGILL；/fp:fast 破坏 VU1 bit-exact）。新增 CMake 选项 `PS2X_FAST_MATH`（默认 OFF → `/fp:precise`）、`PS2X_AVX2`（默认 OFF → `/arch:AVX`，x86-64-v2/SSE4.2+POPCNT 基线）；AVX 运行时 CPUID 探测失败回退 SSE4.2。
9. **VRAM swizzle（A4/A6）**：仍为最大正确性缺口。上游 4MB VRAM UAV structured buffer stride 4u、8KB 页同步；swizzle 表 u16 [block][y][x]，共享 ColumnTable32/16。v2 给出与 `GSCpuBackend` 对齐的方案：Read/WriteVram 在 PullGpu 后转调 cpu_ swizzle 路径并标 HostNewer；vram 内线性偏移仅作未对齐占位；未完成的 swizzle 表移植明确标注占位。
10. **其余已知坑**：HwAux cbuffer 对齐（HLSL uint 数组按 16B 对齐，C++ 侧必须 `static_assert` 1:1 布局，禁止 uint[16] 占 64B 误配）；16-bit 原子半字 RMW 在 32-bit word 内做半字移位；dual-source：SV_Target0 保留 raw As、SV_Target1.a 供 SRC1_ALPHA/INV_SRC1_ALPHA，OM 只绑 1 RTV（NumViews=1）；ATST 整数精确比较去浮点 eps；CLUT 自 RT 取回退一期不做；LOCAL→HOST 不建模。

## 本轮输出（第 1 批：device）
1. 先给每条结论的决策表（采纳 / 拒绝 / 留待实测 + 一句话理由）。
2. 整文件重发修订后的 `gs_dx11_device.h` 与 `gs_dx11_device.cpp`：
   - FL 门槛：仅 11_1/11_0，`fl < 11_0` 判 PermanentFail；SM5/UAV 能力探测；
   - 生命周期状态机 `Never/Ok/TransientFail/PermanentFail` 落地到 Initialize/MarkLost/重试；`kMaxInitRetries=10`，退避 `kRetryBackoffCalls=120`（~2s@60Hz），瞬态失败有界重试，永久失败不再重试；
   - 就绪态由实际设备状态决定，不读 env；
   - 保留 v1 预算制设备移除检查（errCheckBudget）、能力探测（dual-source / no-overwrite / structured dynamic buffer）。
3. 文件头注明：v2 来源轮次 27、相对 v1 改了什么；回执坐标留空待填。
4. 若任一文件超出单次输出上限，明确标出截断位置与下一批续问点，不要省略代码。
