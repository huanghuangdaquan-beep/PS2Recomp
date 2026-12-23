# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_tex_state.cpp ===
# 不改变 PS2X_ENABLE_DX11=OFF 的任何目标源列表或链接库。
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_tex_state.cpp
    )
endif()