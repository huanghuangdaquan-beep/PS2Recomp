# 完整替换位置：ps2xRuntime/CMakeLists.txt 末尾 WIN32 AND PS2X_ENABLE_FFMPEG install 块
if(WIN32 AND PS2X_ENABLE_FFMPEG)
    install(DIRECTORY "${FFMPEG_BIN_DIR}/"
        DESTINATION bin
        FILES_MATCHING
        PATTERN "*.dll"
    )
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt")
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES_FFMPEG.txt"
            DESTINATION bin
        )
    endif()
endif()