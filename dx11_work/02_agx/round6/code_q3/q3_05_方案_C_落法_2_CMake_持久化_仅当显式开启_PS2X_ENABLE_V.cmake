# 落点：ps2xRuntime/CMakeLists.txt，紧接在方案 A 的 sccache 块之后（默认 OFF，不影响基线）
option(PS2X_ENABLE_VS_SCCACHE_SHIM
    "Route Visual Studio MSBuild CL tasks through launch-cl.cmd shim for sccache" OFF)
set(PS2X_VS_SCCACHE_SHIM_DIR "" CACHE PATH
    "Directory containing launch-cl.cmd when PS2X_ENABLE_VS_SCCACHE_SHIM=ON")

if(PS2X_ENABLE_SCCACHE AND PS2X_ENABLE_VS_SCCACHE_SHIM AND CMAKE_GENERATOR MATCHES "Visual Studio")
    if(NOT EXISTS "${PS2X_VS_SCCACHE_SHIM_DIR}/launch-cl.cmd")
        message(FATAL_ERROR
            "PS2X_ENABLE_VS_SCCACHE_SHIM=ON requires launch-cl.cmd under PS2X_VS_SCCACHE_SHIM_DIR")
    endif()

    # 持久化写入所有后续目标的 .vcxproj PropertyGroup Globals，同时关闭 TrackFileAccess 避免 Tracker 冲突
    list(APPEND CMAKE_VS_GLOBALS
        "CLToolExe=launch-cl.cmd"
        "CLToolPath=${PS2X_VS_SCCACHE_SHIM_DIR}"
        "TrackFileAccess=false"
    )
    message(STATUS "Using VS sccache shim: ${PS2X_VS_SCCACHE_SHIM_DIR}/launch-cl.cmd")
endif()