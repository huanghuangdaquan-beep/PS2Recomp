# 用法：cmake -DFFMPEG_BIN_DIR=<dir> -DOUTPUT_DIR=<dir> -DPS2X_STRICT_DLL_COPY=OFF -P cmake/CopyFfmpegDlls.cmake
if(NOT DEFINED OUTPUT_DIR OR OUTPUT_DIR STREQUAL "")
    message(FATAL_ERROR "[CopyFfmpegDlls] OUTPUT_DIR is required.")
endif()

if(NOT DEFINED PS2X_STRICT_DLL_COPY)
    if(DEFINED ENV{PS2X_STRICT_DLL_COPY} AND NOT "$ENV{PS2X_STRICT_DLL_COPY}" STREQUAL "" AND NOT "$ENV{PS2X_STRICT_DLL_COPY}" STREQUAL "0")
        set(PS2X_STRICT_DLL_COPY ON)
    else()
        set(PS2X_STRICT_DLL_COPY OFF)
    endif()
endif()

file(MAKE_DIRECTORY "${OUTPUT_DIR}")

# 1. GPL / 非自由污染库打包阶段硬阻断（任何模式均不可豁免）
set(_GPL_BLACKLIST_REGEX "(x264|x265|fdk[-_]?aac|postproc)")
set(_ALL_SRC_DLLS "")
if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
    file(GLOB _ALL_SRC_DLLS "${FFMPEG_BIN_DIR}/*.dll")
endif()
foreach(_dll IN LISTS _ALL_SRC_DLLS)
    get_filename_component(_name "${_dll}" NAME)
    string(TOLOWER "${_name}" _name_lower)
    if(_name_lower MATCHES "${_GPL_BLACKLIST_REGEX}")
        message(FATAL_ERROR "[CopyFfmpegDlls] GPL/non-free DLL blocked: ${_name}")
    endif()
endforeach()

# 2. 核心 5 库强校验（LGPL-2.1+）
set(_CORE_LIBS avcodec avformat avutil swscale swresample)
set(_MANIFEST_ENTRIES "")
set(_MISSING_CORE "")
foreach(_lib IN LISTS _CORE_LIBS)
    set(_matched "")
    if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
        file(GLOB _candidates "${FFMPEG_BIN_DIR}/${_lib}-*.dll" "${FFMPEG_BIN_DIR}/${_lib}.dll")
        list(SORT _candidates)
        if(_candidates)
            list(GET _candidates 0 _matched)
        endif()
    endif()
    if(_matched)
        get_filename_component(_fname "${_matched}" NAME)
        string(REGEX MATCH "[0-9]+" _ver "${_fname}")
        if(_ver STREQUAL "")
            set(_ver "unversioned")
        endif()
        file(COPY "${_matched}" DESTINATION "${OUTPUT_DIR}")
        list(APPEND _MANIFEST_ENTRIES
            "    {\"file\": \"${_fname}\", \"component\": \"${_lib}\", \"version\": \"${_ver}\", \"license\": \"LGPL-2.1-or-later\", \"status\": \"copied\"}")
    else()
        list(APPEND _MISSING_CORE "${_lib}")
        list(APPEND _MANIFEST_ENTRIES
            "    {\"file\": \"${_lib}-*.dll\", \"component\": \"${_lib}\", \"version\": \"unknown\", \"license\": \"LGPL-2.1-or-later\", \"status\": \"missing\"}")
    endif()
endforeach()

# 3. 附属 LGPL/MIT/BSD/zlib 依赖白名单 GLOB 拷贝
set(_AUX_PATTERNS
    "zlib*.dll:zlib"
    "bz2*.dll:BSD-like"
    "libbz2*.dll:BSD-like"
    "iconv*.dll:LGPL-2.1-or-later"
    "libiconv*.dll:LGPL-2.1-or-later"
    "lzma*.dll:PublicDomain/MIT"
    "liblzma*.dll:PublicDomain/MIT"
    "dav1d*.dll:BSD-2-Clause"
    "libvpx*.dll:BSD-3-Clause"
    "opus*.dll:BSD-3-Clause"
    "libopus*.dll:BSD-3-Clause"
    "ogg*.dll:BSD-3-Clause"
    "libogg*.dll:BSD-3-Clause"
    "vorbis*.dll:BSD-3-Clause"
    "libvorbis*.dll:BSD-3-Clause"
    "openh264*.dll:BSD-2-Clause"
    "libwinpthread*.dll:MIT"
    "libgcc_s_*.dll:GPL-3.0-with-GCC-exception"
    "libstdc++*.dll:GPL-3.0-with-GCC-exception"
)
if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
    foreach(_spec IN LISTS _AUX_PATTERNS)
        string(REPLACE ":" ";" _parts "${_spec}")
        list(GET _parts 0 _pat)
        list(GET _parts 1 _lic)
        file(GLOB _aux_files "${FFMPEG_BIN_DIR}/${_pat}")
        foreach(_f IN LISTS _aux_files)
            get_filename_component(_fname "${_f}" NAME)
            string(TOLOWER "${_fname}" _fname_lower)
            if(_fname_lower MATCHES "${_GPL_BLACKLIST_REGEX}")
                message(FATAL_ERROR "[CopyFfmpegDlls] GPL/non-free aux DLL blocked: ${_fname}")
            endif()
            string(REGEX MATCH "[0-9]+(\\.[0-9]+)*" _ver "${_fname}")
            if(_ver STREQUAL "")
                set(_ver "unknown")
            endif()
            file(COPY "${_f}" DESTINATION "${OUTPUT_DIR}")
            list(APPEND _MANIFEST_ENTRIES
                "    {\"file\": \"${_fname}\", \"component\": \"aux\", \"version\": \"${_ver}\", \"license\": \"${_lic}\", \"status\": \"copied\"}")
        endforeach()
    endforeach()
endif()

# 4. 写 ffmpeg_dll_manifest.json
string(JOIN ",\n" _MANIFEST_BODY ${_MANIFEST_ENTRIES})
file(WRITE "${OUTPUT_DIR}/ffmpeg_dll_manifest.json"
    "{\n  \"strict_mode\": ${PS2X_STRICT_DLL_COPY},\n  \"entries\": [\n${_MANIFEST_BODY}\n  ]\n}\n")

# 5. 核心缺失处理：默认 WARNING 降级不崩；STRICT=ON 时 FATAL_ERROR
if(_MISSING_CORE)
    string(JOIN ", " _MISSING_STR ${_MISSING_CORE})
    if(PS2X_STRICT_DLL_COPY)
        message(FATAL_ERROR "[CopyFfmpegDlls] Missing required core FFmpeg DLL(s): ${_MISSING_STR}")
    else()
        message(WARNING "[CopyFfmpegDlls] Missing core FFmpeg DLL(s): ${_MISSING_STR}. Runtime will degrade to hand-written/CPU fallback paths.")
    endif()
endif()