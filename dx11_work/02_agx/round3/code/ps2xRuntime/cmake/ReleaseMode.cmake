# === 增量补丁：衔接既有 FAST_MATH / AVX2 / CPU_BASELINE 选项（遵守第 E.15 便携基线纪律） ===
# 1. 默认便携基线为 x86-64-v2（SSE4.2 / POPCNT），禁止在发布构建中使用 -march=native。
# 2. AVX2 必须显式 opt-in（默认 OFF），且配合运行时 CPUID.7 EBX bit5 探测，防止 AVX1-only 机器 SIGILL。
# 3. 保留既有 FAST_MATH 开关不变。

set(PS2X_CPU_BASELINE "x86-64-v2" CACHE STRING
    "Portable x86-64 baseline ISA (default x86-64-v2; 'native' is forbidden in release builds)")
option(PS2X_ENABLE_AVX2 "Opt-in AVX2 span helpers (requires runtime CPUID.7 EBX bit5 check)" OFF)
option(PS2X_ENABLE_FAST_MATH "Enable fast floating-point math in release builds" OFF)

if(PS2X_CPU_BASELINE STREQUAL "native")
    message(FATAL_ERROR
        "PS2X_CPU_BASELINE=native (-march=native) is forbidden for portable release builds (policy E.15). "
        "Use 'x86-64-v2' and opt-in PS2X_ENABLE_AVX2=ON if targeting AVX2-capable CPUs.")
endif()

function(ps2x_apply_release_cpu_flags target_name)
    if(MSVC)
        if(PS2X_ENABLE_FAST_MATH)
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:/fp:fast>)
        endif()
        if(PS2X_ENABLE_AVX2)
            # Only enabled when explicitly opted in; runtime code still guards with ProbeCpuAvx2Support().
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:/arch:AVX2>)
            target_compile_definitions(${target_name} PRIVATE PS2X_COMPILED_WITH_AVX2=1)
        endif()
    else()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-march=${PS2X_CPU_BASELINE}>)
            if(PS2X_ENABLE_AVX2)
                target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-mavx2>)
                target_compile_definitions(${target_name} PRIVATE PS2X_COMPILED_WITH_AVX2=1)
            endif()
        endif()
        if(PS2X_ENABLE_FAST_MATH)
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-ffast-math>)
        endif()
    endif()
endfunction()