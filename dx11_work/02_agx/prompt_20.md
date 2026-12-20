# 取码阶段 · 批次 9：CMake 改动 + 前端接线补丁（完整可落地片段）

请产出 DX11 后端接入 `ps2xRuntime` 的 **CMake 改动**与 **前端接线补丁**，代码块标注落点路径；给的是精确到行的补丁/片段，不要伪代码。

## 真实项目现状（逐字，禁止臆造）

- 构建：`ps2xRuntime/CMakeLists.txt`；raylib 由 FetchContent 接管（约 line 78–84）；GS 源文件列在约 line 378–399（`ps2xRuntime/src/lib/gs/*.cpp`）；`ps2_host_backend` 链接 raylib（约 line 238）。
- 前端接线点（`src/lib/gs/gs_frontend.cpp`）：
  - `GS::GS()`（约 108–112）：`m_backend(std::make_unique<GSCpuBackend>())`；
  - `GS::init()`（约 114–123）：空指针回退 `GSCpuBackend`，再 `m_backend->Initialize(vram, vramSize)`；
  - `GS::setRasterBackend(unique_ptr<GSRasterBackend> backend)`（约 1636–1663）：空参回退 CPU；切换前 `Flush()`+`Sync(Reset)`+`SnapshotVram` 拷回外部 4MiB；新后端 `Initialize(m_localMemoryStorage, m_localMemorySize)`。
- 已产出后端工厂：`std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr)`（声明在 `runtime/gs/dx11/gs_dx11_backend.h`）；`GSDx11Backend` 内部持 `GSCpuBackend cpu_` 兜底。
- 工具链：Windows x64，MSVC 14.44 + clang-cl + CMake 4.4 + Ninja；Windows SDK 10.0.22621.0（含 d3d11.h/d3dcompiler.h）；无 g++/mingw。

## 交付内容

### 1. `ps2xRuntime/CMakeLists.txt` 补丁

- `option(PS2X_ENABLE_DX11 "Build the experimental DX11 GS raster backend" OFF)`；仅 `WIN32` 生效。
- DX11 源文件组（与前几轮落点一致）：
  - `src/lib/gs/dx11/gs_dx11_backend.cpp`、`gs_dx11_device.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_shaders.cpp`、`gs_dx11_ring.cpp`、`gs_dx11_eval.cpp`、`gs_dx11_config.cpp`；
  - HLSL 资源：`src/lib/gs/dx11/shaders/gs_uav_common.hlsl`、`gs_uav_vs.hlsl`、`gs_uav_ps.hlsl`（构建时拷贝到可执行文件目录 `shaders/`，供 `GSDx11Shaders::LocateShaderDir()` 查找）。
- `if(WIN32 AND PS2X_ENABLE_DX11)`：把 DX11 源加入目标 `target_sources`，include 目录 `ps2xRuntime/include`，链接 `d3d11 dxgi d3dcompiler`；`else()` 分支排除 DX11 源（CPU 路径零改动、零依赖）。
- 给 `target_compile_definitions` 提供 `PS2X_ENABLE_DX11=1` 宏（可选，后端用 `#ifdef` 隔离）。
- 注释标明：DX11 默认 OFF；未验路径默认 OFF；设备/着色器失败在运行时自动完整回退 `GSCpuBackend`。
- 根 `CMakeLists.txt` 不改动；说明为什么不需要在根层加选项。

### 2. `gs_frontend.cpp` 接线补丁

- 按 `setRasterBackend` 既有语义给出最小 diff：`GS::GS()` 与 `GS::init()` 中，后端创建改为 `CreateGSRasterBackendFromEnv()`（环境变量选择 CPU/DX11）；`setRasterBackend` 原逻辑**不修改**（仍允许外部注入后端）。
- 给出 include 改动（`runtime/gs/dx11/gs_dx11_backend.h`）；说明 `GSRegisters` 未持有时工厂传 nullptr、后端 `SetDisplayRegisters` 延后到前端有寄存器时调用的口径。
- 列出需要复核的点：工厂返回后端在 `Initialize` 内部回退 CPU；`m_backendLifetimeMutex`/`m_stateMutex` 锁口径不变；现有 CPU 路径行为不变。

### 3. 老电脑优化构建/默认值清单（片段注释即可）

- Release 基线：保持 x86-64-v2（SSE4.2/POPCNT）；**不**开 fast-math（保护 VU1 bit-exact）；AVX/AVX2 走运行时 CPUID 探测，失败回退 SSE4.2。
- 运行时日志/激进日志/函数追踪/调试 UI/探针统计默认 OFF（对应 `GSDx11Config` 各 bool 默认 false）；诊断探针时钟读按 N 帧聚合，关闭时零 QPC。
- 列出一期不做的部分：EE 调度/DMA/IOP/VU1/JIT/重编译器/音频 FMV（不在 GS 后端范围）。

## 硬性约束

- 完整片段，不要省略号/伪代码；与前几轮命名/类型一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 纯虚签名；不破坏现有 CPU 路径。
- 若本轮截断，结尾标注「未完成: <文件/片段>」，下一轮 `-r` 续问补齐。
