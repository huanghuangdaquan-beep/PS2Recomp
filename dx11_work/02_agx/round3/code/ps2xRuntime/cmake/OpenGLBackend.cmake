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