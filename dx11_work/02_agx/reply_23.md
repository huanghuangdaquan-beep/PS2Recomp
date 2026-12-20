生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补充性能参数设置及工程配置说明
[Agent 状态] 补全 perf_ladder 常量及 CMake 配置
模型输出:
### G 尾（`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h`）

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h（接续 kProfileBScales）
// 两份口径并列，落地前以本机实测为准，不预设 auto 可用；一期 PERF_LADDER=0 默认关。
inline constexpr std::array<float, 13> kProfileBScales = {
    0.35f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.00f, 1.15f, 1.30f, 1.50f, 1.75f, 2.00f};
inline constexpr float kProfileBDownRatio = 0.92f;
inline constexpr float kProfileBUpRatio   = 0.97f;
inline constexpr uint32_t kProfileBLockSec = 15u;
} // namespace gs_dx11_ladder_profiles
```

---

### H. 老电脑优化补充项

1. **空图元 / 退化 / bbox 零像素**：已补 `skipEmptyMask`（`PS2X_DX11_SKIP_EMPTY`，默认 0）；`computePrimBbox` 在 CPU 侧判退化/空交；透明零贡献批次一期**只计数、不剔除**。
2. **Present 拷贝削减**：LOCAL→HOST 不另建 GPU 模型；`latchHostPresentationFrame → memcpy → UpdateTexture` 链不动。一期可削减点：仅 `!gpuColor_.isEmpty()` 时 `PullGpu()`，且只拷脏颜色页（不拉 `gpuZ_`）。
3. **FINISH 同步**：**已一致**。`Sync(Finish)` 单次冲刷往返，不做重叠历史与 GPU 时间戳（`GPU_TIMING=0`）。
4. **线程生命周期红线**（写入 `gs_dx11_backend.h` 类顶部注释）：
   - 任何新增 GS/提交/探针线程必须具备 `std::atomic<bool> stop` + `std::condition_variable` + `join()`；
   - 停机顺序：先封提交入口 → 置 `stop=true` → `notify_all()` → `join()`；**严禁 `detach()`**；探针线程随运行时退出序列结束；
   - 一期 `PS2X_GS_DX11_CPU_ASYNC=0`，不新增后台线程。
5. **编译基线**：**已一致**。x86-64-v2（SSE4.2/POPCNT），禁 `/fp:fast`，AVX/AVX2 运行时 CPUID 探测失败回退 SSE4.2。

---

### I. `ps2xRuntime/CMakeLists.txt` 更正片段（真实目标 `ps2_runtime`）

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
WebChannel 会话已建立并关闭 (SID=m3OqAI...w2jA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_36927193618e4233 responseId=rc_912e3ec2b93fca70
生成遥测: 出 1.1K tok · 解码 145.0 t/s (峰值 187) · 端到端 48.9 t/s · 首字 9.4s · 总 22.7s
