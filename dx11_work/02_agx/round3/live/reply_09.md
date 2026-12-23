生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 梳理前端工厂布线补丁需求
模型输出:
### 1. 补丁涉及文件清单与合入方式

| 相对 `ps2xRuntime/` 路径 | 变更方式 | 作用说明 |
| :--- | :--- | :--- |
| `include/runtime/gs/gl/gs_gl_factory.h` | **完整新增文件** | 声明 `ShouldSelectGSGlBackendFromEnv()` 与 `CreateGSGlBackendFromEnv()`，供 `gs_frontend.cpp` 与 `gs_dx11_backend.cpp` 零耦合调用（不暴露 WGL/GL 符号） |
| `cmake/OpenGLBackend.cmake` | **完整新增文件** | 定义 `PS2X_ENABLE_OPENGL`（默认 OFF，仅 WIN32）、向 `ps2_runtime` 注入 7 个 GL `.cpp`、链接 `opengl32`、导出 `PS2X_ENABLE_OPENGL=0/1` |
| `CMakeLists.txt` | **局部增量补丁** | 引入 `include(cmake/OpenGLBackend.cmake)`（并列于现有 `PS2X_ENABLE_DX11`，保证 4 种 ON/OFF 组合均可编译） |
| `cmake/ReleaseMode.cmake` | **局部增量补丁** | 核对便携基线（非 MSVC 用 `-march=x86-64-v2`，禁止 `-march=native`；AVX2 显式 opt-in） |
| `src/lib/gs/gs_frontend.cpp` | **局部增量补丁** | 在 `CreateDefaultRasterBackend(regs)` 与 `BindDisplayRegistersIfSupported(...)` 中接入 `PS2X_GS_BACKEND=gl` 分支（确保 `DX11=OFF, OPENGL=ON` 时独立工作） |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | **局部增量补丁** | 在 `CreateGSRasterBackendFromEnv(displayRegs)` 中识别 `PS2X_GS_BACKEND=gl` 并优先转交 GL 工厂（兼容 `DX11=ON, OPENGL=ON` 双开配置） |

---

### 2. 完整新增文件（可直接落盘）

=== FILE: include/runtime/gs/gl/gs_gl_factory.h ===
```cpp
#pragma once

#include "runtime/gs/gs_backend.h"

#include <memory>

// 解析环境变量（PS2X_GS_BACKEND=gl|opengl，或在 PS2X_GS_BACKEND 未设时兼容 PS2X_GS_GL=1 / PS2X_GL=1）。
// 默认 OFF：未设置环境变量时返回 false。
bool ShouldSelectGSGlBackendFromEnv();

// 创建 GL 后端（或未启用时返回 GSCpuBackend）。
// 若运行期无可用 GL 3.3+ 硬件上下文、仅存在 Microsoft GDI Generic 1.1、无 WGL 扩展或着色器编译失败，
// GSGlBackend::Initialize() 内部会粘性切回被包裹的 GSCpuBackend，不返回空指针且不崩溃。
std::unique_ptr<GSRasterBackend> CreateGSGlBackendFromEnv();
```

=== FILE: cmake/OpenGLBackend.cmake ===
```cmake
# 实验性 OpenGL 3.3+ GS 光栅后端（Windows WGL，默认 OFF）
# 与现有 PS2X_ENABLE_DX11 完全并列，支持 4 种 ON/OFF 组合构建，不破坏已有 CPU / DX11 路径。

option(PS2X_ENABLE_OPENGL "Build experimental OpenGL GS raster backend" OFF)

if(NOT WIN32)
    set(PS2X_ENABLE_OPENGL OFF CACHE BOOL "OpenGL GS raster backend is Windows WGL only" FORCE)
endif()

if(PS2X_ENABLE_OPENGL)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/gl/gs_gl_config.cpp
        src/lib/gs/gl/gs_gl_device.cpp
        src/lib/gs/gl/gs_gl_vram.cpp
        src/lib/gs/gl/gs_gl_ring.cpp
        src/lib/gs/gl/gs_gl_state.cpp
        src/lib/gs/gl/gs_gl_shaders.cpp
        src/lib/gs/gl/gs_gl_backend.cpp
    )
    target_compile_definitions(ps2_runtime PUBLIC PS2X_ENABLE_OPENGL=1)
    # 仅链接系统 opengl32.lib；不引入 glad/GLEW 等任何外部图形库
    target_link_libraries(ps2_runtime PUBLIC opengl32)
else()
    target_compile_definitions(ps2_runtime PUBLIC PS2X_ENABLE_OPENGL=0)
endif()
```

---

### 3. 局部增量接线补丁（按仓库实际位置合入）

> **说明**：资料中未提供 `CMakeLists.txt`、`cmake/ReleaseMode.cmake`、`gs_frontend.cpp`、`gs_dx11_backend.cpp` 的全文逐行内容，以下均给出**无省略的完整局部增量块**，落盘时按对应锚点合入，不删除原有代码。

#### 3.1 `ps2xRuntime/CMakeLists.txt`（局部增量，置于 `ps2_runtime` 目标定义与 `PS2X_ENABLE_DX11` 块之后）

```cmake
include(${CMAKE_CURRENT_LIST_DIR}/cmake/OpenGLBackend.cmake)
```

> **GLSL 资源处理方案取舍**：
> - **采用方案（默认）**：GLSL 430 / 330 源码直接内嵌为 `gs_gl_shaders.cpp` 内的 C++ 原始字符串常量；**无需**像 DX11 HLSL 那样为每个可执行目标配置 `POST_BUILD` 拷贝到 exe 旁 `shaders/`，彻底避免运行期工作目录不一致导致的着色器找不到问题。
> - **可选外置覆盖**：若调试期需要热改着色器而不重编，可设置 `PS2X_GL_SHADER_DIR=<目录>`（默认空），`GSGlShaders::Initialize()` 会按 `gs_gl_vs.glsl`、`gs_gl_fbo_fs.glsl`、`gs_gl_image43_fs.glsl` 优先加载，与 DX11 的 `shaders/` 路径约定对齐。

#### 3.2 `ps2xRuntime/cmake/ReleaseMode.cmake`（便携基线守卫检查，遵守第 E.15）

```cmake
# 便携基线约束：禁止 -march=native；非 MSVC 发布基线固定为 -march=x86-64-v2（SSE4.2/POPCNT），
# AVX2 仅在显式 opt-in 时启用（运行时需配合 CPUID.7 EBX bit5 检查）。
option(PS2X_ENABLE_AVX2 "Explicitly opt-in to AVX2 codegen (requires runtime CPUID check)" OFF)

if(NOT MSVC)
    if(PS2X_ENABLE_AVX2)
        target_compile_options(ps2_runtime PRIVATE $<$<CONFIG:Release>:-march=x86-64-v2 -mavx2>)
    else()
        target_compile_options(ps2_runtime PRIVATE $<$<CONFIG:Release>:-march=x86-64-v2>)
    endif()
else()
    if(PS2X_ENABLE_AVX2)
        target_compile_options(ps2_runtime PRIVATE $<$<CONFIG:Release>:/arch:AVX2>)
    endif()
endif()
```

#### 3.3 `ps2xRuntime/src/lib/gs/gs_frontend.cpp`（局部增量接线）

在文件顶部 `#include` 区增加（受宏保护，不影响 `PS2X_ENABLE_OPENGL=OFF` 构建）：

```cpp
#if defined(PS2X_ENABLE_OPENGL) && PS2X_ENABLE_OPENGL
#include "runtime/gs/gl/gs_gl_backend.h"
#include "runtime/gs/gl/gs_gl_factory.h"
#endif
```

在匿名命名空间 `CreateDefaultRasterBackend(regs)` 入口最前增加 GL 选择分支（保证 `PS2X_ENABLE_DX11=OFF, PS2X_ENABLE_OPENGL=ON` 与 `DX11=ON, OPENGL=ON` 均可正常走通）：

```cpp
#if defined(PS2X_ENABLE_OPENGL) && PS2X_ENABLE_OPENGL
if (ShouldSelectGSGlBackendFromEnv())
{
    auto glBackend = CreateGSGlBackendFromEnv();
    BindDisplayRegistersIfSupported(glBackend.get(), regs);
    return glBackend;
}
#endif
```

在 `BindDisplayRegistersIfSupported(...)` 内：`GSGlBackend` 一期通过 `Present(const GSPresentationRequest &request)` 参数直接接收 `dispfb1/display1/dispfb2/display2/pmode/smode2`，无需强依赖额外寄存器指针绑定，因此现有 `dynamic_cast<GSDx11Backend *>(...)` 分支保持原样不动即可（非 DX11 后端自动无副作用跳过）。

#### 3.4 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（局部增量：兼容直接调用 `CreateGSRasterBackendFromEnv`）

在 `CreateGSRasterBackendFromEnv(displayRegs)` 入口增加 `gl` 优先识别：

```cpp
#if defined(PS2X_ENABLE_OPENGL) && PS2X_ENABLE_OPENGL
if (ShouldSelectGSGlBackendFromEnv())
{
    return CreateGSGlBackendFromEnv();
}
#endif
```

#### 3.5 `PS2X_GS_BACKEND` 优先级与回退顺序

| 优先级 | 环境变量条件 | 选中后端 | 编译关或初始化失败时的回退行为 |
| :---: | :--- | :--- | :--- |
| 1 | `PS2X_GS_BACKEND=cpu` | `GSCpuBackend` | 直接走 CPU |
| 2 | `PS2X_GS_BACKEND=gl` 或 `opengl` | `GSGlBackend` | `PS2X_ENABLE_OPENGL=0` 时回退 `GSCpuBackend`；运行期上下文/扩展/着色器失败时 `GSGlBackend` 内部粘性回退 `cpu_` |
| 3 | `PS2X_GS_BACKEND=dx11` | `GSDx11Backend` | `PS2X_ENABLE_DX11=0` 或 D3D11 失败时回退 `GSCpuBackend` |
| 4 | `PS2X_GS_BACKEND` 未设，且 `PS2X_GS_GL=1` / `PS2X_GL=1` | `GSGlBackend` | 同优先级 2 |
| 5 | `PS2X_GS_BACKEND` 未设，且 `PS2X_GS_DX11=1` / `PS2X_DX11=1` | `GSDx11Backend` | 同优先级 3 |
| 6 | 以上均未设（或未知取值） | `GSCpuBackend` | 默认路径（新路径默认 OFF；回滚方式：取消设置环境变量即可） |

---

### 4. 诊断与运行期环境变量完整清单（默认关闭，热路径只读 `bool`）

所有诊断输出统一前缀 `[GS-GL] `，均在 `LoadGSGlConfigFromEnv()` / `GSGlDevice::Initialize()` 阶段一次性解析，热路径严禁字符串扫描。

| 环境变量名 | 合法取值 | 默认值 | 解析时机 | 行为说明 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_GS_BACKEND` | `cpu` \| `dx11` \| `gl` | `cpu` | 工厂创建 | 后端总开关，默认 OFF |
| `PS2X_GS_GL` / `PS2X_GL` | `0` \| `1` | `0` | 工厂创建 | 仅 `PS2X_GS_BACKEND` 未设时的 GL 兼容别名 |
| `PS2X_GL_DEBUG` | `0` \| `1` | `0` | `Initialize` | 打印 WGL 上下文探测（4.6→3.3）、扩展/能力位、着色器编译日志与设备丢失原因 |
| `PS2X_GL_DIAG` | `0` \| `1` | `0` | `Initialize` | 每 `PS2X_GL_DIAG_INTERVAL` 帧输出 `GPUPrims`、`FallbackPrims`、`AvgBatch`、`RingOverflows`、`PboReadbacks/Waits` |
| `PS2X_GL_DIAG_INTERVAL` | `10..3600` | `120` | `Initialize` | 诊断统计打印帧间隔（仅 `PS2X_GL_DIAG=1` 时有效） |
| `PS2X_GL_FAIL_TEST` | `none` \| `context` \| `shaders` \| `runtime_loss` | `none` | `Initialize` | 故障注入探测钩子：强制触发上下文失败、着色器编译失败或首次冲刷设备丢失，用于验证粘性回退 `GSCpuBackend` 不崩 |
| `PS2X_GL_PATH` | `fbo33` \| `auto` \| `image43` | `fbo33` | `Initialize` | 写回路径选择；`image43` 属未验证路径默认 OFF |
| `PS2X_GL_PBO_READBACK` | `0` \| `1` | `1` | `Initialize` | 双 PBO 显示矩形异步读回开关（置 `0` 退回同步读回排障） |
| `PS2X_GL_PBO_NONBLOCK` | `0` \| `1` | `0` | `Initialize` | 未验证路径默认 OFF；允许上一帧 PBO 未就绪时不阻塞等待 |
| `PS2X_GL_PERSISTENT_RING` | `0` \| `1` | `0` | `Initialize` | 未验证路径默认 OFF；需 GL 4.4 / `GL_ARB_buffer_storage` |
| `PS2X_GL_ENABLE_DEPTH` | `0` \| `1` | `0` | `Initialize` | 未验证路径默认 OFF；待核实 `zmask` 位极性后方允许开启 |
| `PS2X_GL_REUSE_CURRENT_CTX` | `0` \| `1` | `0` | `Initialize` | 未验证路径默认 OFF；尝试非持有复用当前线程 WGL 上下文 |
| `PS2X_GL_RING_MB` | `2..16`（取 2 的幂） | `4` | `Initialize` | 环形 VBO 总容量（MiB） |
| `PS2X_GL_MAX_BATCH_VERTS` | `300..65532`（3 的倍数） | `12288` | `Initialize` | 单批最大顶点数 |
| `PS2X_GL_SHADER_DIR` | 目录路径 | 空（内嵌） | `Initialize` | 可选外部 GLSL 覆盖目录 |

---

### 5. 未验证 / 风险（待实测）

1. **4 种 CMake 配置矩阵实机编译未实测**：
   - 需在 Windows + MSVC C++20 环境下分别构建验证 `(PS2X_ENABLE_DX11=OFF/ON) × (PS2X_ENABLE_OPENGL=OFF/ON)` 共 4 组配置，确认零编译错误、零链接冲突且 `ps2_runtime` 与 `ps2EntryRunner` 行为不受影响。
2. **`ps2_runtime.cpp` 异步 GS 覆盖构造点（资料中未见，需自行验证）**：
   - 若仓库内存在绕过 `CreateDefaultRasterBackend` 而直接 `std::make_unique<GSCpuBackend>()` 的异步 GS 覆盖分支，需在真机联调前核实是否一并接入工厂，否则异步 GS 模式下设置 `PS2X_GS_BACKEND=gl` 将不会路由到 `GSGlBackend`。
3. **`ReleaseMode.cmake` 既有选项兼容性（资料中未见全文，需自行验证）**：
   - 第 C 节提及 `ps2xRuntime/cmake/ReleaseMode.cmake` 已有 `FAST_MATH/AVX2/CPU_BASELINE` 选项，合入第 3.2 节时需与仓库原有变量名对齐，避免重复定义或与既有 `PS2X_CPU_BASELINE` 冲突。
4. **故障注入与 HD4400 真机验收未实测**：
   - 落盘编译后需在 i3-4170 + HD4400（GL 4.3，驱动 20.19.15.4531）实测：
     - 默认不设 env → 仍走 `GSCpuBackend` 且画面/性能零回退；
     - `PS2X_GS_BACKEND=gl` + `PS2X_GL_FAIL_TEST=context` / `shaders` / `runtime_loss` → 均干净粘性回退 `GSCpuBackend`，无崩溃、无句柄泄漏；
     - 性能验收严格以 `guest_flip_hz`（`vid::Flip`）p95/p99 与最长慢帧为准（与 `host_hz` 分开统计，遵守第 E.16）。
WebChannel 会话已建立并关闭 (SID=f7UwpC...LgFg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_6183c4d031413a71 responseId=rc_31b3f7c841c204f0
生成遥测: 出 3.5K tok · 解码 142.8 t/s (峰值 200) · 端到端 61.9 t/s · 首字 24.0s · 总 52.3s
