# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q1 · FFmpeg 深化接入（IPU 软解 / MPEG 深优化 / 音频 / 录像导出 / DLL 部署与 LGPL）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准；行号以贴入文件为准）

- 构建接入：`ps2xRuntime/CMakeLists.txt` 已有 `PS2X_ENABLE_FFMPEG`（默认 OFF/ON 按平台口径）；FetchContent `System233/ffmpeg-msvc-prebuilt` tag `n7.1-241205`，`lgpl-amd64-shared`；链接 `avcodec-61/avformat-61/avutil-59/swresample/swscale`（IMPORTED STATIC 导入库 + 动态 DLL）；`ps2x_stage_ffmpeg_runtime_dlls(ps2EntryRunner)` 经 `cmake/CopyFfmpegDlls.cmake` 拷 DLL；非 Win 走 pkg-config。`PS2X_HAS_FFMPEG` 编译期宏。
- 视频现状：
  - `Kernel/Stubs/MPEG.cpp`（102KB）+ `MPEG.h`：libavcodec + swscale 解 PS2 MPEG 流（PSS demux、AddBs、GetPicture/RAW8/RAW8xy、ref buffer、PTS gap 等桩）。
  - `ps2_ipu.cpp`（41KB）+ `include/runtime/ps2_ipu.h`：手写 IPU 解码 IDEC/BDEC/VDEC/FDEC/Setiq/Setvq/Setth/Csc，IDCT、非内/内块解码、宏块输出；FIFO/异步回退语义（命令缺输入回滚重试，调用方不见半执行命令）。
  - `Kernel/Stubs/IPU.*`：`sceIpuInit/RestartDMA/StopDMA/Sync` 桩。
- 音频现状：`Kernel/Stubs/Audio.cpp`（SPU2 桩）、`ps2_audio.cpp`、`ps2_audio_stream.{h,cpp}`、`ps2_audio_vag.cpp`、`include/runtime/ps2_audio.h`：手写 SPU2/VAG/ADPCM 解码与混音。
- 目标硬件：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA ≈20.8GB/s；所有 FFmpeg 快路径默认关，保留手写软解/CPU 回退；禁止游戏名/特定地址/特定图元/纹理尺寸特化。

## 要回答的问题（逐条先结论后完整可编译补丁）

### ① IPU 软解：哪些步骤可改走 FFmpeg 快路径，与手写 A/B、统一接口、回退开关
- 对照 `ps2_ipu.h` 的命令集（IDEC/BDEC/VDEC/FDEC/Setiq/Setvq/Setth/Csc）与解码段（内/非内块、IDCT、去块/颜色转换、宏块输出），判断哪些可由 libavcodec `mpeg2video`（或独立 MPEG 解码）快路径承接，哪些必须保留手写（IPU 特殊命令/VQ/阈值/PS2 颜色空间与 FIFO 回滚语义 FFmpeg 不覆盖）。
- 统一解码接口设计：手写 IPU 与 FFmpeg 快路径同一输入/输出契约（bitstream 输入 FIFO、输出宏块/RGBA 缓冲、busy/异步语义、命令缺输入回滚重试）；FFmpeg 路径如何对接 IPU 的 FIFO 与 DMA 拉取模型。
- A/B 口径：同一片码流手写 vs FFmpeg 输出逐像素/误差对照；失败/不支持/解码错误自动回退手写；开关 `PS2X_IPU_FFMPEG_DECODE`（或等价名）默认 0。
- 补丁落点：`ps2_ipu.{h,cpp}` 或新 `ps2_ipu_ffmpeg.{h,cpp}`；完整函数体/完整替换片段；不破坏现有 `busy()/takeOutput/advance/inputAvailable` 时序口径。

### ② MPEG.cpp 深优化：零拷贝 / 像素格式转换 / 帧队列 / 环形缓冲
- 现状每帧分配与 YUV→RGBA 多余转换的定位（MPEG.cpp 内 sws 上下文、帧缓冲、GetPicture 输出路径）；给出优化：`sws_getContext` 复用（按宽高/格式缓存，不每帧重建）、`av_image_copy`/帧缓冲复用、帧队列/环形缓冲避免每帧 `av_frame_alloc/free`、避免不必要 YUV→RGBA（尽量在 YUV 域或按下游需要格式一次性转换）、PTS/ref buffer 口径不回退。
- 开关 `PS2X_MPEG_ZERO_COPY`（默认 0）；失败/格式不支持回退现有分配路径。
- 2C4T 上解码/转换耗时与内存占用口径（采样，不预设加速比）。

### ③ 音频：SPU2/VAG/ADPCM 是否可走 FFmpeg，重采样/混音
- 判断 PS2 SPU2 ADPCM/VAG 是否适合复用 FFmpeg ADPCM 解码器（格式匹配度、声道/循环/插值/变调/混响等 PS2 特有能力 FFmpeg 是否覆盖）；给出可行边界：哪些可复用、哪些必须手写；重采样可否走 swresample（采样率转换/格式/声道布局），混音是否留在手写。
- 风险：循环采样点、ADPCM 系数表、声道交织、延迟/节拍；A/B 对照口径；开关默认 0，回退手写解码。

### ④ 录像/回放/导出 mp4 与截图：libavformat/libavcodec 编码与抓屏点
- 编码路径：编码器选择（H.264 `libx264`/`avcodec` 内置或硬件不可用回退）、像素格式（NV12/YUV420P/RGBA 适配）、码率/帧率/线程数（2C4T 取值，HD4400 不做硬编）、音频轨（可选）。
- 抓屏点：DX11 / GL / CPU 三条 present 帧路径各自的取帧钩子（避免拷贝整帧、优先读已有 staging/呈现缓冲）；截图（单帧 PNG/BMP 或原始缓冲导出）与录像（容器 mkv/mp4）两条路径；编码失败/无 FFmpeg 回退到现状（不录像）。
- 开关 `PS2X_RECORD_MP4`/`PS2X_RECORD_BITRATE`/`PS2X_RECORD_THREADS`（默认 0/未设）；文件落盘路径与命名口径；编码在后台线程不阻塞 present 的边界与背压。

### ⑤ DLL 部署、LGPL 合规、CMake 默认选项与 env 开关
- `CopyFfmpegDlls.cmake` 完整性核对：是否覆盖全部运行时 DLL（avcodec/avformat/avutil/swscale/swresample 及其依赖）、缺失降级（找不到 DLL 时编译/运行如何报清晰错误，不链接崩溃）；DLL 拷贝到 exe 同目录/安装目录口径。
- LGPL 合规：动态链接（shared）口径、许可声明/版权 NOTICE 放置、禁止静态链接 GPL 组件、FFmpeg 配置开关范围（不开 GPL 专有编码器）；给 README/NOTICE 片段建议。
- CMake 默认选项与 env 开关全集：`PS2X_ENABLE_FFMPEG`、各子路径开关（IPU/MPEG/音频/录像）的字段定义、默认值、读取落点（编译期宏 vs 运行期 env）；运行期开关在无 FFmpeg 编译时安全降级。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧手写路径零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留手写/CPU 回退与能力探测。

## 现状源码 FILE 块


----- FILE: ps2xRuntime/CMakeLists.txt -----
cmake_minimum_required(VERSION 3.20)

project(PS2Runtime VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PS2X_ENABLE_RUNNER_UNITY_BUILD "Build ps2EntryRunner with CMake unity build" ON)
set(PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE 32 CACHE STRING "Unity build batch size for ps2EntryRunner")
option(PS2X_ENABLE_RUNNER_PCH "Precompile the heavy runtime headers for ps2EntryRunner" ON)
option(PS2X_ENABLE_SCCACHE "Use sccache as compiler launcher when available" ON)

option(PS2X_ENABLE_RUNTIME_LOGS "Enable PS2 runtime logs" ON)
option(PS2X_ENABLE_AGRESSIVE_LOGS "Enable very verbose/agressive PS2 runtime logs" ON)
option(PS2X_ENABLE_IOP_RPC_TRACE "Log unhandled IOP/SIF RPC trace suggestions" ON)
option(PS2X_STRICT_RETURN_DIAGNOSTICS "Route generated JR $ra returns through runtime branch diagnostics" OFF)
option(PS2X_SHOW_WINDOWS_CONSOLE "Show a console window for ps2EntryRunner on Windows release builds" ON)
option(PS2X_ENABLE_DEBUG_UI "Build the desktop runtime debug UI" ON)

if(PS2X_ENABLE_SCCACHE)
    find_program(PS2X_SCCACHE_PROGRAM sccache)

    if(PS2X_SCCACHE_PROGRAM)
        if(CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")
        endif()

        set(CMAKE_CXX_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")
        message(STATUS "Using sccache: ${PS2X_SCCACHE_PROGRAM}")
    else()
        message(STATUS "sccache not found; continuing without compiler launcher")
    endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ReleaseMode.cmake")

set(PS2X_IS_VITA OFF)

if((CMAKE_C_COMPILER MATCHES "arm-vita-eabi") OR
    (CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi"))
    set(PS2X_IS_VITA ON)
endif()

set(PS2X_IS_ANDROID OFF)

if(ANDROID)
    set(PS2X_IS_ANDROID ON)
endif()

option(PS2X_VITA_CREATE_PACKAGE "Create Vita eboot/vpk targets" ON)
set(PS2X_VITA_APP_NAME "PS2 Retro X" CACHE STRING "Display name for the Vita bubble")
set(PS2X_VITA_TITLEID "RANJ00001" CACHE STRING "9-character Vita title id")
set(PS2X_VITA_VERSION "01.00" CACHE STRING "Vita app version")
set(PS2X_DEFAULT_BOOT_ELF "" CACHE STRING "Guest ELF path passed directly to main() when argv is unavailable")

if(PS2X_IS_VITA)
    if(NOT DEFINED ENV{VITASDK})
        message(FATAL_ERROR "VITASDK is not defined. Configure inside the VitaSDK environment or pass the Vita toolchain file.")
    endif()

    set(PS2X_VITASDK "$ENV{VITASDK}")

    if(NOT EXISTS "${PS2X_VITASDK}/share/vita.cmake")
        message(FATAL_ERROR "Could not find vita.cmake under ${PS2X_VITASDK}/share.")
    endif()

    include("${PS2X_VITASDK}/share/vita.cmake" REQUIRED)
else()
    include(FetchContent)
    set(FETCHCONTENT_QUIET FALSE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)

    if(PS2X_IS_ANDROID)
        set(PLATFORM "Android" CACHE STRING "" FORCE)
    endif()

    FetchContent_Declare(
        raylib
        GIT_REPOSITORY "https://github.com/raysan5/raylib.git"
        GIT_TAG "5.5" # we will migrate to 4.2.0 later, trust me it will be better
        GIT_PROGRESS TRUE
    )
    FetchContent_MakeAvailable(raylib)

    if(PS2X_ENABLE_DEBUG_UI AND NOT PS2X_IS_ANDROID)
        FetchContent_Declare(
            imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            GIT_TAG "v1.92.7-docking"
            GIT_SHALLOW TRUE
        )
        FetchContent_GetProperties(imgui)

        if(NOT imgui_POPULATED)
            FetchContent_Populate(imgui)
        endif()

        set(PS2X_IMGUI_SOURCE_DIR "${imgui_SOURCE_DIR}")

        add_library(imgui STATIC
            "${PS2X_IMGUI_SOURCE_DIR}/imgui.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_draw.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_tables.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_widgets.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_demo.cpp"
        )
        target_include_directories(imgui PUBLIC "${PS2X_IMGUI_SOURCE_DIR}")

        FetchContent_Declare(
            rlImGui
            GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git
            GIT_TAG "Raylib_5_5"
            GIT_SHALLOW TRUE
        )
        FetchContent_GetProperties(rlImGui)

        if(NOT rlimgui_POPULATED)
            FetchContent_Populate(rlImGui)
        endif()

        set(PS2X_RLIMGUI_SOURCE_DIR "${rlimgui_SOURCE_DIR}")

        add_library(rlImGui STATIC
            "${PS2X_RLIMGUI_SOURCE_DIR}/rlImGui.cpp"
        )
        target_include_directories(rlImGui PUBLIC "${PS2X_RLIMGUI_SOURCE_DIR}")
        target_link_libraries(rlImGui PUBLIC raylib imgui)
    endif()
endif()

add_library(ps2_host_backend INTERFACE)

set(PS2X_DEFAULT_BOOT_ELF_DEFINE "")

if(PS2X_DEFAULT_BOOT_ELF)
    set(PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF}")
    string(REPLACE "\\" "\\\\" PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF_DEFINE}")
    string(REPLACE "\"" "\\\"" PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF_DEFINE}")
endif()

if(PS2X_IS_VITA)
    set(PS2X_VITA_PREFIX "${PS2X_VITASDK}/arm-vita-eabi")
    set(PS2X_VITA_EXTRA_INCLUDE_DIRS "" CACHE STRING "Extra include directories for Vita host dependencies")
    set(PS2X_VITA_LIBRARY_DIR "${PS2X_VITA_PREFIX}/lib")
    set(PS2X_VITA_REQUIRED_LIBRARY_NAMES
        raylib
        SDL2
        OpenSLES
        taihen_stub
        SceAppMgr_stub
        SceCtrl_stub
        SceGxm_stub
        SceCommonDialog_stub
        SceLibKernel_stub
        SceAudio_stub
        SceTouch_stub
        SceHid_stub
        SceMotion_stub
        SceSysmodule_stub
        SceIofilemgr_stub
        SceNetCtl_stub
        SceNet_stub
        SceDisplay_stub
        SceAppUtil_stub
        SceAudioIn_stub
        ScePower_stub
        SceProcessmgr_stub
        SceIme_stub
        libIMGEGL_stub_weak
        libgpu_es4_ext_stub_weak
        libGLESv2_stub_weak
        libGL_stub_weak
        libGLESv1_CM_stub_weak
    )

    set(PS2X_VITA_INCLUDE_DIRS
        "${PS2X_VITA_PREFIX}/include"
    )

    foreach(PS2X_VITA_OPTIONAL_INCLUDE_DIR IN ITEMS
        "${PS2X_VITA_PREFIX}/include/raylib"
        "${PS2X_VITA_PREFIX}/include/SDL2")
        if(EXISTS "${PS2X_VITA_OPTIONAL_INCLUDE_DIR}")
            list(APPEND PS2X_VITA_INCLUDE_DIRS "${PS2X_VITA_OPTIONAL_INCLUDE_DIR}")
        endif()
    endforeach()

    if(PS2X_VITA_EXTRA_INCLUDE_DIRS)
        list(APPEND PS2X_VITA_INCLUDE_DIRS ${PS2X_VITA_EXTRA_INCLUDE_DIRS})
    endif()

    if(NOT EXISTS "${PS2X_VITA_PREFIX}/include/SDL2/SDL.h")
        message(FATAL_ERROR
            "Missing SDL2 headers under ${PS2X_VITA_PREFIX}/include/SDL2. "
            "Quenom/raylib-5.5-vita requires SDL2 with PVR support installed into VitaSDK.")
    endif()

    if(NOT EXISTS "${PS2X_VITA_LIBRARY_DIR}")
        message(FATAL_ERROR "Missing Vita library directory: ${PS2X_VITA_LIBRARY_DIR}")
    endif()

    function(ps2x_find_vita_library out_var library_name)
        string(MAKE_C_IDENTIFIER "${library_name}" library_id)
        set(cache_var "PS2X_VITA_LIB_${library_id}")

        find_library(${cache_var}
            NAMES "${library_name}" "${library_name}.a" "lib${library_name}.a"
            PATHS "${PS2X_VITA_LIBRARY_DIR}"
            NO_DEFAULT_PATH
        )

        if(NOT ${cache_var})
            message(FATAL_ERROR
                "Could not find Vita library '${library_name}' under ${PS2X_VITA_LIBRARY_DIR}. "
                "Install Quenom/raylib-5.5-vita and its SDL2/PVR dependencies into VitaSDK first.")
        endif()

        set(${out_var} "${${cache_var}}" PARENT_SCOPE)
    endfunction()

    set(PS2X_VITA_RESOLVED_LIBRARIES "")

    foreach(PS2X_VITA_LIBRARY_NAME IN LISTS PS2X_VITA_REQUIRED_LIBRARY_NAMES)
        ps2x_find_vita_library(PS2X_VITA_LIBRARY_PATH "${PS2X_VITA_LIBRARY_NAME}")
        list(APPEND PS2X_VITA_RESOLVED_LIBRARIES "${PS2X_VITA_LIBRARY_PATH}")
    endforeach()

    target_compile_definitions(ps2_host_backend INTERFACE PLATFORM_VITA)
    target_include_directories(ps2_host_backend INTERFACE ${PS2X_VITA_INCLUDE_DIRS})
    target_link_libraries(ps2_host_backend INTERFACE
        ${PS2X_VITA_RESOLVED_LIBRARIES}
        m
        c
        pthread
    )
else()
    target_link_libraries(ps2_host_backend INTERFACE raylib)

    if(PS2X_IS_ANDROID)
        target_link_libraries(ps2_host_backend INTERFACE log android)
    endif()
endif()

if(PS2X_IS_ANDROID)
    set(PS2X_ENABLE_FFMPEG_DEFAULT OFF)
else()
    set(PS2X_ENABLE_FFMPEG_DEFAULT ON)
endif()

option(PS2X_ENABLE_FFMPEG "Enable FFmpeg-backed MPEG video decoding" ${PS2X_ENABLE_FFMPEG_DEFAULT})

if(NOT PS2X_ENABLE_FFMPEG)
    message(STATUS "FFmpeg disabled; MPEG video decode falls back to stub frames")
    add_library(ffmpeg INTERFACE)
elseif(WIN32)
    include(ExternalProject)

    set(FFMPEG_PREBUILT_TAG "n7.1-241205")
    set(FFMPEG_PREBUILT_URL
        "https://github.com/System233/ffmpeg-msvc-prebuilt/releases/download/${FFMPEG_PREBUILT_TAG}/ffmpeg-${FFMPEG_PREBUILT_TAG}-lgpl-amd64-shared.zip")

    set(FFMPEG_PREFIX_DIR "${CMAKE_BINARY_DIR}/ThirdParty/ffmpeg-prefix")
    set(FFMPEG_SOURCE_DIR "${FFMPEG_PREFIX_DIR}/src/ffmpeg_external")
    set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
    set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
    set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")

    ExternalProject_Add(ffmpeg_external
        URL "${FFMPEG_PREBUILT_URL}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${FFMPEG_PREFIX_DIR}"
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS
        "${FFMPEG_LIB_DIR}/avcodec.lib"
        "${FFMPEG_LIB_DIR}/avformat.lib"
        "${FFMPEG_LIB_DIR}/avutil.lib"
        "${FFMPEG_LIB_DIR}/swresample.lib"
        "${FFMPEG_LIB_DIR}/swscale.lib"
    )

    # Link against the import libraries shipped with the Windows DLLs.
    add_library(ffmpeg_avcodec STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avcodec PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avcodec.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avcodec ffmpeg_external)

    add_library(ffmpeg_avformat STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avformat PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avformat.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avformat ffmpeg_external)

    add_library(ffmpeg_avutil STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avutil PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avutil.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avutil ffmpeg_external)

    add_library(ffmpeg_swresample STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_swresample PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/swresample.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_swresample ffmpeg_external)

    add_library(ffmpeg_swscale STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_swscale PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/swscale.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_swscale ffmpeg_external)

    add_library(ffmpeg INTERFACE)
    target_link_libraries(ffmpeg INTERFACE
        ffmpeg_avcodec
        ffmpeg_avformat
        ffmpeg_avutil
        ffmpeg_swresample
        ffmpeg_swscale
        bcrypt
        secur32
        ws2_32
        user32
        advapi32
        ole32
        shell32
    )

    set(PS2X_FFMPEG_BIN_DIR "${FFMPEG_BIN_DIR}" CACHE INTERNAL "Directory containing FFmpeg runtime DLLs")
    set(PS2X_COPY_FFMPEG_DLLS_SCRIPT
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyFfmpegDlls.cmake"
        CACHE INTERNAL
        "Script used to stage FFmpeg runtime DLLs beside executables")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET GLOBAL
        libavcodec
        libavformat
        libavutil
        libswresample
        libswscale
    )

    add_library(ffmpeg INTERFACE)
    target_link_libraries(ffmpeg INTERFACE PkgConfig::FFMPEG)
endif()

function(ps2x_stage_ffmpeg_runtime_dlls target_name)
    if(NOT WIN32)
        return()
    endif()

    if(NOT PS2X_FFMPEG_BIN_DIR OR NOT PS2X_COPY_FFMPEG_DLLS_SCRIPT)
        return()
    endif()

    if(TARGET ffmpeg_external)
        add_dependencies(${target_name} ffmpeg_external)
    endif()

    add_custom_command(
        TARGET ${target_name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
        "-Dsource_dir=${PS2X_FFMPEG_BIN_DIR}"
        "-Ddest_dir=$<TARGET_FILE_DIR:${target_name}>"
        -P "${PS2X_COPY_FFMPEG_DLLS_SCRIPT}"
        VERBATIM
    )
endfunction()

add_library(ps2_runtime STATIC
    src/lib/game_overrides.cpp
    src/lib/gs/ps2_gif_arbiter.cpp
    src/lib/ps2_audio.cpp
    src/lib/ps2_audio_vag.cpp
    src/lib/ps2_audio_stream.cpp
    src/lib/gs/ps2_gs_memory.cpp
    src/lib/gs/gs_frontend.cpp
    src/lib/gs/gs_cpu_backend.cpp
    src/lib/gs/gs_cpu_opt_avx2.cpp
    src/lib/ps2_iop_host.cpp
    src/lib/ps2_memory.cpp
    src/lib/ps2_ipu.cpp
    src/lib/ps2_pad.cpp
    src/lib/ps2_rom_device.cpp
    src/lib/ps2_vfs.cpp
    src/lib/ps2_runtime.cpp
    src/lib/ps2_vif1_interpreter.cpp
    src/lib/vu/ps2_vu1_core.cpp
    src/lib/vu/ps2_vu1_upper.cpp
    src/lib/vu/ps2_vu1_lower.cpp
    src/lib/games_database.cpp
)

# R6-D8: 独立 AVX2 编译单元，仅对 gs_cpu_opt_avx2.cpp 启用 AVX2，其余 TU 维持 x86-64-v2 基线。
# 不开启全局 /arch:AVX2 或 -march=native；AVX2 内核经函数指针在探针+双开关通过后才调用。
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|i[3-6]86|x86)$")
    target_compile_definitions(ps2_runtime PRIVATE PS2X_HAS_AVX2_TU=1)
    set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION TRUE
        COMPILE_DEFINITIONS "PS2X_COMPILED_WITH_AVX2=1")
    if(MSVC)
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            COMPILE_OPTIONS "-mavx2")
    endif()
endif()

# Experimental DX11 GS raster backend. Code is compiled only on WIN32; at runtime the
# backend still defaults to GSCpuBackend unless PS2X_GS_BACKEND=dx11 (or the
# PS2X_GS_DX11 / PS2X_DX11 aliases) are set in the environment. Any device / shader /
# init failure falls back to the bundled CPU backend automatically.
option(PS2X_ENABLE_DX11 "Build the experimental DX11 GS raster backend" ON)

if(NOT WIN32)
    set(PS2X_ENABLE_DX11 OFF CACHE BOOL "DX11 backend is Windows-only" FORCE)
endif()

if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_backend.cpp
        src/lib/gs/dx11/gs_dx11_clut_state.cpp
        src/lib/gs/dx11/gs_dx11_config.cpp
        src/lib/gs/dx11/gs_dx11_device.cpp
        src/lib/gs/dx11/gs_dx11_eval.cpp
        src/lib/gs/dx11/gs_dx11_ring.cpp
        src/lib/gs/dx11/gs_dx11_shaders.cpp
        src/lib/gs/dx11/gs_dx11_vram.cpp
        src/lib/gs/dx11/gs_dx11_hwrt_resolve.cpp
        src/lib/gs/dx11/gs_dx11_batcher.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_DX11=1)
    target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler dxguid)

    set(PS2X_DX11_SHADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_v2_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_v2_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_v2_ps.hlsl
    )
    # HLSL files are staged beside the executable via a POST_BUILD hook on ps2EntryRunner
    # (added later in this file), matching GSDx11Shaders::LocateShaderDir() lookup order.
endif()

if(MSVC)
    # DX11 sources ship UTF-8 (no BOM) headers; parse them as UTF-8 on the GBK (936)
    # default code page to avoid preprocessor corruption and C4819 noise.
    target_compile_options(ps2_runtime PRIVATE /utf-8)
endif()

# Experimental OpenGL GS raster backend (round2). Default OFF; at runtime still falls back
# to GSCpuBackend unless PS2X_GS_BACKEND=gl (or PS2X_GS_GL=1). WGL context + own HGLRC on
# WIN32; non-WIN32 context stubs report unavailable and delegate to CPU.
option(PS2X_ENABLE_OPENGL "Build the experimental OpenGL GS raster backend" OFF)
if(PS2X_ENABLE_OPENGL)
    target_sources(ps2_runtime PRIVATE
        # round2 自有骨架（保留可编译；非 env=gl 选中路径）
        src/lib/gs/gl/gs_gl_backend.cpp
        src/lib/gs/gl/gs_gl_context.cpp
        # agx GL 完整后端（glhw；PS2X_GS_BACKEND=gl 选中，初始化失败粘性回退 CPU）
        src/lib/gs/glhw/gs_gl_hw_backend.cpp
        src/lib/gs/glhw/gs_gl_config.cpp
        src/lib/gs/glhw/gs_gl_device.cpp
        src/lib/gs/glhw/gs_gl_vram.cpp
        src/lib/gs/glhw/gs_gl_ring.cpp
        src/lib/gs/glhw/gs_gl_state.cpp
        src/lib/gs/glhw/gs_gl_shaders.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/gl
                ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/glhw
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_OPENGL=1)
    if(WIN32)
        target_link_libraries(ps2_runtime PRIVATE opengl32)
    endif()
endif()

if(PS2X_ENABLE_RUNTIME_LOGS)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2_RUNTIME_LOGS=1
    )
endif()

if(PS2X_ENABLE_AGRESSIVE_LOGS)
    target_compile_definitions(ps2_runtime PUBLIC
        AGRESSIVE_LOGS=1
        PS2_FUNCTION_LOG_TRACKER=1
    )
endif()

if(PS2X_ENABLE_IOP_RPC_TRACE)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_ENABLE_IOP_RPC_TRACE=1
    )
else()
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_ENABLE_IOP_RPC_TRACE=0
    )
endif()

if(PS2X_STRICT_RETURN_DIAGNOSTICS)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_STRICT_RETURN_DIAGNOSTICS=1
    )
endif()

target_compile_definitions(ps2_runtime PRIVATE
    PS2X_HAS_FFMPEG=$<BOOL:${PS2X_ENABLE_FFMPEG}>
)

file(GLOB_RECURSE KERNEL_SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/Kernel/*.cpp"
)

target_sources(ps2_runtime PRIVATE
    ${KERNEL_SRC_FILES}
)

file(GLOB RUNNER_SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/runner/*.cpp"
)

set(RUNNER_MAIN_CPP "${CMAKE_CURRENT_SOURCE_DIR}/src/runner/main.cpp")
set(ROOT_MAIN_CPP "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

if(EXISTS "${RUNNER_MAIN_CPP}")
    list(APPEND RUNNER_SRC_FILES "${RUNNER_MAIN_CPP}")
elseif(EXISTS "${ROOT_MAIN_CPP}")
    list(APPEND RUNNER_SRC_FILES "${ROOT_MAIN_CPP}")
endif()

if(PS2X_IS_ANDROID)
    add_library(ps2EntryRunner SHARED
        ${RUNNER_SRC_FILES}
    )

    target_link_options(ps2EntryRunner PRIVATE "-Wl,--undefined=ANativeActivity_onCreate")
else()
    add_executable(ps2EntryRunner
        ${RUNNER_SRC_FILES}
    )
endif()

if(PS2X_ENABLE_RUNNER_UNITY_BUILD)
    set_target_properties(ps2EntryRunner PROPERTIES
        UNITY_BUILD ON
        UNITY_BUILD_BATCH_SIZE "${PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE}"
    )
endif()

if(PS2X_ENABLE_RUNNER_PCH)
    set(PS2X_RUNNER_PCH_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_runtime_macros.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_runtime.h"
    )

    foreach(PS2X_RUNNER_GENERATED_HEADER IN ITEMS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_recompiled_functions.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_recompiled_stubs.h")
        if(EXISTS "${PS2X_RUNNER_GENERATED_HEADER}")
            list(APPEND PS2X_RUNNER_PCH_HEADERS "${PS2X_RUNNER_GENERATED_HEADER}")
        endif()
    endforeach()

    list(APPEND PS2X_RUNNER_PCH_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_syscalls.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_stubs.h"
    )

    target_precompile_headers(ps2EntryRunner PRIVATE ${PS2X_RUNNER_PCH_HEADERS})
endif()

if(PS2X_DEFAULT_BOOT_ELF_DEFINE)
    target_compile_definitions(ps2EntryRunner PRIVATE
        PS2X_DEFAULT_BOOT_ELF="${PS2X_DEFAULT_BOOT_ELF_DEFINE}"
    )
endif()

if(MSVC)
    target_compile_options(ps2EntryRunner PRIVATE /FS)
endif()

target_include_directories(ps2_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/Kernel
)

target_link_libraries(ps2_runtime PUBLIC ps2_host_backend ffmpeg ps2_iop)
target_link_libraries(ps2EntryRunner
    PRIVATE
    ps2_runtime
)

if(PS2X_ENABLE_DEBUG_UI AND NOT PS2X_IS_VITA AND NOT PS2X_IS_ANDROID)
    target_sources(ps2EntryRunner PRIVATE
        src/lib/ps2_debug_panel.cpp
    )
    target_link_libraries(ps2EntryRunner PRIVATE rlImGui imgui)
    target_compile_definitions(ps2EntryRunner PRIVATE PS2X_ENABLE_DEBUG_UI=1)
endif()

ps2x_stage_ffmpeg_runtime_dlls(ps2EntryRunner)

if(WIN32 AND PS2X_ENABLE_DX11)
    add_custom_command(TARGET ps2EntryRunner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ps2EntryRunner>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PS2X_DX11_SHADERS} "$<TARGET_FILE_DIR:ps2EntryRunner>/shaders"
        VERBATIM)
endif()

if(PS2X_IS_VITA)
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d PARENTAL_LEVEL=1") 
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

    if(PS2X_VITA_CREATE_PACKAGE)
        set(PS2X_VITA_VPK_FILES "")

        foreach(PS2X_VITA_MODULE IN ITEMS
            libgpu_es4_ext.suprx
            libIMGEGL.suprx
            libGLESv2.suprx
            libpvrPSP2_WSEGL.suprx
            libGL.suprx)
            set(PS2X_VITA_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/vita/module/${PS2X_VITA_MODULE}")

            if(EXISTS "${PS2X_VITA_MODULE_PATH}")
                list(APPEND PS2X_VITA_VPK_FILES FILE "${PS2X_VITA_MODULE_PATH}" "module/${PS2X_VITA_MODULE}")
            else()
                message(WARNING
                    "Missing ${PS2X_VITA_MODULE_PATH}; the vpk will rely on ur0:data/external/ for it")
            endif()
        endforeach()

        vita_create_self(eboot.bin ps2EntryRunner UNSAFE)
        vita_create_vpk(ps2EntryRunner.vpk ${PS2X_VITA_TITLEID} eboot.bin
            VERSION ${PS2X_VITA_VERSION}
            NAME ${PS2X_VITA_APP_NAME}
            ${PS2X_VITA_VPK_FILES}
        )
    endif()
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    EnableFastReleaseMode(ps2_runtime)
    EnableFastReleaseMode(ps2EntryRunner)

    if(WIN32 AND NOT PS2X_SHOW_WINDOWS_CONSOLE)
        if(MSVC)
            target_link_options(ps2EntryRunner PRIVATE
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/SUBSYSTEM:WINDOWS>
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/ENTRY:mainCRTStartup>
            )
        elseif(MINGW)
            target_link_options(ps2EntryRunner PRIVATE
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-mwindows>
            )
        endif()
    endif()
endif()

# Work around WinAPI vs raylib symbol clash for CloseWindow on x64
if(MSVC)
    target_link_options(ps2EntryRunner PRIVATE "/FORCE:MULTIPLE")
endif()

# Vita: Work around for GCC 10's LTO plugin
if(PS2X_IS_VITA)
    target_link_options(ps2EntryRunner PRIVATE "-Wl,--allow-multiple-definition")
    target_sources(ps2EntryRunner PRIVATE src/lib/ps2_vita_runtime.cpp)
    set_source_files_properties(src/lib/ps2_vita_runtime.cpp PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION TRUE
        COMPILE_OPTIONS "-fno-lto"
    )
endif()

if(PS2X_IS_ANDROID)
    target_sources(ps2EntryRunner PRIVATE src/lib/ps2_android_runtime.cpp)
endif()

install(TARGETS ps2_runtime ps2EntryRunner
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
)

if(WIN32 AND PS2X_ENABLE_FFMPEG)
    install(DIRECTORY "${FFMPEG_BIN_DIR}/"
        DESTINATION bin
        FILES_MATCHING
        PATTERN "*.dll"
    )
endif()

install(DIRECTORY include/
    DESTINATION include
)

----- END FILE -----


----- FILE: ps2xRuntime/cmake/CopyFfmpegDlls.cmake -----
if(NOT DEFINED source_dir OR source_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Dsource_dir=<ffmpeg bin dir>")
endif()

if(NOT DEFINED dest_dir OR dest_dir STREQUAL "")
    message(FATAL_ERROR "CopyFfmpegDlls.cmake requires -Ddest_dir=<target output dir>")
endif()

file(GLOB ffmpeg_runtime_dlls "${source_dir}/*.dll")
if(NOT ffmpeg_runtime_dlls)
    message(FATAL_ERROR "No FFmpeg runtime DLLs found in '${source_dir}'")
endif()

file(MAKE_DIRECTORY "${dest_dir}")

foreach(ffmpeg_runtime_dll IN LISTS ffmpeg_runtime_dlls)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${ffmpeg_runtime_dll}" "${dest_dir}"
        RESULT_VARIABLE copy_result
    )
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Failed to copy '${ffmpeg_runtime_dll}' to '${dest_dir}'")
    endif()
endforeach()

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/MPEG.h -----
#pragma once

#include "ps2_stubs.h"

namespace ps2_stubs
{
    void resetMpegStubState();
    void enqueueMpegDecodedFrameForTesting(uint32_t mpegAddr);
    void notifyMpegCdStreamStart(PS2Runtime *runtime = nullptr);
    void notifyMpegCdStreamDataProduced(uint32_t byteCount, bool endOfStream);
    void notifyMpegCdStreamEof(PS2Runtime *runtime = nullptr);
    void sceMpegFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegAddBs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegAddCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegAddStrCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegCreate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDemuxPss(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDemuxPssRing(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDispCenterOffX(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDispCenterOffY(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDispHeight(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegDispWidth(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegGetDecodeMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegGetPictureRAW8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegGetPictureRAW8xy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegResetDefaultPtsGap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegSetDecodeMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegSetDefaultPtsGap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceMpegSetImageBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
}

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_ipu.h -----
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

// Image Processing Unit: MPEG-1/2 intra decoding and colour conversion fed through the
// IPU FIFOs (0x10007000/0x10007010) or the toIPU/fromIPU DMA channels.
// Commands run synchronously; one that runs out of input is rolled back and retried
// when more data arrives, so callers never observe a half-executed command.
class Ps2Ipu
{
public:
    static constexpr uint32_t kRegCmd = 0x10002000u;
    static constexpr uint32_t kRegCtrl = 0x10002010u;
    static constexpr uint32_t kRegBp = 0x10002020u;
    static constexpr uint32_t kRegTop = 0x10002030u;

    Ps2Ipu();

    void reset();

    // 32-bit register access in 0x10002000-0x1000203F; the high words carry BUSY.
    uint32_t readRegister(uint32_t address) const;
    void writeRegister(uint32_t address, uint32_t value);

    // IN_FIFO write / OUT_FIFO read, one quadword each.
    void writeInputFifo(const uint8_t *quadword);
    bool readOutputFifo(uint8_t *quadword);

    // Pulls up to N quadwords from the toIPU DMA channel into a buffer, returning how many were moved.
    // The channel only advances as the FIFO drains, which is what sceIpuStopDMA/RestartDMA rely on.
    using InputSource = std::function<size_t(uint8_t *destination, size_t maxQuadwords)>;
    void setInputSource(InputSource source);
    // Called when the source may have data again (a toIPU DMA was started).
    void inputAvailable();
    // Queues bytes as if already transferred by DMA; used where no live channel exists, such as tests.
    void feedDmaInput(const uint8_t *data, size_t size);
    size_t takeOutput(uint8_t *destination, size_t maxBytes);
    // Decoded data becomes visible after a hardware-like latency; games re-arm fromIPU expecting the IPU to lag.
    size_t outputBytes() const noexcept { return std::min(m_output.size(), m_releasedBytes); }
    void advance(uint64_t eeCycles);
    // Latency before output becomes visible: games re-arm fromIPU right after starting a command and
    // expect no data yet. Keep it short; movie players busy-wait on the drain.
    static constexpr uint64_t kEeCyclesPerMacroblock = 64u;

    // A command is only finished once its output fits in the 8-quadword OUT FIFO; until fromIPU drains
    // the rest it stays BUSY, which is what callers wait on before using the decoded data.
    static constexpr size_t kOutputFifoBytes = 8u * 16u;
    bool busy() const noexcept { return m_busy || m_output.size() > kOutputFifoBytes; }

private:
    struct Snapshot
    {
        uint32_t bitPos = 0;
        std::array<int32_t, 3> dcPred{};
        int32_t quantizerScale = 0;
        size_t outputSize = 0;
    };

    struct NeedInput
    {
    };

    void runCommand();
    void executeCommand();
    Snapshot snapshot() const;
    void restore(const Snapshot &state);

    // Bitstream access over the input FIFO, refilled from pending DMA input.
    void refill();
    void discardConsumed();
    size_t liveFifoBytes() const noexcept;
    bool ensureBits(uint32_t count);
    uint32_t peekBits(uint32_t count);
    uint32_t getBits(uint32_t count);
    void skipBits(uint32_t count);

    void commandBclr();
    void commandIdec();
    void commandBdec();
    void commandVdec();
    void commandFdec();
    void commandSetiq();
    void commandSetvq();
    void commandSetth();
    void commandCsc();

    int decodeMacroblockAddressIncrement();
    bool decodeIntraBlock(int component, int16_t *block);
    bool decodeNonIntraBlock(int16_t *block);
    uint32_t decodeCodedBlockPattern();
    void inverseDct(const int16_t *coefficients, uint8_t *destination, int stride) const;
    void inverseDctSigned(const int16_t *coefficients, int16_t *destination, int stride, bool intra) const;
    void emitMacroblock(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr, bool rgb16, bool dither);

    uint32_t m_cmd = 0;
    uint32_t m_cmdData = 0;
    uint32_t m_ctrl = 0;
    bool m_busy = false;
    bool m_pending = false;
    bool m_commandError = false;
    bool m_startCodeSeen = false;

    std::vector<uint8_t> m_fifo;
    uint32_t m_bitPos = 0;
    InputSource m_inputSource;
    std::vector<uint8_t> m_dmaInput;
    size_t m_dmaCursor = 0;
    std::deque<uint8_t> m_output;
    size_t m_releasedBytes = 0;
    uint64_t m_releaseCycles = 0;

    std::array<uint8_t, 64> m_intraMatrix{};
    std::array<uint8_t, 64> m_nonIntraMatrix{};
    std::array<uint16_t, 16> m_vqClut{};
    uint32_t m_threshold0 = 0;
    uint32_t m_threshold1 = 0;
    std::array<int32_t, 3> m_dcPred{};
    int32_t m_quantizerScale = 0;
};

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_ipu.cpp -----
#include "runtime/ps2_ipu.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <iterator>

namespace
{
    enum : uint32_t
    {
        kCmdBclr = 0x0,
        kCmdIdec = 0x1,
        kCmdBdec = 0x2,
        kCmdVdec = 0x3,
        kCmdFdec = 0x4,
        kCmdSetiq = 0x5,
        kCmdSetvq = 0x6,
        kCmdCsc = 0x7,
        kCmdPack = 0x8,
        kCmdSetth = 0x9,
    };

    constexpr uint32_t kCtrlEcd = 1u << 14;
    constexpr uint32_t kCtrlScd = 1u << 15;
    constexpr uint32_t kCtrlRst = 1u << 30;
    constexpr uint32_t kCtrlBusy = 1u << 31;
    // IDP, AS, IVF, QST, MP1, PCT and the reset request are software-writable.
    // RST is a write-only strobe: libmpeg read-modify-writes CTRL, so echoing RST would reset the IPU every time.
    constexpr uint32_t kCtrlWritable = (3u << 16) | (1u << 20) | (1u << 21) | (1u << 22) | (1u << 23) | (7u << 24);
    constexpr size_t kFifoBytes = 8u * 16u;

    constexpr uint8_t kZigzag[64] = {
        0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
        12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
        58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

    constexpr uint8_t kAlternateScan[64] = {
        0, 8, 16, 24, 1, 9, 2, 10, 17, 25, 32, 40, 48, 56, 57, 49,
        41, 33, 26, 18, 3, 11, 4, 12, 19, 27, 34, 42, 50, 58, 35, 43,
        51, 59, 20, 28, 5, 13, 6, 14, 21, 29, 36, 44, 52, 60, 37, 45,
        53, 61, 22, 30, 7, 15, 23, 31, 38, 46, 54, 62, 39, 47, 55, 63};

    constexpr uint8_t kNonLinearQuantizer[32] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 22,
        24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112};

    // ISO/IEC 13818-2 tables B.12-B.15 (codes, lengths, run/level) as published in FFmpeg's mpeg12data.c.
    constexpr uint16_t kDcLumaCode[12] = {0x4, 0x0, 0x1, 0x5, 0x6, 0xe, 0x1e, 0x3e, 0x7e, 0xfe, 0x1fe, 0x1ff};
    constexpr uint8_t kDcLumaBits[12] = {3, 2, 2, 3, 3, 4, 5, 6, 7, 8, 9, 9};
    constexpr uint16_t kDcChromaCode[12] = {0x0, 0x1, 0x2, 0x6, 0xe, 0x1e, 0x3e, 0x7e, 0xfe, 0x1fe, 0x3fe, 0x3ff};
    constexpr uint8_t kDcChromaBits[12] = {2, 2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10};

    constexpr int kRunLevelCount = 111;
    constexpr uint16_t kTableZero[kRunLevelCount + 2][2] = {
        {0x3, 2}, {0x4, 4}, {0x5, 5}, {0x6, 7}, {0x26, 8}, {0x21, 8}, {0xa, 10}, {0x1d, 12},
        {0x18, 12}, {0x13, 12}, {0x10, 12}, {0x1a, 13}, {0x19, 13}, {0x18, 13}, {0x17, 13}, {0x1f, 14},
        {0x1e, 14}, {0x1d, 14}, {0x1c, 14}, {0x1b, 14}, {0x1a, 14}, {0x19, 14}, {0x18, 14}, {0x17, 14},
        {0x16, 14}, {0x15, 14}, {0x14, 14}, {0x13, 14}, {0x12, 14}, {0x11, 14}, {0x10, 14}, {0x18, 15},
        {0x17, 15}, {0x16, 15}, {0x15, 15}, {0x14, 15}, {0x13, 15}, {0x12, 15}, {0x11, 15}, {0x10, 15},
        {0x3, 3}, {0x6, 6}, {0x25, 8}, {0xc, 10}, {0x1b, 12}, {0x16, 13}, {0x15, 13}, {0x1f, 15},
        {0x1e, 15}, {0x1d, 15}, {0x1c, 15}, {0x1b, 15}, {0x1a, 15}, {0x19, 15}, {0x13, 16}, {0x12, 16},
        {0x11, 16}, {0x10, 16}, {0x5, 4}, {0x4, 7}, {0xb, 10}, {0x14, 12}, {0x14, 13}, {0x7, 5},
        {0x24, 8}, {0x1c, 12}, {0x13, 13}, {0x6, 5}, {0xf, 10}, {0x12, 12}, {0x7, 6}, {0x9, 10},
        {0x12, 13}, {0x5, 6}, {0x1e, 12}, {0x14, 16}, {0x4, 6}, {0x15, 12}, {0x7, 7}, {0x11, 12},
        {0x5, 7}, {0x11, 13}, {0x27, 8}, {0x10, 13}, {0x23, 8}, {0x1a, 16}, {0x22, 8}, {0x19, 16},
        {0x20, 8}, {0x18, 16}, {0xe, 10}, {0x17, 16}, {0xd, 10}, {0x16, 16}, {0x8, 10}, {0x15, 16},
        {0x1f, 12}, {0x1a, 12}, {0x19, 12}, {0x17, 12}, {0x16, 12}, {0x1f, 13}, {0x1e, 13}, {0x1d, 13},
        {0x1c, 13}, {0x1b, 13}, {0x1f, 16}, {0x1e, 16}, {0x1d, 16}, {0x1c, 16}, {0x1b, 16},
        {0x1, 6}, // escape
        {0x2, 2}, // end of block
    };
    constexpr uint16_t kTableOne[kRunLevelCount + 2][2] = {
        {0x02, 2}, {0x06, 3}, {0x07, 4}, {0x1c, 5}, {0x1d, 5}, {0x05, 6}, {0x04, 6}, {0x7b, 7},
        {0x7c, 7}, {0x23, 8}, {0x22, 8}, {0xfa, 8}, {0xfb, 8}, {0xfe, 8}, {0xff, 8}, {0x1f, 14},
        {0x1e, 14}, {0x1d, 14}, {0x1c, 14}, {0x1b, 14}, {0x1a, 14}, {0x19, 14}, {0x18, 14}, {0x17, 14},
        {0x16, 14}, {0x15, 14}, {0x14, 14}, {0x13, 14}, {0x12, 14}, {0x11, 14}, {0x10, 14}, {0x18, 15},
        {0x17, 15}, {0x16, 15}, {0x15, 15}, {0x14, 15}, {0x13, 15}, {0x12, 15}, {0x11, 15}, {0x10, 15},
        {0x02, 3}, {0x06, 5}, {0x79, 7}, {0x27, 8}, {0x20, 8}, {0x16, 13}, {0x15, 13}, {0x1f, 15},
        {0x1e, 15}, {0x1d, 15}, {0x1c, 15}, {0x1b, 15}, {0x1a, 15}, {0x19, 15}, {0x13, 16}, {0x12, 16},
        {0x11, 16}, {0x10, 16}, {0x05, 5}, {0x07, 7}, {0xfc, 8}, {0x0c, 10}, {0x14, 13}, {0x07, 5},
        {0x26, 8}, {0x1c, 12}, {0x13, 13}, {0x06, 6}, {0xfd, 8}, {0x12, 12}, {0x07, 6}, {0x04, 9},
        {0x12, 13}, {0x06, 7}, {0x1e, 12}, {0x14, 16}, {0x04, 7}, {0x15, 12}, {0x05, 7}, {0x11, 12},
        {0x78, 7}, {0x11, 13}, {0x7a, 7}, {0x10, 13}, {0x21, 8}, {0x1a, 16}, {0x25, 8}, {0x19, 16},
        {0x24, 8}, {0x18, 16}, {0x05, 9}, {0x17, 16}, {0x07, 9}, {0x16, 16}, {0x0d, 10}, {0x15, 16},
        {0x1f, 12}, {0x1a, 12}, {0x19, 12}, {0x17, 12}, {0x16, 12}, {0x1f, 13}, {0x1e, 13}, {0x1d, 13},
        {0x1c, 13}, {0x1b, 13}, {0x1f, 16}, {0x1e, 16}, {0x1d, 16}, {0x1c, 16}, {0x1b, 16},
        {0x01, 6}, // escape
        {0x06, 4}, // end of block
    };
    constexpr int8_t kLevel[kRunLevelCount] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32,
        33, 34, 35, 36, 37, 38, 39, 40, 1, 2, 3, 4, 5, 6, 7, 8,
        9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 1, 2, 3, 4, 5, 1,
        2, 3, 4, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 1, 2,
        1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    constexpr int8_t kRun[kRunLevelCount] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3,
        3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 7, 7, 8, 8,
        9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16,
        17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
    // macroblock_address_increment 1..33, then escape (+33) and stuffing.
    constexpr uint8_t kMbaCode[35][2] = {
        {0x1, 1}, {0x3, 3}, {0x2, 3}, {0x3, 4}, {0x2, 4}, {0x3, 5}, {0x2, 5}, {0x7, 7},
        {0x6, 7}, {0xb, 8}, {0xa, 8}, {0x9, 8}, {0x8, 8}, {0x7, 8}, {0x6, 8}, {0x17, 10},
        {0x16, 10}, {0x15, 10}, {0x14, 10}, {0x13, 10}, {0x12, 10}, {0x23, 11}, {0x22, 11}, {0x21, 11},
        {0x20, 11}, {0x1f, 11}, {0x1e, 11}, {0x1d, 11}, {0x1c, 11}, {0x1b, 11}, {0x1a, 11}, {0x19, 11},
        {0x18, 11}, {0x8, 11}, {0xf, 11}};

    // coded_block_pattern (table B.9), indexed by pattern value, as published in FFmpeg's mpeg12data.c.
    constexpr uint8_t kCbpCode[64][2] = {
        {0x1, 9}, {0xb, 5}, {0x9, 5}, {0xd, 6}, {0xd, 4}, {0x17, 7}, {0x13, 7}, {0x1f, 8},
        {0xc, 4}, {0x16, 7}, {0x12, 7}, {0x1e, 8}, {0x13, 5}, {0x1b, 8}, {0x17, 8}, {0x13, 8},
        {0xb, 4}, {0x15, 7}, {0x11, 7}, {0x1d, 8}, {0x11, 5}, {0x19, 8}, {0x15, 8}, {0x11, 8},
        {0xf, 6}, {0xf, 8}, {0xd, 8}, {0x3, 9}, {0xf, 5}, {0xb, 8}, {0x7, 8}, {0x7, 9},
        {0xa, 4}, {0x14, 7}, {0x10, 7}, {0x1c, 8}, {0xe, 6}, {0xe, 8}, {0xc, 8}, {0x2, 9},
        {0x10, 5}, {0x18, 8}, {0x14, 8}, {0x10, 8}, {0xe, 5}, {0xa, 8}, {0x6, 8}, {0x6, 9},
        {0x12, 5}, {0x1a, 8}, {0x16, 8}, {0x12, 8}, {0xd, 5}, {0x9, 8}, {0x5, 8}, {0x5, 9},
        {0xc, 5}, {0x8, 8}, {0x4, 8}, {0x4, 9}, {0x7, 3}, {0xa, 5}, {0x8, 5}, {0xc, 6}};
    // motion_code magnitudes 1..16 (table B.10); 0 is the single bit '1'. A sign bit follows non-zero codes.
    constexpr uint8_t kMotionCode[17][2] = {
        {0x1, 1}, {0x1, 2}, {0x1, 3}, {0x1, 4}, {0x3, 6}, {0x5, 7}, {0x4, 7}, {0x3, 7}, {0xb, 9},
        {0xa, 9}, {0x9, 9}, {0x11, 10}, {0x10, 10}, {0xf, 10}, {0xe, 10}, {0xd, 10}, {0xc, 10}};
    // macroblock_type flags as VDEC reports them: quant 0x10, forward 0x08, backward 0x04, pattern 0x02, intra 0x01.
    struct MacroblockTypeCode
    {
        uint8_t code;
        uint8_t length;
        uint8_t flags;
    };
    constexpr MacroblockTypeCode kMbTypeI[] = {{0x1, 1, 0x01}, {0x1, 2, 0x11}};
    constexpr MacroblockTypeCode kMbTypeP[] = {{0x1, 1, 0x0A}, {0x1, 2, 0x02}, {0x1, 3, 0x08}, {0x3, 5, 0x01},
                                               {0x2, 5, 0x1A}, {0x1, 5, 0x12}, {0x1, 6, 0x11}};
    constexpr MacroblockTypeCode kMbTypeB[] = {{0x2, 2, 0x0C}, {0x3, 2, 0x0E}, {0x2, 3, 0x04}, {0x3, 3, 0x06},
                                               {0x2, 4, 0x08}, {0x3, 4, 0x0A}, {0x3, 5, 0x01}, {0x2, 5, 0x1E},
                                               {0x3, 6, 0x1A}, {0x2, 6, 0x16}, {0x1, 6, 0x11}};
    constexpr MacroblockTypeCode kMbTypeD[] = {{0x1, 1, 0x01}};

    enum class DctKind : uint8_t
    {
        Invalid,
        RunLevel,
        Escape,
        EndOfBlock
    };

    struct DctEntry
    {
        DctKind kind = DctKind::Invalid;
        uint8_t length = 0;
        uint8_t run = 0;
        uint8_t level = 0;
    };

    struct ShortEntry
    {
        uint8_t length = 0;
        uint8_t value = 0;
    };

    struct Tables
    {
        std::vector<DctEntry> dct[2];
        std::array<ShortEntry, 1024> dcLuma{};
        std::array<ShortEntry, 1024> dcChroma{};
        std::array<ShortEntry, 2048> mba{};
        std::array<ShortEntry, 512> cbp{};
        std::array<ShortEntry, 1024> motion{};
        std::array<ShortEntry, 64> mbType[4]{};
        double cosine[8][8]{};

        Tables()
        {
            for (int table = 0; table < 2; ++table)
            {
                const auto &codes = table == 0 ? kTableZero : kTableOne;
                dct[table].assign(1u << 16, DctEntry{});
                for (int i = 0; i < kRunLevelCount + 2; ++i)
                {
                    DctEntry entry;
                    entry.length = static_cast<uint8_t>(codes[i][1]);
                    if (i < kRunLevelCount)
                    {
                        entry.kind = DctKind::RunLevel;
                        entry.run = static_cast<uint8_t>(kRun[i]);
                        entry.level = static_cast<uint8_t>(kLevel[i]);
                    }
                    else
                    {
                        entry.kind = i == kRunLevelCount ? DctKind::Escape : DctKind::EndOfBlock;
                    }
                    fill(dct[table], codes[i][0], entry.length, 16, entry);
                }
            }
            for (uint8_t size = 0; size < 12; ++size)
            {
                fill(dcLuma, kDcLumaCode[size], kDcLumaBits[size], 10, ShortEntry{kDcLumaBits[size], size});
                fill(dcChroma, kDcChromaCode[size], kDcChromaBits[size], 10, ShortEntry{kDcChromaBits[size], size});
            }
            for (uint8_t i = 0; i < 35; ++i)
            {
                fill(mba, kMbaCode[i][0], kMbaCode[i][1], 11, ShortEntry{kMbaCode[i][1], static_cast<uint8_t>(i + 1u)});
            }
            for (uint8_t i = 0; i < 64; ++i)
                fill(cbp, kCbpCode[i][0], kCbpCode[i][1], 9, ShortEntry{kCbpCode[i][1], i});
            for (uint8_t i = 1; i < 17; ++i)
                fill(motion, kMotionCode[i][0], kMotionCode[i][1], 10, ShortEntry{kMotionCode[i][1], i});
            const auto fillTypes = [this](int pictureType, const MacroblockTypeCode *codes, size_t count)
            {
                for (size_t i = 0; i < count; ++i)
                    fill(mbType[pictureType], codes[i].code, codes[i].length, 6, ShortEntry{codes[i].length, codes[i].flags});
            };
            fillTypes(0, kMbTypeI, std::size(kMbTypeI));
            fillTypes(1, kMbTypeP, std::size(kMbTypeP));
            fillTypes(2, kMbTypeB, std::size(kMbTypeB));
            fillTypes(3, kMbTypeD, std::size(kMbTypeD));
            for (int x = 0; x < 8; ++x)
            {
                for (int u = 0; u < 8; ++u)
                {
                    const double scale = u == 0 ? std::sqrt(0.5) : 1.0;
                    cosine[x][u] = scale * std::cos((2.0 * x + 1.0) * u * 3.14159265358979323846 / 16.0);
                }
            }
        }

        template <typename Table, typename Entry>
        static void fill(Table &table, uint32_t code, uint32_t length, uint32_t width, const Entry &entry)
        {
            const uint32_t shift = width - length;
            const uint32_t first = code << shift;
            for (uint32_t i = 0; i < (1u << shift); ++i)
                table[first + i] = entry;
        }
    };

    const Tables &tables()
    {
        static const Tables instance;
        return instance;
    }

    uint8_t clampByte(int value)
    {
        return static_cast<uint8_t>(std::clamp(value, 0, 255));
    }
}

Ps2Ipu::Ps2Ipu()
{
    reset();
}

void Ps2Ipu::reset()
{
    m_cmd = 0;
    m_cmdData = 0;
    m_ctrl = 0;
    m_busy = false;
    m_pending = false;
    m_commandError = false;
    m_startCodeSeen = false;
    m_fifo.clear();
    m_bitPos = 0;
    m_dmaInput.clear();
    m_dmaCursor = 0;
    m_output.clear();
    m_releasedBytes = 0;
    m_releaseCycles = 0;
    m_intraMatrix.fill(16u);
    m_nonIntraMatrix.fill(16u);
    m_vqClut.fill(0u);
    m_threshold0 = 0;
    m_threshold1 = 0;
    m_dcPred.fill(0);
    m_quantizerScale = 0;
}

uint32_t Ps2Ipu::readRegister(uint32_t address) const
{
    const uint32_t fifoQw = static_cast<uint32_t>((m_fifo.size() - std::min<size_t>(m_fifo.size(), (m_bitPos / 128u) * 16u)) / 16u);
    // OFC must count only readable data: games poll it before reading OUT_FIFO with lq.
    const uint32_t outQw = static_cast<uint32_t>(std::min<size_t>(outputBytes() / 16u, 8u));
    switch (address & ~3u)
    {
    case kRegCmd:
        return m_cmdData;
    case kRegCmd + 4u:
        return busy() ? kCtrlBusy : 0u;
    case kRegCtrl:
        return (m_ctrl & kCtrlWritable) | (m_commandError ? kCtrlEcd : 0u) | (m_startCodeSeen ? kCtrlScd : 0u) |
               (std::min(fifoQw, 8u) & 0xFu) | ((outQw & 0xFu) << 4u) | (busy() ? kCtrlBusy : 0u);
    case kRegBp:
        return (m_bitPos % 128u) | ((std::min(fifoQw, 8u) & 0xFu) << 8u);
    case kRegTop:
    {
        // BSTOP shows the next 32 bits without consuming them; reads must not disturb the stream.
        Ps2Ipu &self = const_cast<Ps2Ipu &>(*this);
        const Snapshot state = self.snapshot();
        uint32_t value = 0;
        try
        {
            value = self.peekBits(32);
        }
        catch (const NeedInput &)
        {
        }
        self.restore(state);
        return value;
    }
    case kRegTop + 4u:
        return busy() ? kCtrlBusy : 0u;
    default:
        return 0u;
    }
}

void Ps2Ipu::writeRegister(uint32_t address, uint32_t value)
{
    switch (address & ~3u)
    {
    case kRegCmd:
        m_cmd = value;
        m_busy = true;
        m_pending = true;
        runCommand();
        break;
    case kRegCtrl:
        if ((value & kCtrlRst) != 0u)
        {
            const std::array<uint8_t, 64> intra = m_intraMatrix;
            const std::array<uint8_t, 64> nonIntra = m_nonIntraMatrix;
            reset();
            // Reset clears the FIFOs and decoder state; the quantiser matrices are left as loaded.
            m_intraMatrix = intra;
            m_nonIntraMatrix = nonIntra;
        }
        m_ctrl = value & kCtrlWritable;
        break;
    default:
        break;
    }
}

void Ps2Ipu::writeInputFifo(const uint8_t *quadword)
{
    m_fifo.insert(m_fifo.end(), quadword, quadword + 16u);
    if (m_pending)
        runCommand();
}

void Ps2Ipu::advance(uint64_t eeCycles)
{
    if (m_releasedBytes >= m_output.size())
    {
        m_releaseCycles = 0;
        return;
    }
    // Output appears after a short latency and then flows freely: the lag is what games that re-arm
    // fromIPU rely on, while throttling throughput starves movie players that busy-wait on the drain.
    m_releaseCycles += eeCycles;
    if (m_releaseCycles < kEeCyclesPerMacroblock)
        return;
    m_releaseCycles = 0;
    m_releasedBytes = m_output.size();
}

bool Ps2Ipu::readOutputFifo(uint8_t *quadword)
{
    if (outputBytes() < 16u)
    {
        std::memset(quadword, 0, 16u);
        return false;
    }
    takeOutput(quadword, 16u);
    return true;
}

void Ps2Ipu::feedDmaInput(const uint8_t *data, size_t size)
{
    if (m_dmaCursor >= m_dmaInput.size())
    {
        m_dmaInput.clear();
        m_dmaCursor = 0;
    }
    m_dmaInput.insert(m_dmaInput.end(), data, data + size);
    inputAvailable();
}

void Ps2Ipu::setInputSource(InputSource source)
{
    m_inputSource = std::move(source);
}

void Ps2Ipu::inputAvailable()
{
    refill();
    if (m_pending)
        runCommand();
}

size_t Ps2Ipu::takeOutput(uint8_t *destination, size_t maxBytes)
{
    const size_t count = std::min(maxBytes, outputBytes());
    std::copy_n(m_output.begin(), count, destination);
    m_output.erase(m_output.begin(), m_output.begin() + static_cast<std::ptrdiff_t>(count));
    m_releasedBytes -= count;
    return count;
}

Ps2Ipu::Snapshot Ps2Ipu::snapshot() const
{
    return Snapshot{m_bitPos, m_dcPred, m_quantizerScale, m_output.size()};
}

void Ps2Ipu::restore(const Snapshot &state)
{
    // FIFO bytes stay: whatever was pulled from DMA meanwhile is still owed to the replay.
    m_bitPos = state.bitPos;
    m_dcPred = state.dcPred;
    m_quantizerScale = state.quantizerScale;
    m_output.resize(state.outputSize);
    m_releasedBytes = std::min(m_releasedBytes, m_output.size());
}

void Ps2Ipu::runCommand()
{
    const Snapshot state = snapshot();
    try
    {
        executeCommand();
        m_pending = false;
        m_busy = false;
        discardConsumed();
        refill();
    }
    catch (const NeedInput &)
    {
        // Keep BUSY set and replay the whole command once more input has been queued.
        restore(state);
    }
}

void Ps2Ipu::executeCommand()
{
    switch (m_cmd >> 28)
    {
    case kCmdBclr:
        commandBclr();
        break;
    case kCmdIdec:
        commandIdec();
        break;
    case kCmdBdec:
        commandBdec();
        break;
    case kCmdVdec:
        commandVdec();
        break;
    case kCmdFdec:
        commandFdec();
        break;
    case kCmdSetiq:
        commandSetiq();
        break;
    case kCmdSetvq:
        commandSetvq();
        break;
    case kCmdCsc:
        commandCsc();
        break;
    case kCmdSetth:
        commandSetth();
        break;
    default:
    {
        static bool warned[16] = {};
        const uint32_t code = m_cmd >> 28;
        if (!warned[code])
        {
            warned[code] = true;
            std::cerr << "[IPU] command 0x" << std::hex << code << std::dec << " is not emulated; completing it with ECD set" << std::endl;
        }
        m_commandError = true;
        break;
    }
    }
}

void Ps2Ipu::discardConsumed()
{
    const size_t consumed = std::min<size_t>((m_bitPos / 128u) * 16u, m_fifo.size() / 16u * 16u);
    if (consumed == 0u)
        return;
    m_fifo.erase(m_fifo.begin(), m_fifo.begin() + static_cast<std::ptrdiff_t>(consumed));
    m_bitPos -= static_cast<uint32_t>(consumed * 8u);
}

size_t Ps2Ipu::liveFifoBytes() const noexcept
{
    const size_t consumed = (m_bitPos / 128u) * 16u;
    return m_fifo.size() > consumed ? m_fifo.size() - consumed : 0u;
}

void Ps2Ipu::refill()
{
    // Like the hardware FIFO, accept input only while fewer than 8 unread quadwords are queued.
    // Consumed bytes are kept until the command completes so a rolled-back command can replay them.
    while (liveFifoBytes() < kFifoBytes && m_dmaCursor + 16u <= m_dmaInput.size())
    {
        m_fifo.insert(m_fifo.end(), m_dmaInput.begin() + static_cast<std::ptrdiff_t>(m_dmaCursor),
                      m_dmaInput.begin() + static_cast<std::ptrdiff_t>(m_dmaCursor + 16u));
        m_dmaCursor += 16u;
    }
    if (!m_inputSource || liveFifoBytes() >= kFifoBytes)
        return;
    const size_t wantQuadwords = (kFifoBytes - liveFifoBytes()) / 16u;
    uint8_t buffer[kFifoBytes];
    const size_t got = m_inputSource(buffer, wantQuadwords);
    m_fifo.insert(m_fifo.end(), buffer, buffer + got * 16u);
}

bool Ps2Ipu::ensureBits(uint32_t count)
{
    if (m_bitPos + count > m_fifo.size() * 8u)
        refill();
    return m_bitPos + count <= m_fifo.size() * 8u;
}

uint32_t Ps2Ipu::peekBits(uint32_t count)
{
    if (count == 0u)
        return 0u;
    if (!ensureBits(count))
        throw NeedInput{};
    uint64_t window = 0;
    const uint32_t firstByte = m_bitPos / 8u;
    for (uint32_t i = 0; i < 5u; ++i)
    {
        const size_t index = firstByte + i;
        window = (window << 8u) | (index < m_fifo.size() ? m_fifo[index] : 0u);
    }
    const uint32_t shift = 40u - (m_bitPos % 8u) - count;
    return static_cast<uint32_t>((window >> shift) & ((1ull << count) - 1ull));
}

uint32_t Ps2Ipu::getBits(uint32_t count)
{
    const uint32_t value = peekBits(count);
    skipBits(count);
    return value;
}

void Ps2Ipu::skipBits(uint32_t count)
{
    if (!ensureBits(count))
        throw NeedInput{};
    m_bitPos += count;
}

void Ps2Ipu::commandBclr()
{
    // BCLR empties only the FIFO; DMA data not yet transferred into it is kept.
    m_fifo.clear();
    m_bitPos = m_cmd & 0x7Fu;
    m_commandError = false;
    m_startCodeSeen = false;
}

void Ps2Ipu::commandFdec()
{
    skipBits(m_cmd & 0x3Fu);
    m_cmdData = peekBits(32);
}

void Ps2Ipu::commandSetiq()
{
    skipBits(m_cmd & 0x3Fu);
    // Matrices arrive in zigzag order like the MPEG quant_matrix syntax; keep them in raster order.
    std::array<uint8_t, 64> matrix{};
    for (int i = 0; i < 64; ++i)
        matrix[kZigzag[i]] = static_cast<uint8_t>(getBits(8));
    if ((m_cmd & (1u << 27)) != 0u)
        m_nonIntraMatrix = matrix;
    else
        m_intraMatrix = matrix;
}

void Ps2Ipu::commandSetvq()
{
    skipBits(m_cmd & 0x3Fu);
    for (auto &entry : m_vqClut)
    {
        const uint32_t high = getBits(8);
        entry = static_cast<uint16_t>((getBits(8) << 8u) | high);
    }
}

void Ps2Ipu::commandSetth()
{
    m_threshold0 = m_cmd & 0x1FFu;
    m_threshold1 = (m_cmd >> 16u) & 0x1FFu;
}

void Ps2Ipu::commandCsc()
{
    const uint32_t count = m_cmd & 0x7FFu;
    const bool rgb16 = (m_cmd & (1u << 27)) != 0u;
    const bool dither = (m_cmd & (1u << 26)) != 0u;
    for (uint32_t mb = 0; mb < count; ++mb)
    {
        // RAW8 input is byte-aligned: copy what the FIFO already holds instead of 384 getBits calls.
        uint8_t raw[384];
        size_t filled = 0;
        while (filled < sizeof(raw))
        {
            if ((m_bitPos & 7u) == 0u && m_bitPos / 8u < m_fifo.size())
            {
                const size_t available = std::min(sizeof(raw) - filled, m_fifo.size() - m_bitPos / 8u);
                std::memcpy(raw + filled, m_fifo.data() + m_bitPos / 8u, available);
                filled += available;
                m_bitPos += static_cast<uint32_t>(available * 8u);
                continue;
            }
            raw[filled++] = static_cast<uint8_t>(getBits(8));
        }
        emitMacroblock(raw, raw + 256, raw + 320, rgb16, dither);
    }
}

void Ps2Ipu::commandVdec()
{
    skipBits(m_cmd & 0x3Fu);
    const Tables &t = tables();
    const uint32_t start = m_bitPos;
    int32_t value = 0;
    bool valid = true;
    switch ((m_cmd >> 26u) & 3u)
    {
    case 0: // macroblock_address_increment; escape and stuffing come back as 0x23 and 0x22
    {
        const ShortEntry entry = t.mba[peekBits(11)];
        const bool mpeg1 = (m_ctrl & (1u << 23)) != 0u;
        valid = entry.length != 0u && (entry.value != 35u || mpeg1);
        if (valid)
        {
            skipBits(entry.length);
            value = entry.value == 34u ? 0x23 : (entry.value == 35u ? 0x22 : entry.value);
        }
        break;
    }
    case 1: // macroblock_type for the picture type in CTRL.PCT
    {
        const uint32_t pictureType = (m_ctrl >> 24u) & 7u;
        const int table = pictureType >= 1u && pictureType <= 4u ? static_cast<int>(pictureType) - 1 : 0;
        const ShortEntry entry = t.mbType[table][peekBits(6)];
        valid = entry.length != 0u;
        if (valid)
        {
            skipBits(entry.length);
            value = entry.value;
        }
        break;
    }
    case 2: // motion_code
        if (getBits(1) != 0u)
            break;
        {
            // The leading '0' was consumed above, so the next nine bits complete the 10-bit index.
            const ShortEntry entry = t.motion[peekBits(9)];
            valid = entry.length > 1u;
            if (valid)
            {
                skipBits(entry.length - 1u);
                value = getBits(1) != 0u ? -static_cast<int32_t>(entry.value) : entry.value;
            }
        }
        break;
    default: // dmvector: '0' 0, '10' +1, '11' -1
        if (getBits(1) != 0u)
            value = getBits(1) != 0u ? -1 : 1;
        break;
    }
    // DATA holds the decoded symbol in bits 0-15 and the code length in bits 16-31.
    const uint32_t length = m_bitPos - start;
    m_cmdData = valid ? ((static_cast<uint32_t>(value) & 0xFFFFu) | (length << 16u)) : 0u;
    m_commandError = !valid;
}

void Ps2Ipu::commandBdec()
{
    skipBits(m_cmd & 0x3Fu);
    m_commandError = false;
    m_startCodeSeen = false;

    const uint32_t idp = (m_ctrl >> 16u) & 3u;
    const bool intra = (m_cmd & (1u << 27)) != 0u;
    const bool dcReset = (m_cmd & (1u << 26)) != 0u;
    const bool fieldDct = (m_cmd & (1u << 25)) != 0u;
    const bool nonLinear = (m_ctrl & (1u << 22)) != 0u;
    const uint32_t code = (m_cmd >> 16u) & 0x1Fu;
    m_quantizerScale = nonLinear ? static_cast<int32_t>(kNonLinearQuantizer[code]) : static_cast<int32_t>(code << 1u);
    if (dcReset)
        m_dcPred.fill(1 << (7 + idp));

    // RAW16 macroblock: 16x16 luma, then 8x8 Cb and Cr, as signed halfwords.
    int16_t luma[256] = {};
    int16_t cb[64] = {};
    int16_t cr[64] = {};
    const uint32_t pattern = intra ? 0x3Fu : decodeCodedBlockPattern();
    for (int i = 0; i < 6; ++i)
    {
        if ((pattern & (0x20u >> i)) == 0u)
            continue;
        int16_t block[64];
        const bool ok = intra ? decodeIntraBlock(i < 4 ? 0 : i - 3, block) : decodeNonIntraBlock(block);
        if (!ok)
        {
            m_commandError = true;
            return;
        }
        int16_t *destination = i == 4 ? cb : (i == 5 ? cr : nullptr);
        int stride = 8;
        if (destination == nullptr)
        {
            const int x = (i & 1) * 8;
            destination = fieldDct ? luma + (i >> 1) * 16 + x : luma + (i >> 1) * 128 + x;
            stride = fieldDct ? 32 : 16;
        }
        inverseDctSigned(block, destination, stride, intra);
    }
    // Halfwords go out little-endian, which is the host layout on every supported target.
    for (const int16_t *plane : {static_cast<const int16_t *>(luma), static_cast<const int16_t *>(cb), static_cast<const int16_t *>(cr)})
    {
        const auto *bytes = reinterpret_cast<const uint8_t *>(plane);
        m_output.insert(m_output.end(), bytes, bytes + (plane == luma ? sizeof(luma) : sizeof(cb)));
    }

    // Zero bits after a macroblock mean the slice ended: stop on the start code (SCD) or flag garbage (ECD).
    if (peekBits(8) == 0u)
    {
        skipBits((8u - (m_bitPos % 8u)) % 8u);
        for (;;)
        {
            const uint32_t next = peekBits(24);
            if (next != 0u)
            {
                if (next == 1u)
                    m_startCodeSeen = true;
                else
                    m_commandError = true;
                break;
            }
            skipBits(8);
        }
    }
}

uint32_t Ps2Ipu::decodeCodedBlockPattern()
{
    const ShortEntry entry = tables().cbp[peekBits(9)];
    if (entry.length == 0u)
        return 0u;
    skipBits(entry.length);
    return entry.value;
}

bool Ps2Ipu::decodeNonIntraBlock(int16_t *block)
{
    const Tables &t = tables();
    std::fill(block, block + 64, int16_t{0});

    const bool mpeg1 = (m_ctrl & (1u << 23)) != 0u;
    const bool alternateScan = (m_ctrl & (1u << 20)) != 0u;
    const uint8_t *scan = alternateScan ? kAlternateScan : kZigzag;

    int32_t sum = 0;
    int index = -1;
    for (;;)
    {
        int run = 0;
        int level = 0;
        if (index < 0 && peekBits(1) != 0u)
        {
            // First coefficient of a non-intra block: '1s' is run 0, level 1 (there is no end of block yet).
            skipBits(1);
            level = getBits(1) != 0u ? -1 : 1;
        }
        else
        {
            const DctEntry entry = t.dct[0][peekBits(16)];
            switch (entry.kind)
            {
            case DctKind::EndOfBlock:
                skipBits(entry.length);
                if (!mpeg1 && (sum & 1) == 0)
                    block[63] ^= 1;
                return true;
            case DctKind::RunLevel:
                skipBits(entry.length);
                run = entry.run;
                level = getBits(1) != 0u ? -static_cast<int>(entry.level) : entry.level;
                break;
            case DctKind::Escape:
                skipBits(entry.length);
                run = static_cast<int>(getBits(6));
                if (mpeg1)
                {
                    level = static_cast<int8_t>(getBits(8));
                    if (level == 0)
                        level = static_cast<int>(getBits(8));
                    else if (level == -128)
                        level = static_cast<int>(getBits(8)) - 256;
                }
                else
                {
                    level = static_cast<int>(getBits(12));
                    if (level & 0x800)
                        level -= 0x1000;
                }
                break;
            default:
                return false;
            }
        }

        index += run + 1;
        if (index > 63)
            return false;
        const int position = scan[index];
        int32_t magnitude = ((2 * std::abs(level) + 1) * m_quantizerScale * m_nonIntraMatrix[position]) >> 5;
        if (mpeg1 && magnitude != 0 && (magnitude & 1) == 0)
            magnitude -= 1; // MPEG-1 oddification
        int32_t value = level < 0 ? -magnitude : magnitude;
        value = std::clamp(value, -2048, 2047);
        block[position] = static_cast<int16_t>(value);
        sum += value;
    }
}

int Ps2Ipu::decodeMacroblockAddressIncrement()
{
    int increment = 0;
    for (;;)
    {
        const ShortEntry entry = tables().mba[peekBits(11)];
        if (entry.length == 0u)
            return -1;
        skipBits(entry.length);
        if (entry.value == 34u) // macroblock_escape
        {
            increment += 33;
            continue;
        }
        if (entry.value == 35u) // macroblock_stuffing
            continue;
        return increment + entry.value;
    }
}

void Ps2Ipu::commandIdec()
{
    skipBits(m_cmd & 0x3Fu);
    m_commandError = false;
    m_startCodeSeen = false;

    const uint32_t idp = (m_ctrl >> 16u) & 3u;
    const bool decodeDctType = (m_cmd & (1u << 24)) != 0u;
    const bool rgb16 = (m_cmd & (1u << 27)) != 0u;
    const bool dither = (m_cmd & (1u << 26)) != 0u;
    const bool nonLinear = (m_ctrl & (1u << 22)) != 0u;
    auto scaleFor = [&](uint32_t code)
    { return nonLinear ? static_cast<int32_t>(kNonLinearQuantizer[code & 31u]) : static_cast<int32_t>((code & 31u) << 1u); };

    m_quantizerScale = scaleFor((m_cmd >> 16u) & 0x1Fu);
    m_dcPred.fill(1 << (7 + idp));

    for (;;)
    {
        // macroblock_type for I pictures: '1' intra, '01' intra with quantiser_scale_code.
        bool quant = false;
        if (getBits(1) == 0u)
        {
            if (getBits(1) == 0u)
            {
                m_commandError = true;
                return;
            }
            quant = true;
        }
        const bool fieldDct = decodeDctType && getBits(1) != 0u;
        if (quant)
            m_quantizerScale = scaleFor(getBits(5));

        int16_t blocks[6][64];
        for (int i = 0; i < 6; ++i)
        {
            if (!decodeIntraBlock(i < 4 ? 0 : i - 3, blocks[i]))
            {
                m_commandError = true;
                return;
            }
        }

        uint8_t luma[256];
        uint8_t cb[64];
        uint8_t cr[64];
        for (int i = 0; i < 4; ++i)
        {
            // Field DCT interleaves the two upper blocks' rows with the lower ones.
            const int x = (i & 1) * 8;
            uint8_t *destination = fieldDct ? luma + (i >> 1) * 16 + x : luma + (i >> 1) * 128 + x;
            inverseDct(blocks[i], destination, fieldDct ? 32 : 16);
        }
        inverseDct(blocks[4], cb, 8);
        inverseDct(blocks[5], cr, 8);
        emitMacroblock(luma, cb, cr, rgb16, dither);

        // A start code ends the picture; anything but an increment of one is a decode error.
        if (peekBits(23) == 0u)
        {
            // Leave the stream on the byte-aligned start code so FDEC 32 steps over exactly that code.
            skipBits((8u - (m_bitPos % 8u)) % 8u);
            while (peekBits(24) != 0x000001u)
                skipBits(8);
            m_startCodeSeen = true;
            return;
        }
        const int increment = decodeMacroblockAddressIncrement();
        if (increment != 1)
        {
            m_commandError = true;
            return;
        }
    }
}

bool Ps2Ipu::decodeIntraBlock(int component, int16_t *block)
{
    const Tables &t = tables();
    std::fill(block, block + 64, int16_t{0});

    const uint32_t idp = (m_ctrl >> 16u) & 3u;
    const bool mpeg1 = (m_ctrl & (1u << 23)) != 0u;
    const bool alternateScan = (m_ctrl & (1u << 20)) != 0u;
    const bool tableOne = (m_ctrl & (1u << 21)) != 0u && !mpeg1;
    const uint8_t *scan = alternateScan ? kAlternateScan : kZigzag;

    const ShortEntry dc = component == 0 ? t.dcLuma[peekBits(10)] : t.dcChroma[peekBits(10)];
    if (dc.length == 0u)
        return false;
    skipBits(dc.length);
    int32_t diff = 0;
    if (dc.value != 0u)
    {
        diff = static_cast<int32_t>(getBits(dc.value));
        if (diff < (1 << (dc.value - 1)))
            diff -= (1 << dc.value) - 1;
    }
    m_dcPred[component] += diff;
    int32_t sum = m_dcPred[component] << (3 - idp);
    block[0] = static_cast<int16_t>(sum);

    const std::vector<DctEntry> &table = t.dct[tableOne ? 1 : 0];
    int index = 0;
    for (;;)
    {
        const DctEntry entry = table[peekBits(16)];
        int run = 0;
        int level = 0;
        switch (entry.kind)
        {
        case DctKind::EndOfBlock:
            skipBits(entry.length);
            if (!mpeg1 && (sum & 1) == 0)
                block[63] ^= 1; // MPEG-2 mismatch control
            return true;
        case DctKind::RunLevel:
            skipBits(entry.length);
            run = entry.run;
            level = getBits(1) != 0u ? -static_cast<int>(entry.level) : entry.level;
            break;
        case DctKind::Escape:
            skipBits(entry.length);
            run = static_cast<int>(getBits(6));
            if (mpeg1)
            {
                level = static_cast<int8_t>(getBits(8));
                if (level == 0)
                    level = static_cast<int>(getBits(8));
                else if (level == -128)
                    level = static_cast<int>(getBits(8)) - 256;
            }
            else
            {
                level = static_cast<int>(getBits(12));
                if (level & 0x800)
                    level -= 0x1000;
            }
            break;
        default:
            return false;
        }

        index += run + 1;
        if (index > 63)
            return false;
        const int position = scan[index];
        int32_t magnitude = (std::abs(level) * m_quantizerScale * m_intraMatrix[position]) >> 4;
        if (mpeg1 && magnitude != 0 && (magnitude & 1) == 0)
            magnitude -= 1; // MPEG-1 oddification
        int32_t value = level < 0 ? -magnitude : magnitude;
        value = std::clamp(value, -2048, 2047);
        block[position] = static_cast<int16_t>(value);
        sum += value;
    }
}

static int inverseDctRows(const int16_t *coefficients, double (&rows)[8][8], int (&live)[8])
{
    // Most coded rows are all zero and contribute exactly nothing, so only the others are transformed and summed.
    const auto &c = tables().cosine;
    int count = 0;
    for (int y = 0; y < 8; ++y)
    {
        const int16_t *row = coefficients + y * 8;
        if ((row[0] | row[1] | row[2] | row[3] | row[4] | row[5] | row[6] | row[7]) == 0)
            continue;
        live[count++] = y;
        for (int x = 0; x < 8; ++x)
        {
            double value = 0.0;
            for (int u = 0; u < 8; ++u)
                value += c[x][u] * row[u];
            rows[y][x] = value;
        }
    }
    return count;
}

void Ps2Ipu::inverseDctSigned(const int16_t *coefficients, int16_t *destination, int stride, bool intra) const
{
    // Intra blocks are pixels (0..255); residuals saturate to the 9-bit range motion compensation adds.
    uint8_t pixels[64];
    if (intra)
    {
        inverseDct(coefficients, pixels, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                destination[y * stride + x] = pixels[y * 8 + x];
        return;
    }
    double rows[8][8];
    int live[8];
    const int liveRows = inverseDctRows(coefficients, rows, live);
    const auto &c = tables().cosine;
    for (int x = 0; x < 8; ++x)
        for (int y = 0; y < 8; ++y)
        {
            double value = 0.0;
            for (int i = 0; i < liveRows; ++i)
                value += c[y][live[i]] * rows[live[i]][x];
            destination[y * stride + x] = static_cast<int16_t>(std::clamp(static_cast<int>(std::floor(value / 4.0 + 0.5)), -256, 255));
        }
}


void Ps2Ipu::inverseDct(const int16_t *coefficients, uint8_t *destination, int stride) const
{
    double rows[8][8];
    int live[8];
    const int liveRows = inverseDctRows(coefficients, rows, live);
    const auto &c = tables().cosine;
    for (int x = 0; x < 8; ++x)
    {
        for (int y = 0; y < 8; ++y)
        {
            double value = 0.0;
            for (int i = 0; i < liveRows; ++i)
                value += c[y][live[i]] * rows[live[i]][x];
            destination[y * stride + x] = clampByte(static_cast<int>(std::floor(value / 4.0 + 0.5)));
        }
    }
}

void Ps2Ipu::emitMacroblock(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr, bool rgb16, bool dither)
{
    static constexpr int kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    uint8_t pixels[1024];
    uint8_t *out = pixels;
    for (int y = 0; y < 16; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            // ITU-R BT.601 studio range, in the IPU's 1/128 fixed-point coefficients.
            const int lum = 0x95 * (luma[y * 16 + x] - 16);
            const int u = cb[(y / 2) * 8 + x / 2] - 128;
            const int v = cr[(y / 2) * 8 + x / 2] - 128;
            int r = (lum + 0xCC * v) >> 7;
            int g = (lum - 0x68 * v - 0x32 * u) >> 7;
            int b = (lum + 0x102 * u) >> 7;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);

            uint8_t alpha = 0x80;
            if (static_cast<uint32_t>(r) < m_threshold0 && static_cast<uint32_t>(g) < m_threshold0 && static_cast<uint32_t>(b) < m_threshold0)
                alpha = 0;
            else if (static_cast<uint32_t>(r) < m_threshold1 && static_cast<uint32_t>(g) < m_threshold1 && static_cast<uint32_t>(b) < m_threshold1)
                alpha = 0x40;

            if (!rgb16)
            {
                *out++ = static_cast<uint8_t>(r);
                *out++ = static_cast<uint8_t>(g);
                *out++ = static_cast<uint8_t>(b);
                *out++ = alpha;
                continue;
            }
            if (dither)
            {
                const int offset = kDither[y & 3][x & 3];
                r = std::clamp(r + offset, 0, 255);
                g = std::clamp(g + offset, 0, 255);
                b = std::clamp(b + offset, 0, 255);
            }
            const uint16_t packed = static_cast<uint16_t>((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (alpha == 0x40 ? 0x8000 : 0));
            *out++ = static_cast<uint8_t>(packed & 0xFFu);
            *out++ = static_cast<uint8_t>(packed >> 8u);
        }
    }
    m_output.insert(m_output.end(), pixels, out);
}

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_audio.h -----
#ifndef PS2_AUDIO_H
#define PS2_AUDIO_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

class PS2AudioBackend
{
public:
    PS2AudioBackend();
    ~PS2AudioBackend();

    void onVagTransfer(const uint8_t *rdram, uint32_t srcAddr, uint32_t sizeBytes);
    void onVagTransferFromBuffer(const uint8_t *data, uint32_t sizeBytes, uint32_t keyAddr);
    void onSoundCommand(uint32_t sid, uint32_t rpcNum,
                        const uint8_t *sendBuf, uint32_t sendSize,
                        uint8_t *recvBuf, uint32_t recvSize);

    void play(uint32_t sampleAddr, float pitch = 1.0f, float volume = 1.0f,
              uint32_t voiceIndex = 0xFFFFFFFFu);
    void stop(uint32_t voiceId);
    void stopAll();
    void setAudioReady(bool ready) { m_audioReady = ready; }

private:
    struct DecodedSample
    {
        std::vector<int16_t> pcm;
        uint32_t sampleRate = 44100;
    };

    struct Impl;
    std::unique_ptr<Impl> m_impl;
    bool m_audioReady = false;
    uint32_t m_mostRecentSampleKey = 0;
    std::vector<DecodedSample> m_loadOrderSamples;
    std::vector<uint32_t> m_loadOrderSampleKeys;
    std::unordered_map<uint32_t, DecodedSample> m_sampleBank;
    std::mutex m_mutex;

    void playDecodedSample(uint32_t sampleKey, DecodedSample &sample, float pitch, float volume,
                          bool isBgm = false);
    void pruneFinishedSounds();
};

#endif

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/IPU.h -----
#pragma once

#include "ps2_stubs.h"

namespace ps2_stubs
{
    void sceIpuInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceIpuRestartDMA(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceIpuStopDMA(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceIpuSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
}

----- END FILE -----

