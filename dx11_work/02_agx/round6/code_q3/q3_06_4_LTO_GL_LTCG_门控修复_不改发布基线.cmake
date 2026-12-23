# 落点：ps2xRuntime/cmake/ReleaseMode.cmake，替换第 22–77 行完整 EnableFastReleaseMode 函数
function(EnableFastReleaseMode TargetName)
    message("> Enabling optimization for: ${TargetName}")
    if(MSVC)
        if(PS2X_FAST_MATH)
            set(_ps2x_fp_flag "/fp:fast")
        else()
            set(_ps2x_fp_flag "/fp:precise")
        endif()

        if(PS2X_AVX2 OR PS2X_CPU_BASELINE STREQUAL "avx2")
            set(_ps2x_arch_flag "/arch:AVX2")
        elseif(PS2X_CPU_BASELINE STREQUAL "avx")
            set(_ps2x_arch_flag "/arch:AVX")
        else()
            set(_ps2x_arch_flag "")
        endif()

        set(_ps2x_rel_opts
            /O2 # speed
            /Ob2 # inline aggressively
            /Oi # intrinsics
            /Gy # function-level linking
            /Gw # global data in COMDAT
            /GF # string pooling
            /Zc:inline # remove unreferenced inline
            /DNDEBUG
            /GS- # Disable Buffer Security Check (faster)
            ${_ps2x_fp_flag}
        )
        # 仅在 PS2X_ENABLE_LTO=ON 时启用 /GL，确保迭代构建传 -DPS2X_ENABLE_LTO=OFF 真正生效
        if(PS2X_ENABLE_LTO)
            list(APPEND _ps2x_rel_opts /GL) # whole program opt
        endif()
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()
        list(APPEND _ps2x_rel_opts /Qspectre-) # Disable Spectre mitigations (faster), cl.exe only

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            set(_ps2x_rel_link_opts
                /OPT:REF # remove unreferenced
                /OPT:ICF # fold identical COMDAT
            )
            # /LTCG 与 /GL 成对受 PS2X_ENABLE_LTO 控制；关闭后增量链接不再触发全程序代码生成
            if(PS2X_ENABLE_LTO)
                list(APPEND _ps2x_rel_link_opts /LTCG)
            endif()

            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:${_ps2x_rel_link_opts}>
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
        message(WARNING "Interprocedural optimization not supported: ${IPO_ERROR}")
    endif()
endfunction()