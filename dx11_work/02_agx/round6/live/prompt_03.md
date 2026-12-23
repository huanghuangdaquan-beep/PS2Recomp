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


# Q3（R6-D11）重新编译慢：让 sccache 在本工程真正生效（工具链侧，纯构建项，不改运行时行为）

## 背景与实测证据（HEAD 工作树现状，逐字以贴入源码为准）

- 工程：根 `C:\Users\nb\Desktop\ps2recomp\CMakeLists.txt` → `add_subdirectory(ps2xRuntime)`；运行时静态库 `ps2_runtime` + 可执行 `ps2EntryRunner`（unity build 批大小 32、PCH 开启、Release `/GL`/LTCG）。
- 本机环境：Windows，VS 17 2022（x64），CMake 4.4.4；sccache 0.18.0 已装（`C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe`）；Ninja 可执行文件也已在 PATH（winget Ninja-build.Ninja）。
- 已核对事实（`dx11_work/03_impl/round5_sccache_report.md` §2.2、§7.2）：
  1. `ps2xRuntime/CMakeLists.txt:20-33` 已 `find_program(PS2X_SCCACHE_PROGRAM sccache)`，找到后设置 `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER` 并打印 `-- Using sccache: ...`；CMakeCache.txt 中两个 launcher 变量确有 sccache 绝对路径。
  2. **VS 2022 生成器下 launcher 没落进任何 vcxproj**：`baseline_build` 全树检索 `CLToolExe|CLToolPath|COMPILER_LAUNCHER|RULE_LAUNCH_COMPILE` 0 命中；编译仍是 cl.exe 直连。
  3. 三趟构建后 `sccache --show-stats`：Compile requests 0 / executed 0 / hits 0 / misses 0；即 sccache 一次都没被调用。
  4. 事实依据：`CMAKE_<LANG>_COMPILER_LAUNCHER` 与 `RULE_LAUNCH_COMPILE` 仅对 Makefile/Ninja 生成器生效；VS（及 Xcode）生成器忽略。
  5. 已失败路线：MSBuild `/p:CLToolExe=sccache.exe /p:CLToolPath=<dir>` 把编译器名整体替换成 sccache.exe，命令行丢失 `cl.exe` token，sccache 报 `cannot find binary path`（`round5_sccache_build_measure2_20261221_194401.log`），exit 1。
  6. 普通（未走 sccache）增量计时：restore1（1 TU 重编 + 链接）**10.29 s** exit 0；真 no-op **4.08 s** exit 0（`round5_sccache_timing2.txt`）。冷/热缓存命中率本轮无法测得，因为 launcher 未生效。
- 既有构建口径：`build_four_r5_fix.ps1` 用 `-S <root> -B baseline_build`，`cmake --build <b> --config Release --target ps2EntryRunner -- /m:4`；运行时选项还有 `PS2X_ENABLE_RUNNER_UNITY_BUILD=ON`（批 32）、`PS2X_ENABLE_RUNNER_PCH=ON`、`PS2X_ENABLE_SCCACHE=ON`、`PS2X_ENABLE_LTO=ON`（/GL + LTCG）。
- 目标硬件口径不影响本项（构建机是 i3-4170 同级 2C4T 弱机）；但所有结论必须考虑：unity 批编译、共享 PDB、/GL/LTCG 链接、PCH 这些现有配置对 sccache 可缓存性的影响。

## 要回答的问题（逐条先给结论，再给完整 CMake/脚本片段）

### ① 三方案取舍与完整片段
对本工程（MSVC、VS 生成器现状、Ninja 已在 PATH、sccache 0.18.0）给出三种让 sccache 真正挂到 cl.exe 编译命令上的方案，逐一说明：改动面、对现有 VS 工程/调试配置/Unity build/PCH/LTCG 的影响、已知坑、回退方式：
- **方案 A：切 Ninja 生成器**（新建独立 build 目录重新 configure，不改 VS 工程）。给出完整 configure 命令行（`-G Ninja -DCMAKE_BUILD_TYPE=Release` 或对应 `CMAKE_C_COMPILER`/工具链探测口径）、CMake 侧 `CMAKE_C/CXX_COMPILER_LAUNCHER` 写法、Ninja 下 `COMPILE_LAUNCHER` 如何落到 `sccache cl ...`；说明 Ninja 与现有 `/m:4`、Release 选项、raylib/FFmpeg ExternalProject/FetchContent、`/FS`、PCH、LTCG 是否有已知不兼容；给出从 VS 目录切回时的清理/隔离做法（不删缓存文件）。
- **方案 B：保留 VS 生成器，target 级显式 `COMPILE_LAUNCHER` 属性**。说明在 `ps2_runtime` / `ps2EntryRunner`（以及 INTERFACE/子目标）上 `set_target_properties(... COMPILE_LAUNCHER ...)` 与目录级 `set(CMAKE_CXX_COMPILER_LAUNCHER ...)` 在 VS 生成器下是否同样被忽略；若 VS 生成器确实不支持该属性，明确裁决"方案 B 在 VS 下不通"，不要给伪可行片段；如 CMake 4.x 有可作用于 VS 的等价手段（如 `RULE_LAUNCH_COMPILE`、自定义 toolchain），给出证据与片段。
- **方案 C：cl shim 脚本路线**（VS 生成器保留）。给出完整 shim（如 `launch-cl.cmd`：`@echo off` 内显式 `sccache cl.exe %*`，或经 `call` 保留退出码），以及在 CMake/MSBuild 层把 `CLToolExe` 指到 shim、`CLToolPath` 指到脚本目录的写法（CMake target 属性或命令行 `-p:CLToolExe=`）；指出必须补上 `cl.exe` 编译器 token（对照 §5 失败原因），shim 的工作目录、环境变量、退出码/PDB 路径处理；给出 `/p:CLToolExe=launch-cl.cmd /p:CLToolPath=<dir>` 与 CMake 持久化两种落法。
- 三方案排序推荐：在本机"改动最小 + 最可能一次跑通"的是哪条；给出选择判据（是否愿意重建缓存目录、是否需要保留 VS 调试工程）。

### ② 增量重编提速的配套做法（不依赖 sccache 也应落地）
- 只构建目标 exe：`cmake --build ... --target ps2EntryRunner` 的完整命令；说明 `ps2_runtime` 静态库改动如何只重编受影响 TU，避免全量。
- PCH：现状 `PS2X_ENABLE_RUNNER_PCH=ON` 的口径；sccache 下 MSVC 预编译头/共享 PDB（/Zi `/FS`）哪些产物不可缓存、是否需要把调试信息改成 `/Z7` 或在迭代构建关 PCH；给选项开关与默认口径。
- 并行：Ninja `-j` 与 MSBuild `/m:4` 在 2C4T 上的取值建议；Unity build 批大小 32 对 sccache 请求粒度（一个 unity TU 一个缓存项）的影响，是否需要为迭代构建关 Unity 或调小批。
- LTO/`/GL`/LTCG：对缓存命中率与链接耗时的影响；迭代构建期建议的临时关闭口径（env/CMake option），不改动发布基线。
- 给出一份"日常迭代脚本"草案（伪脚本即可，落点建议放 `dx11_work/03_impl/`，不要改 03_impl 现有文件；片段标注为建议落盘路径）：configure（Ninja 或 VS）→ build target → `sccache --show-stats` 取样 → 可选 `--zero-stats` 口径。

### ③ 量化验收口径
- 怎样确认 sccache 真的被调用：`sccache --show-stats` 的 Compile requests / executed / hits / misses / hits rate / Non-cacheable 计数应出现非零值；给出验收步骤（clean TU 触碰 → 首编 miss → 再触同文件应 hit 的预期计数变化）。
- 计时口径：no-op（0 TU）、单 TU touch 重编+链接、两趟连续同 TU 的对照；与现有 10.29s/4.08s 基线同口径记录（Stopwatch、exit code、日志路径）。
- 缓存失效键可靠性：MSVC 头文件路径、编译器版本、`/D` 宏、`/arch`、unity 批内容变化时 sccache 如何哈希；Non-cacheable 计数升高时怎么定位（宏/时间戳/绝对路径）。
- 风险与回退：`PS2X_ENABLE_SCCACHE=OFF` 即不挂 launcher；列出 sccache 缓存损坏/命中率异常时的处置（只清计数器 `--zero-stats`，不删缓存文件的口径）。

## 交付格式

- 先结论（三方案哪条可行、哪条不通），再代码；CMake 片段标注 `cmake`，脚本片段标注 `c`/`ps1`。
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；改动片段标明落点（文件、target、插入/替换位置），给完整片段不省略注释。
- 新配置项给字段定义、env/CMake option 名、默认值与读取落点；sccache 接入默认口径保持可关（`PS2X_ENABLE_SCCACHE=OFF` 即回退 cl.exe 直连）。
- 禁止游戏名/特定地址特化；所有建议围绕本仓库现有 target 结构与既有选项。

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


----- FILE: CMakeLists.txt -----
cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND DEFINED ENV{VITASDK})
    set(PS2X_VITA_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake")
    if(EXISTS "${PS2X_VITA_TOOLCHAIN_FILE}")
        set(CMAKE_TOOLCHAIN_FILE "${PS2X_VITA_TOOLCHAIN_FILE}" CACHE PATH
            "Toolchain file used for cross-compiling" FORCE)
        message(STATUS "Using VitaSDK toolchain from VITASDK: ${CMAKE_TOOLCHAIN_FILE}")
    endif()
endif()

project(PS2RetroX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PS2X_BUILD_RECOMP "Build ps2xRecomp" ON)
option(PS2X_BUILD_RUNTIME "Build ps2xRuntime" ON)
option(PS2X_BUILD_ANALYZER "Build ps2xAnalyzer" ON)
option(PS2X_BUILD_TEST "Build ps2xTest" ON)
option(PS2X_BUILD_STUDIO "Build ps2xStudio" ON)

if(ANDROID)
    message(STATUS "Android target detected, building runtime only")
    set(PS2X_BUILD_RECOMP OFF)
    set(PS2X_BUILD_ANALYZER OFF)
    set(PS2X_BUILD_TEST OFF)
    set(PS2X_BUILD_STUDIO OFF)
endif()

set(PS2X_IS_ARM_TARGET OFF)
set(PS2X_IS_AARCH64_TARGET OFF)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
    set(PS2X_IS_ARM_TARGET ON)
    set(PS2X_IS_AARCH64_TARGET ON)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm|^ARM")
    set(PS2X_IS_ARM_TARGET ON)
endif()

if((CMAKE_C_COMPILER MATCHES "arm-vita-eabi") OR
   (CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi"))
    set(PS2X_IS_ARM_TARGET ON)
endif()

if(PS2X_IS_ARM_TARGET)
    message(STATUS "ARM target detected, fetching sse2neon")

    include(FetchContent)
    FetchContent_Declare(
        sse2neon
        GIT_REPOSITORY https://github.com/DLTcollab/sse2neon.git
        GIT_TAG v1.9.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(sse2neon)

    include_directories(${sse2neon_SOURCE_DIR})
    add_compile_definitions(USE_SSE2NEON)

    if(PS2X_IS_AARCH64_TARGET AND APPLE)
        # macOS ARM64 already uses optimal defaults
        message(STATUS "macOS ARM64 - using default compiler flags")
    elseif(PS2X_IS_AARCH64_TARGET AND MSVC)
        # Windows ARM64 - MSVC already uses optimal defaults
        message(STATUS "Windows ARM64 (MSVC) - using default compiler flags")
    elseif(PS2X_IS_AARCH64_TARGET)
        # Linux ARM64 - add NEON flags
        message(STATUS "Non-Apple ARM64 - adding NEON compiler flags")
        add_compile_options(-march=armv8-a+fp+simd)

        # Try to enable crypto and CRC extensions if supported
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag("-march=armv8-a+fp+simd+crypto+crc" COMPILER_SUPPORTS_CRYPTO_CRC)
        if(COMPILER_SUPPORTS_CRYPTO_CRC)
            set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -march=armv8-a+fp+simd+crypto+crc")
            message(STATUS "Crypto and CRC extensions enabled")
        else()
            add_compile_options(-march=armv8-a+fp+simd)
        endif()
    endif()
endif()

# The runtime and recompiler use SSE4.1 intrinsics (e.g. _mm_extract_epi64).
# MSVC accepts them as is; GCC and Clang need the target enabled, or the build
# fails with "inlining failed ... target specific option mismatch".
if(NOT PS2X_IS_ARM_TARGET AND NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    add_compile_options(-msse4.1)
endif()

if(PS2X_BUILD_RECOMP)
    add_subdirectory("ps2xRecomp")
endif()

if(PS2X_BUILD_RUNTIME)
    add_subdirectory("ps2xIOP")
    add_subdirectory("ps2xRuntime")
endif()

if(PS2X_BUILD_ANALYZER)
    add_subdirectory("ps2xAnalyzer")
endif()

if(PS2X_BUILD_TEST)
    add_subdirectory("ps2xTest")
endif()

if(PS2X_BUILD_STUDIO)
    add_subdirectory("ps2xStudio")
endif()

----- END FILE -----


----- FILE: ps2xRuntime/cmake/ReleaseMode.cmake -----
include(CheckIPOSupported)

option(PS2X_ENABLE_LTO "Link Release targets with interprocedural optimization" ON)

# Fast math: OFF keeps /fp:precise so VU1/EE FP results stay bit-exact (FMA fusion can
# diverge after ~80 boots). ON switches to /fp:fast for graphics-friendly but less precise math.
# NOTE: MSVC /fp:precise already disables cross-expression FMA contraction; if the Release build
# is ever switched to clang-cl, append `-ffp-contract=off` to keep the same precision guarantee.
option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)

# CPU baseline:
#   sse2  -> 不传 /arch，保持 x64 默认 SSE2 基线（最老机器可跑，无 AVX 要求）
#   avx   -> /arch:AVX（AVX1；不含 AVX2，Sandy Bridge/AVX1 机器可跑）
#   avx2  -> /arch:AVX2（x86-64-v3，Haswell 及以后；老 CPU 会 SIGILL）
# PS2X_AVX2=ON 是历史兼容开关，等价于 PS2X_CPU_BASELINE=avx2。
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)
set(PS2X_CPU_BASELINE "avx" CACHE STRING "Release CPU baseline: sse2 | avx | avx2")
set_property(CACHE PS2X_CPU_BASELINE PROPERTY STRINGS sse2 avx avx2)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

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
            /GL # whole program opt
            /Gy # function-level linking
            /Gw # global data in COMDAT
            /GF # string pooling
            /Zc:inline # remove unreferenced inline
            /DNDEBUG
            /GS- # Disable Buffer Security Check (faster)
            ${_ps2x_fp_flag}
        )
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()
        if(MSVC)
            list(APPEND _ps2x_rel_opts /Qspectre-) # Disable Spectre mitigations (faster), cl.exe only
        endif()

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:
                    /LTCG # link-time code generation
                    /OPT:REF # remove unreferenced
                    /OPT:ICF # fold identical COMDAT
                >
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
        message(WARNING "Interprocedural optimization not supported: ${ipo_error}")
    endif()
endfunction()

----- END FILE -----


----- FILE: dx11_work/03_impl/build_four_r5_fix.ps1 -----
# round5-fix 四配置保留式增量编译（复用 baseline_build，不清缓存 / 不 --clean-first）。
# A DX11=ON/GL=OFF；B DX11=OFF/GL=ON；C ON/ON；D OFF/OFF。最终留 C 配置 ON/ON。
# 每配置输出 round5_fix_build_<name>.log，退出码+耗时写 round5_fix_timing.txt。
$ErrorActionPreference = "Continue"
$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\baseline_build"
$report = "$root\dx11_work\03_impl\round5_fix_timing.txt"

$configs = @(
    @{ Name = "A_DX11_ON_GL_OFF"; Dx = "ON";  Gl = "OFF" },
    @{ Name = "B_DX11_OFF_GL_ON"; Dx = "OFF"; Gl = "ON"  },
    @{ Name = "C_DX11_ON_GL_ON";  Dx = "ON";  Gl = "ON"  },
    @{ Name = "D_BOTH_OFF";        Dx = "OFF"; Gl = "OFF" }
)

"=== round5-fix four-config rebuild ($(Get-Date -Format s)) ===" | Out-File $report -Append -Encoding utf8

foreach ($cfg in $configs) {
    $log = "$root\dx11_work\03_impl\round5_fix_build_$($cfg.Name).log"
    "=== $($cfg.Name) DX11=$($cfg.Dx) OPENGL=$($cfg.Gl) ===" | Out-File $report -Append -Encoding utf8
    "=== $($cfg.Name) ===" | Out-File $log -Append -Encoding utf8
    $cfgArgs = @("-S", $root, "-B", $b,
                 "-DPS2X_ENABLE_DX11=$($cfg.Dx)",
                 "-DPS2X_ENABLE_OPENGL=$($cfg.Gl)")
    & cmake @cfgArgs 2>&1 | Out-File $log -Append -Encoding utf8
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & cmake --build $b --config Release --target ps2EntryRunner -- /m:4 2>&1 | Out-File $log -Append -Encoding utf8
    $code = $LASTEXITCODE
    $sw.Stop()
    "CONFIG=$($cfg.Name) EXIT=$code ELAPSED_SEC={0:N2}" -f $sw.Elapsed.TotalSeconds | Out-File $report -Append -Encoding utf8
}
"ALL_FOUR_DONE_R5_FIX" | Out-File $report -Append -Encoding utf8

----- END FILE -----

