# === 补丁落点：ps2xRuntime/CMakeLists.txt ===
# 默认均 OFF：不强制依赖 FFmpeg，且缺 DLL 时仅 WARNING 不阻断本地开发构建
option(PS2X_ENABLE_FFMPEG "Enable optional LGPL FFmpeg acceleration & MP4 recording" OFF)
option(PS2X_FFMPEG_STRICT_DLL_COPY "Fail build if any core FFmpeg DLL is missing during POST_BUILD copy" OFF)

# POST_BUILD 拷贝调用（将 strict_mode 绑定到 PS2X_FFMPEG_STRICT_DLL_COPY，默认 OFF）：
# add_custom_command(TARGET ps2EntryRunner POST_BUILD
#     COMMAND "${CMAKE_COMMAND}"
#         "-Dsource_dir=${FFMPEG_BIN_DIR}"
#         "-Ddest_dir=$<TARGET_FILE_DIR:ps2EntryRunner>"
#         "-Dnotice_file=${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt"
#         "-Dprebuilt_tag=n7.1-241205"
#         "-Dstrict_mode=${PS2X_FFMPEG_STRICT_DLL_COPY}"
#         -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyFfmpegDlls.cmake"
#     COMMENT "Validating and copying LGPL FFmpeg runtime DLLs, manifest, and notice"
# )