生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 整理编译选项及着色器缓存实现方案
[Agent 状态] 编写 ReleaseMode.cmake 编译选项逻辑
[思考] 检查代码配置以确保发布模式正常运行
模型输出:
## 1. `ps2xRuntime/cmake/ReleaseMode.cmake`（约 lines 1–50，完整替换）

采用 **条件变量列表 + `$<$<CONFIG:Release>:...>`** 写法（未用深层嵌套生成器表达式），理由：在 MSVC / clang-cl + Ninja 下可读性高、无 `$<AND:...>` 转义隐患，且仅作用于 Release 配置不污染 Debug 调试。

```cmake
# ps2xRuntime/cmake/ReleaseMode.cmake (lines 1-50 完整替换)
# 版本：v2（来源：第 30 轮 / 回执坐标：【待填】）
# 相对原基线变更：
#   1. 移除硬编码 /fp:fast 与 /arch:AVX2；
#   2. 新增 PS2X_FAST_MATH（默认 OFF -> /fp:precise，保 VU1 bit-exact，避免 FMA 单舍入在启动 80 次后发散）；
#   3. 新增 PS2X_AVX2（默认 OFF -> /arch:AVX，排除 AVX2 防止无 AVX2 老 CPU 直接 SIGILL；
#      注：运行时 CPUID 探测失败回退 SSE4.2 属二期；若目标机连 AVX 也不支持，二期可再加纯 SSE4.2 开关不传 /arch:AVX）。

option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)

function(EnableFastReleaseMode TargetName)
    if(MSVC)
        if(PS2X_FAST_MATH)
            set(_ps2x_fp_flag "/fp:fast")
        else()
            set(_ps2x_fp_flag "/fp:precise")
        endif()

        if(PS2X_AVX2)
            set(_ps2x_arch_flag "/arch:AVX2")
        else()
            set(_ps2x_arch_flag "/arch:AVX")
        endif()

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:
                /O2 /Ob2 /Oi /GL /Gy /Gw /GF
                /Zc:inline /GS- /Qspectre-
                ${_ps2x_fp_flag}
                ${_ps2x_arch_flag}
            >
        )

        target_link_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
        )
    endif()
endfunction()
```

## 2. `ps2xRuntime/CMakeLists.txt` DX11 接入核对（沿用 v1，无冲突）

- **目标与选项**：`option(PS2X_ENABLE_DX11 "Enable Windows DX11 GS raster backend" OFF)`；所有改动仅在 `if(WIN32 AND PS2X_ENABLE_DX11)` 内作用于真实静态库目标 `ps2_runtime`（`CMakeLists.txt:378`）。
- **源文件与编译/链接**：`target_sources(ps2_runtime PRIVATE ...)` 追加 7 个 `dx11/*.cpp`（`config/eval/device/ring/vram/shaders/backend`）；追加私有 include 目录；`target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_DX11=1)`；链接 `d3d11`、`dxgi`、`d3dcompiler`；保留 HLSL 拷贝 `add_custom_target` 与 `add_dependencies(ps2_runtime ...)`。
- **兼容性确认**：与 `EnableFastReleaseMode(ps2_runtime)` / `EnableFastReleaseMode(ps2EntryRunner)`（`560–561`）、`ps2_host_backend`（raylib FetchContent）及 `/FORCE:MULTIPLE`（`577–580`）均无冲突，无需重写。

## 3. 着色器 DXBC 磁盘缓存设计确认（一期仅开关与规范，二期落地【实现待定】）

- **开关**：`PS2X_DX11_SHADER_CACHE`，默认 `0`（OFF）；未设或 `0` 时完全跳过磁盘读写。
- **哈希键**：FNV-1a 64 位，`offset = 14695981039346656037ULL`，`prime = 1099511628211ULL`。
- **路径规范**：`%TEMP%\zhz3_dx11_cache\<shaderName>_<16hexKey>.dxbc`（16 位小写十六进制）。
- **二期落地必核对项**：
  1. 键输入必须完整覆盖：目标 `.hlsl` 源码字节 + 被 `#include` 的 `gs_uav_common.hlsl` 字节 + 入口名 + Profile（`vs_5_0`/`ps_5_0`）+ `D3DCompile` flags + 宏定义列表 + `D3DCOMPILER_VERSION`（或 `d3dcompiler_47.dll` 版本信息），任一变化自动失效。
  2. 回读校验：检查最小长度、`"DXBC"` 魔数头与头部声明尺寸；任一异常（截断/权限/损坏）静默删除或忽略并回退即时 `D3DCompile`，不阻断启动。
  3. 写入原子性：先写同目录 `.tmp` 再 `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)`，避免多进程/异常退出留下半截 `.dxbc`。

## 4. `ps2xRuntime/src/lib/gs/gs_frontend.cpp` 接线补丁核对（沿用 v1）

- **工厂与回退**：`CreateGSRasterBackendFromEnv(regs)` 在未启用或设备/编译失败时自动回退 `GSCpuBackend`，不破坏既有默认路径。
- **寄存器绑定与初始化**：`BindDisplayRegistersIfSupported` 分别处理 `GSCpuBackend` 与 `GSDx11Backend` 的 `SetDisplayRegisters`；`GS::GS()` 传 `nullptr` 构造，`GS::init()` 绑定 `regs` 后执行 `Initialize(vram, vramSize)`；`GS::setRasterBackend()` 原 `Flush()` + `Sync(Reset)` + `SnapshotVram()` 逻辑不变。
- **v2 边界确认**：前端不新增任何 Vulkan / SDL / `IDXGISwapChain` 调用；一期 `Present(request)` 仍由被包裹 `GSCpuBackend` 产出 `PresentationFrame` RGBA 交回 raylib。
WebChannel 会话已建立并关闭 (SID=JMtQOv...TX7w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_8cef23fdbaf9eee3 responseId=rc_c3ac688870acfa43
生成遥测: 出 1.3K tok · 解码 131.5 t/s (峰值 168) · 端到端 32.5 t/s · 首字 24.8s · 总 41.0s
