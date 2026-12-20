# agx 第 3 棒落地审查请求（第 1 轮）

## 项目背景（固定口径）
- 仓库：本地 `ps2recomp`，分支 `feat/dx11-gs-backend`，基线提交 77da90e（干净克隆 a25c97a）。
- 本项目真实接口：`gs_backend.h` 共 16 个纯虚，**没有** SubmitRun / GSRunPrim；`gs_cpu_backend.h` 比上游多异步 GS 线程、行带多线程、纹理页缓存，`m_clut` 为 private。
- 出帧链：raylib 5.5 呈现，本棒**未改动** `ps2_runtime.cpp` 的 UpdateTexture/DrawTexturePro；Present 一期仍由 CPU 后端出帧；未改 `setRasterBackend` 原逻辑。

## 采用方案
方案 B：直接落盘你上一轮 code_v2 包（23 个源码/头文件 + 3 份补丁）。方案 A（移植上游 8 千行 `ps2_dx11_gs_backend.cpp`）因接口不同、耦合 VK/SDL present 与上游 CPU 内部状态，本轮未采用。

## 已落地文件（路径 / 行数）
头文件（`ps2xRuntime/include/runtime/gs/dx11/`）：
- gs_dx11_backend.h 104；gs_dx11_config.h 83；gs_dx11_eval.h 145；gs_dx11_pages.h 104；gs_dx11_perf_ladder.h 174；gs_dx11_regs.h 105
源码（`ps2xRuntime/src/lib/gs/dx11/`）：
- gs_dx11_backend.cpp 579；gs_dx11_config.cpp 145；gs_dx11_device.cpp 330；gs_dx11_device.h 99；gs_dx11_eval.cpp 260；gs_dx11_ring.cpp 225；gs_dx11_ring.h 78；gs_dx11_shaders.cpp 281；gs_dx11_shaders.h 68；gs_dx11_vram.cpp 297；gs_dx11_vram.h 82
着色器（`src/lib/gs/dx11/shaders/`）：gs_uav_common.hlsl 210；gs_uav_vs.hlsl 28；gs_uav_ps.hlsl 200
改动的既有文件：
- `ps2xRuntime/CMakeLists.txt`：option `PS2X_ENABLE_DX11`（WIN32 默认 ON，非 WIN32 强制 OFF）；ON 时加入 7 个 dx11 cpp，链接 `d3d11 dxgi d3dcompiler dxguid`；POST_BUILD 把 3 个 hlsl 拷到 exe 旁 `shaders/`；MSVC 给 ps2_runtime 加 `/utf-8`。
- `ps2xRuntime/cmake/ReleaseMode.cmake`：新增 option `PS2X_FAST_MATH`（OFF→/fp:precise，ON→/fp:fast）、option `PS2X_AVX2`（OFF→/arch:AVX，ON→/arch:AVX2）；其余旗标保留；Debug 未动。
- `ps2xRuntime/src/lib/gs/gs_frontend.cpp`：匿名 namespace 工厂 `CreateDefaultRasterBackend`（DX11 编译时走 `CreateGSRasterBackendFromEnv(regs)`，否则 new GSCpuBackend）；`GS::GS()` 与 `init()` 用工厂替换直接 `make_unique<GSCpuBackend>()`；`init()` 增加 `BindDisplayRegistersIfSupported`；`setRasterBackend` 未改。

## 本轮已自行修复的编译问题
1. `gs_dx11_ring.cpp` `RingReuseEnabled()` 引用了不存在的 `caps.ready` / `caps.deviceLost` 字段 → 改为 `device_.IsDxReady()` 后再判 capability 位。
2. MSVC 默认按 GBK(936) 解析 UTF-8 无 BOM 头文件，导致 `#pragma once` 守卫失效、D3D11 类型未声明、常量重定义 → 给 ps2_runtime 整体加 `/utf-8`。
3. 链接错误 `WKPDID_D3DDebugObjectName` 未解析（ring 调 `SetPrivateData` 设调试名）→ 补链接 `dxguid.lib`。
4. `backend.cpp` 两处 ring 构造把 `sizeof(...)`（size_t）收窄到 uint32_t 触发 C4267 → 显式 `static_cast<uint32_t>`。

## 本地构建验证结果（如实记录）
- 配置 1：`-DPS2X_ENABLE_DX11=ON`，Release 构建 `ps2EntryRunner`：**成功**，0 个编译警告，3 个链接警告（2× LNK4006 raylib/USER32 CloseWindow/ShowCursor 重复定义 + 1× LNK4088 /FORCE:MULTIPLE 映像提示），这 3 个在基线 Release 构建里已存在，非本次引入。
- 配置 2：`-DPS2X_ENABLE_DX11=OFF`，Release 构建 `ps2EntryRunner`：**成功**，0 编译警告，同样 3 个基线链接警告。
- 独立自检小exe（不进运行时构建）：`D3D11CreateDevice` 成功（HARDWARE，feature level 0xb100 = 11.1）；`D3DCompileFromFile` 编译 vsMain/psMain 两个入口均 **COMPILED**。
- 冒烟：`ps2EntryRunner.exe` 无参数与 `--help` 均正常退出（退出码 1，main 捕获异常打印 ELF 缺失提示，无 0xC0000005 崩溃/挂起）。

## 请你重点审查并按严重度分级（必须修复 / 建议改进 / 确认无问题）
1. **线程与双重 GS 风险**：`GSCpuBackend` 自带异步 GS 线程与行带多线程；`GSDx11Backend` 持有 `cpu_` 并把 16 个虚方法逐一转发。`ps2_runtime.cpp:2479` 的异步覆盖路径仍直接 `new GSCpuBackend()`，没走工厂。一期保持该路径为 CPU 是否可接受？有没有可能出现两个 GS 线程并发写同一 VRAM/CLUT？`GSDx11Backend` 自身有没有需要加锁而未加的共享状态？
2. **回退链覆盖完整性**：设备/着色器/初始化失败时 `dxReady_=false`，`Submit/Sync/...` 委托 cpu_；Present 走 CPU 帧。请逐条核对 `LoadClut`、`BeginTransfer`、`UploadImage`、`TextureFlush`、`Sync`、`SnapshotVram`、`ReadVram`、`WriteVram`、`GetTransferSnapshot`、`ConsumeLocalToHostBytes`、`ClearFramebuffer` 是否都有安全回退，有没有遗漏会在 dxReady=false 时崩溃/黑屏的路径。
3. **GPU 绘制路径确定性 bug**：eval 放行、`BindAndDrawBatch`、ring 分配/复用、vram 页掩码、shaders 状态对象这几条路径，一期开关默认全 OFF；但请检查即使被 env 打开，是否存在必然崩溃/越界/资源泄漏的问题（如 ring 容量、UAV/SRV 绑定、staging 回读、设备丢失标记粘性）。
4. **着色器与 C++ 内存布局对齐**：`VsInputCpu`（56B）与 HLSL `VsInput` 字段顺序/偏移；`GsDrawCbCpu` 与 HLSL `GsDrawCB`（fbInfo/zInfo/scissor/texInfo/texSize/texClut/texClamp/alphaState/flags/bbox/mask[4][4]/vPos/vCol/vTex/vZBits）顺序、对齐、行主序假设是否一致？有无 cbuffer 越界风险？
5. **CMake/编译选项**：`/utf-8` 作用于 ps2_runtime 全部 TU 对既有基线源码是否有副作用？`dxguid` 链接是否正确？非 WIN32 强制 OFF 的分支有没有漏掉排除的源/头？OFF 配置编译通过是否能证明 CPU-only 路径完整？
6. **ReleaseMode 优化选项**：`PS2X_FAST_MATH=OFF → /fp:precise`、`PS2X_AVX2=OFF → /arch:AVX` 的口径是否合理？预 Haswell 老机（仅 SSE2/AVX1）跑 `/arch:AVX` 是否还有 SIGILL 风险？精度回退（FMA 融合）还有没有遗漏旗标？
7. **接口签名暗雷**：有没有和本项目 `gs_types.h` / `gs_cpu_backend.h` 签名不符、编译碰巧通过但运行会崩的点（例如 `ReadVram/WriteVram/ConsumeLocalToHostBytes` 返回值语义、`Present` 的 `PresentationFrame` 生命周期）？

## 输出要求
- 按【必须修复】【建议改进】【确认无问题】三档列出；每条给文件:行号、问题描述、具体改法（代码片段优先）。
- 只针对上述落地代码与构建配置，不要重提上游 8k 行移植方案。
- 若某处无法从代码静态判断，请明确标注“需运行时验证”。
