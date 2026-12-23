# 落点：ps2xRuntime/CMakeLists.txt，替换原第 20–34 行
if(PS2X_ENABLE_SCCACHE)
    find_program(PS2X_SCCACHE_PROGRAM sccache)

    if(PS2X_SCCACHE_PROGRAM)
        # 仅对 Ninja / Makefile 生成器生效；VS 生成器会忽略这两个变量
        if(CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")
        endif()

        set(CMAKE_CXX_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")

        # MSVC 下 sccache 无法缓存依赖 mspdbsrv.exe 的 /Zi 共享 PDB，
        # 启用 CMP0141 并切换为 Embedded(/Z7) 把调试信息内嵌进 .obj，由链接器最终汇总成 .pdb
        if(MSVC)
            if(POLICY CMP0141)
                cmake_policy(SET CMP0141 NEW)
            endif()
            set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
                "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
        endif()

        if(CMAKE_GENERATOR MATCHES "Visual Studio")
            message(WARNING
                "PS2X_ENABLE_SCCACHE=ON under '${CMAKE_GENERATOR}': "
                "VS generator ignores CMAKE_<LANG>_COMPILER_LAUNCHER. "
                "Use -G Ninja (recommended) or enable PS2X_ENABLE_VS_SCCACHE_SHIM.")
        else()
            message(STATUS "Using sccache: ${PS2X_SCCACHE_PROGRAM}")
        endif()
    else()
        message(STATUS "sccache not found; continuing without compiler launcher")
    endif()
endif()