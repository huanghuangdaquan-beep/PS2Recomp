# 补丁：ReleaseMode.cmake 编译选项改造（PS2X_FAST_MATH / PS2X_AVX2，默认 OFF）

## 来源与版本
- v2 第二轮补读同步：第 30 轮，回执 `r_8cef23fdbaf9eee3 / rc_c3ac688870acfa43`（4 Neon，COMPLETED）。
- 基线：`ps2xRuntime/cmake/ReleaseMode.cmake` 现写死 `/fp:fast`（:20）与 `/arch:AVX2`（:22）。

## 背景风险（补读实测口径）
- `/fp:fast` 破坏 VU1 浮点 bit-exact：FMA 单舍入 1 ulp 误差，启动约 80 次后发散；默认必须 `/fp:precise`。
- `/arch:AVX2` 在无 AVX2 指令集的老 CPU（HD4400/Haswell 世代整机或更老）上直接 SIGILL；基线必须可在仅 SSE4.2+POPCNT（x86-64-v2）机器运行。
- AVX 运行时 CPUID 探测失败回退 SSE4.2 属二期；编译期 `/arch:AVX` 已排除 AVX2 指令集。

## 补丁片段（`ps2xRuntime/cmake/ReleaseMode.cmake`，完整替换）

> 说明：保留原文件顶部 `include(CheckIPOSupported)`、`PS2X_ENABLE_LTO` option、`check_ipo_supported` 与函数末尾 LTO 块；下列片段在原结构上新增两个 option 并改造 `target_compile_options` 标志选择。`/DNDEBUG` 保留。

```cmake
include(CheckIPOSupported)

option(PS2X_ENABLE_LTO "Link Release targets with interprocedural optimization" ON)
option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

function(EnableFastReleaseMode TargetName)
    message("> Enabling optimization for: ${TargetName}")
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
                /O2            # speed
                /Ob2           # inline aggressively
                /Oi            # intrinsics
                /GL            # whole program opt
                /Gy            # function-level linking
                /Gw            # global data in COMDAT
                /GF            # string pooling
                /Zc:inline     # remove unreferenced inline
                /GS-           # disable buffer security check (faster)
                /DNDEBUG
                ${_ps2x_fp_flag}
                ${_ps2x_arch_flag}
                $<$<CXX_COMPILER_ID:MSVC>:/Qspectre-> # cl.exe only; clang-cl rejects
            >
        )

        if(TARGET ${TargetName})
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:
                    /LTCG
                    /OPT:REF
                    /OPT:ICF
                >
            )
        endif()
    endif()

    # ThinLTO over thousands of generated functions needs many GB per link; iteration builds turn it off.
    if(NOT PS2X_ENABLE_LTO)
        return()
    endif()

    if(IPO_SUPPORTED)
        set_property(TARGET ${TargetName} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(WARNING "Interprocedural optimization not supported: ${ipo_error}")
    endif()
endfunction()
```

## 落地核对点（第 3 棒）
- 调用点不变：`CMakeLists.txt:560–561` `EnableFastReleaseMode(ps2_runtime)` / `EnableFastReleaseMode(ps2EntryRunner)`。
- 配置时可传 `-DPS2X_FAST_MATH=ON` / `-DPS2X_AVX2=ON` 显式打开；默认 OFF 即 `/fp:precise` + `/arch:AVX`。
- 非 MSVC（clang-cl/GCC）走原 LTO 分支；`/Qspectre-` 仅 cl.exe，clang-cl 不接受。
- 与 `/FORCE:MULTIPLE`（577–580）、raylib FetchContent、`ps2_host_backend` INTERFACE 库无冲突。
