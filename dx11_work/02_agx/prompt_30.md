# 第 30 轮：v2 CMake 补丁（FAST_MATH/AVX2 选项）+ 接线与着色器缓存设计确认

前 29 轮已交付/落地：device v2 状态机、eval A5/A6/B3 修订、config v2 开关、backend A4/A7/A5 对接、shaders SM5/UAV 兜底。本轮只补构建脚本与设计确认，不重发 C++ 后端文件。

## 真实基线（已人工核实，禁止臆造目标名/路径）
- 静态库目标：`ps2_runtime`（`ps2xRuntime/CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`）；`ps2EntryRunner` 为可执行目标。
- `EnableFastReleaseMode(TargetName)` 定义于 `ps2xRuntime/cmake/ReleaseMode.cmake:7`，在 CMakeLists:560–561 对 `ps2_runtime`、`ps2EntryRunner` 调用。
- 现写死 `/fp:fast`（ReleaseMode.cmake:20）与 `/arch:AVX2`（:22）。
- raylib 为 FetchContent；`ps2_host_backend` INTERFACE 库链接 raylib；已有 `/FORCE:MULTIPLE`（577–580）解决 raylib 与 WinAPI `CloseWindow` 冲突，本补丁不改动。
- v1 DX11 接入补丁（PS2X_ENABLE_DX11、源文件列表、include、d3d11/dxgi/d3dcompiler 链接、HLSL 拷贝 custom target）保留有效，本轮只追加编译选项部分。

## 必须产出的 CMake 补丁文本

### 1. `ReleaseMode.cmake` 改造（给完整替换后的函数 + 顶部 option）
- 新增两个 option（默认 OFF）：
  - `PS2X_FAST_MATH`（默认 OFF）：OFF → `/fp:precise`（保 VU1 bit-exact，FMA 单舍入会导致启动 80 次后发散）；ON → `/fp:fast`。
  - `PS2X_AVX2`（默认 OFF）：OFF → `/arch:AVX`（x86-64-v2 基线：SSE4.2 + POPCNT，不要求 AVX2）；ON → `/arch:AVX2`（x86-64-v3）。
- 无 AVX2 老 CPU（HD4400/Haswell 世代整机或更老）在 `/arch:AVX2` 下直接 SIGILL；基线必须可在仅支持 SSE4.2 的机器上跑。
- 注释注明：AVX 运行时 CPUID 探测失败回退 SSE4.2 属二期；编译期 `/arch:AVX` 已排除 AVX2 指令集。
- 其余 `/O2 /Ob2 /Oi /GL /Gy /Gw /GF /Zc:inline /GS- /Qspectre-`、LTO/OPT 选项保持不变。
- 给出 option 默认值、`if(MSVC)` 内按选项追加 `/fp:*`、`/arch:*` 的写法（用 `target_compile_options` 生成器表达式或条件列表，二选一，注明理由）。

### 2. `CMakeLists.txt` 的 DX11 接入片段（沿用 v1，仅核对无需重写）
复述 v1 片段要点即可：`option(PS2X_ENABLE_DX11 ... OFF)`；`WIN32 AND PS2X_ENABLE_DX11` 下 `target_sources(ps2_runtime PRIVATE ...)` 7 个 dx11 .cpp；include 目录；`target_compile_definitions(... PS2X_ENABLE_DX11=1)`；链接 `d3d11 dxgi d3dcompiler`；HLSL 拷贝 custom target 与 `add_dependencies`。确认 v1 片段无冲突即可，不必重贴全文。

### 3. 着色器 DXBC 磁盘缓存设计（确认口径，不写完整实现）
- 开关 `PS2X_DX11_SHADER_CACHE`，默认 OFF；
- 键：FNV-1a 64 位，offset 14695981039346656037，prime 1099511628211；
- 路径：`%TEMP%\zhz3_dx11_cache\<shaderName>_<16hexKey>.dxbc`；
- 一期只留开关与路径规范，Blob 落盘/命中回读二期；列出二期落地时需要核对的点（源 HLSL 哈希纳入键、编译器版本/宏不一致失效、损坏文件回退重编译）。

### 4. 接线补丁核对（v1 已交付，仅确认）
- 工厂 `CreateGSRasterBackendFromEnv(regs)` 回退 CPU；`BindDisplayRegistersIfSupported` 分别绑 `GSCpuBackend`/`GSDx11Backend` 的 `SetDisplayRegisters`；`GS::GS()` 传 nullptr 构造、`init()` 绑定 regs 后 `Initialize`；`setRasterBackend` 原逻辑不动。
- 确认 v2 无需在前端新增 Vulkan/SwapChain 调用；Present 仍交回 CPU 帧（raylib）。

## 输出格式
- CMake 代码块标注落点文件与行号区间；
- 设计确认点用条目列出；
- 超上限标出截断行与续问点，不省略补丁关键行。
