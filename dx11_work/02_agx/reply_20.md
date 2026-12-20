生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写 CMake 改动与前端接线补丁
[Agent 状态] 编写 CMakeLists.txt 的 DX11 构建补丁
[思考] 更新文件配置以禁用默认选项
模型输出:
### 1. `ps2xRuntime/CMakeLists.txt` 补丁（约 line 378–399 GS 源文件区后追加）

```cmake
# File: ps2xRuntime/CMakeLists.txt（GS 源文件列表之后，约 line 400 处插入）
# DX11 后端默认 OFF；未验路径（HW_RT/BATCH/RING_REUSE/D1D2/GPU_TIMING）默认 OFF；
# 运行时设备或着色器初始化失败自动完整回退 GSCpuBackend。
option(PS2X_ENABLE_DX11 "Build the experimental DX11 GS raster backend" OFF)

# 【实现待定】将下方 PS2X_RUNTIME_TARGET 替换为本文件实际库目标名（如 ps2xRuntime）
set(PS2X_RUNTIME_TARGET ps2xRuntime)

if(WIN32 AND PS2X_ENABLE_DX11)
    set(PS2X_GS_DX11_SOURCES
        src/lib/gs/dx11/gs_dx11_backend.cpp
        src/lib/gs/dx11/gs_dx11_config.cpp
        src/lib/gs/dx11/gs_dx11_device.cpp
        src/lib/gs/dx11/gs_dx11_eval.cpp
        src/lib/gs/dx11/gs_dx11_ring.cpp
        src/lib/gs/dx11/gs_dx11_shaders.cpp
        src/lib/gs/dx11/gs_dx11_vram.cpp
    )

    set(PS2X_GS_DX11_SHADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
    )

    target_sources(${PS2X_RUNTIME_TARGET} PRIVATE ${PS2X_GS_DX11_SOURCES})
    target_include_directories(${PS2X_RUNTIME_TARGET}
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_compile_definitions(${PS2X_RUNTIME_TARGET} PUBLIC PS2X_ENABLE_DX11=1)
    target_link_libraries(${PS2X_RUNTIME_TARGET} PRIVATE d3d11 dxgi d3dcompiler)

    # 构建时将 HLSL 拷贝到运行时输出目录 shaders/，供 GSDx11Shaders::LocateShaderDir() 查找
    set(PS2X_SHADER_OUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders")
    if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set(PS2X_SHADER_OUT_DIR "${CMAKE_BINARY_DIR}/shaders")
    endif()
    add_custom_target(ps2x_copy_dx11_shaders ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PS2X_SHADER_OUT_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PS2X_GS_DX11_SHADERS} "${PS2X_SHADER_OUT_DIR}"
        COMMENT "Copying DX11 GS HLSL shaders to ${PS2X_SHADER_OUT_DIR}"
        VERBATIM
    )
    add_dependencies(${PS2X_RUNTIME_TARGET} ps2x_copy_dx11_shaders)
else()
    # 非 WIN32 或 PS2X_ENABLE_DX11=OFF：完全排除 DX11 源与系统库依赖，CPU 路径零改动
endif()
```

- **为何根 `CMakeLists.txt` 无需改动**：CMake `option(PS2X_ENABLE_DX11 ... OFF)` 写入全局 Cache，用户直接用 `-DPS2X_ENABLE_DX11=ON` 即可在根目录配置时传入 `add_subdirectory(ps2xRuntime)`；保持根 `CMakeLists.txt` 零侵入。

---

### 2. `ps2xRuntime/src/lib/gs/gs_frontend.cpp` 最小接线补丁

```cpp
// File: ps2xRuntime/src/lib/gs/gs_frontend.cpp
// (1) 顶部 include 区新增（仅在 PS2X_ENABLE_DX11=1 时引入，且该头文件零 Win32 污染）
#if defined(PS2X_ENABLE_DX11)
#include "runtime/gs/dx11/gs_dx11_backend.h"
#endif

namespace
{
std::unique_ptr<GSRasterBackend> CreateDefaultRasterBackend(const GSRegisters *regs)
{
#if defined(PS2X_ENABLE_DX11)
    return CreateGSRasterBackendFromEnv(regs);
#else
    auto cpu = std::make_unique<GSCpuBackend>();
    if (regs != nullptr) cpu->SetDisplayRegisters(regs);
    return cpu;
#endif
}

void BindDisplayRegistersIfSupported(GSRasterBackend *backend, const GSRegisters *regs) noexcept
{
    if (backend == nullptr || regs == nullptr) return;
    if (auto *cpu = dynamic_cast<GSCpuBackend *>(backend); cpu != nullptr)
    {
        cpu->SetDisplayRegisters(regs);
    }
#if defined(PS2X_ENABLE_DX11)
    else if (auto *dx = dynamic_cast<GSDx11Backend *>(backend); dx != nullptr)
    {
        dx->SetDisplayRegisters(regs);
    }
#endif
}
} // namespace

// (2) GS::GS()（约 line 108-112）：原 m_backend(std::make_unique<GSCpuBackend>()) 替换为：
//     构造期若尚无有效 GSRegisters*，传 nullptr，待 init() 绑定后再调用 BindDisplayRegistersIfSupported
GS::GS()
    : m_backend(CreateDefaultRasterBackend(nullptr))
{
    // 【实现待定】保留原有 GS::GS() 其余成员初始化语句不变
}

// (3) GS::init(...)（约 line 114-123）：空指针回退走同一工厂，再注入显示寄存器并 Initialize
void GS::init(uint8_t *vram, uint32_t vramSize, GSRegisters *regs)
{
    if (!m_backend)
    {
        m_backend = CreateDefaultRasterBackend(regs);
    }
    BindDisplayRegistersIfSupported(m_backend.get(), regs);
    m_backend->Initialize(vram, vramSize);
    // 【实现待定】保留原有 GS::init() 其余状态保存与锁保护逻辑不变
}

// (4) GS::setRasterBackend(std::unique_ptr<GSRasterBackend> backend)（约 line 1636-1663）：
//     原逻辑完全不修改（空参回退 CPU、切换前 Flush+Sync(Reset)+SnapshotVram、新后端 Initialize）。
```

**接入复核点**：
- `CreateGSRasterBackendFromEnv()` 返回 `GSDx11Backend` 后，其内部在 `Initialize()` 失败时自动回退自身持有的 `cpu_`，对外无需重换 `m_backend` 指针。
- `m_backendLifetimeMutex` 与 `m_stateMutex`（recursive_mutex）加锁范围与顺序完全不变。
- `PS2X_ENABLE_DX11=OFF` 或 `PS2X_GS_BACKEND=cpu` 时行为与原版 `GSCpuBackend` 100% 等价。

---

### 3. 老电脑优化构建与默认值清单

```text
// Release 构建基线与运行默认值检查单（仅 GS 后端范围）
1. 编译基线：
   - 保持 x86-64-v2（SSE4.2 / POPCNT）；严禁开启 /fp:fast（保护 VU1 浮点 bit-exact 校验）。
   - AVX/AVX2 优化路径必须走运行时 CPUID 探测，失败干净回退 SSE4.2。

2. 运行时默认值（全在 GSDx11Config 默认 false）：
   - PS2X_GS_BACKEND="cpu"；PS2X_ENABLE_DX11=OFF。
   - 未验路径全 OFF：HW_RT=0 / BATCH=0 / RING_REUSE=0 / D1D2=0 / GPU_TIMING=0 / PERF_LADDER=0。
   - 诊断/日志/激进日志/函数追踪/调试 UI/探针默认 OFF（PERF_PROBE=0，关闭时零 QPC 时钟读；开启时按 DIAG_INTERVAL=60 帧聚合）。
   - 错误检查预算 ERR_CHECK_BUDGET=64；老机器默认 CPU_ASYNC=0 减少异步线程同步开销。

3. 一期明确不做（超出 GS 后端范围）：
   - EE 调度、DMA 通道、IOP、VU1 微码、JIT / 静态重编译器、音频解码与 FMV 播放优化。
```
WebChannel 会话已建立并关闭 (SID=Kbjytn...qO_w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_ba67c62449fa518c responseId=rc_ceeefa869eb09c12
生成遥测: 出 1.8K tok · 解码 131.0 t/s (峰值 181) · 端到端 54.7 t/s · 首字 13.9s · 总 33.4s
