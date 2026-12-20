# 补丁：ps2xRuntime/CMakeLists.txt 接入 DX11 后端

## 来源与版本
- 初稿：reply_20 §1（r_ba67c62449fa518c / rc_ceeefa869eb09c12，4 Neon），其中目标名 `ps2xRuntime` 为占位错误。
- 更正：reply_23 §I（r_36927193618e4233 / rc_912e3ec2b93fca70，4 Neon，COMPLETED），真实静态库目标为 `ps2_runtime`（核实自 `ps2xRuntime/CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`）。
- 以下片段**以更正版为准**；reply_20 的 `PS2X_RUNTIME_TARGET` 占位写法弃用。

## 接入位置
`ps2xRuntime/CMakeLists.txt`，在 `add_library(ps2_runtime STATIC ...)`（约 line 378–399，GS 源显式列表）之后追加。根 `CMakeLists.txt` 零改动；`option()` 进入全局 Cache，配置时用 `-DPS2X_ENABLE_DX11=ON` 传入。

## 补丁片段（CMake）

```cmake
# File: ps2xRuntime/CMakeLists.txt（line 378 add_library(ps2_runtime STATIC ...) 之后）
option(PS2X_ENABLE_DX11 "Build the experimental DX11 GS raster backend" OFF)

if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_backend.cpp
        src/lib/gs/dx11/gs_dx11_config.cpp
        src/lib/gs/dx11/gs_dx11_device.cpp
        src/lib/gs/dx11/gs_dx11_eval.cpp
        src/lib/gs/dx11/gs_dx11_ring.cpp
        src/lib/gs/dx11/gs_dx11_shaders.cpp
        src/lib/gs/dx11/gs_dx11_vram.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_compile_definitions(ps2_runtime PUBLIC PS2X_ENABLE_DX11=1)
    target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler)

    set(PS2X_DX11_SHADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
    )
    set(PS2X_SHADER_OUT_DIR "${CMAKE_BINARY_DIR}/shaders")
    if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set(PS2X_SHADER_OUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders")
    endif()
    add_custom_target(ps2x_copy_dx11_shaders ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PS2X_SHADER_OUT_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PS2X_DX11_SHADERS} "${PS2X_SHADER_OUT_DIR}"
        VERBATIM
    )
    add_dependencies(ps2_runtime ps2x_copy_dx11_shaders)
else()
    # 非 WIN32 或 PS2X_ENABLE_DX11=OFF：完全排除 DX11 源与系统库，CPU 路径零改动
endif()
```

## 落地核对点（第 3 棒）
- 真实 GS 源显式列表在 378–399；追加的 7 个 dx11 .cpp 必须与该列表风格一致，路径相对 `ps2xRuntime/`。
- raylib 为 FetchContent（CMakeLists 78–84），`ps2_host_backend` 为 INTERFACE 库链接 raylib（约 238）；dx11 后端不链接 raylib，仅在 `ps2_runtime` 内。
- 已有 `/FORCE:MULTIPLE`（577–580）解决 raylib 与 WinAPI `CloseWindow` 符号冲突；本补丁不改动该项。
- ReleaseMode.cmake 已带 `/arch:AVX2` 与 `/fp:fast`：按纪要风险口径，后端口径为基线 x86-64-v2、禁 `/fp:fast`、AVX 运行时 CPUID 探测失败回退 SSE4.2；落地前需复核该编译选项是否调整（见 summary 风险节）。
- HLSL 拷贝目标目录须与 `GSDx11Shaders::LocateShaderDir()` 探测顺序一致：`PS2X_GS_DX11_SHADER_DIR` → exe 目录 `shaders/` → 相对 `shaders/`。

## v2 追加（第 30 轮，r_8cef23fdbaf9eee3/rc_c3ac688870acfa43，4 Neon）
- 编译选项不再写死 `/fp:fast` + `/arch:AVX2`，改由 `ReleaseMode.cmake` 两个 option 驱动：`PS2X_FAST_MATH`（默认 OFF→`/fp:precise`）、`PS2X_AVX2`（默认 OFF→`/arch:AVX`），详见同目录 `ReleaseMode.cmake.patch.md`。
- DX11 接入片段（`PS2X_ENABLE_DX11`、7 个 dx11 .cpp、include、`d3d11/dxgi/d3dcompiler` 链接、HLSL 拷贝 custom target）沿用 v1，无冲突；`target_compile_definitions` 用 `PRIVATE PS2X_ENABLE_DX11=1`（v1 写 PUBLIC 可收窄为 PRIVATE，落地时核对）。
- 新增运行期开关解析见 `gs_dx11_config.cpp`：`PS2X_DX11_SHADER_CACHE`（默认 OFF）、`PS2X_GS_PRESENT_FALLBACK`（默认 ON）、`PS2X_DX11_SKIP_VK`（仅口径，本项目无 VK）、`PS2X_DX11_RING_BYTES`（16–64 MiB）。
