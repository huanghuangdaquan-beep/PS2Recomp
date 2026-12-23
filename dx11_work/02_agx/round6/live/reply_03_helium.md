生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 读取您项目中的构建文件以检查编译配置
模型输出:
## 结论与方案裁决

- **方案 A（切 Ninja 生成器）：可行且最推荐。** CMake 官方仅对 Ninja / Makefile 生成器落实 `CMAKE_<LANG>_COMPILER_LAUNCHER`；本机 Ninja 已在 PATH，独立建 `dx11_work/ninja_build` 目录即可零入侵启用 `sccache cl.exe`，不影响现有 `baseline_build`（VS 工程）。
- **方案 B（保留 VS 生成器 + target 级 `COMPILE_LAUNCHER`）：不通。** `<LANG>_COMPILER_LAUNCHER`、目录级 `CMAKE_<LANG>_COMPILER_LAUNCHER` 及 `RULE_LAUNCH_COMPILE` 在 Visual Studio（含 CMake 4.x）与 Xcode 生成器下均被忽略，无原生等价属性。
- **方案 C（保留 VS 生成器 + `cl.exe` shim 脚本）：可行，作备选。** 通过 `launch-cl.cmd` 补回被 MSBuild 吃掉的 `cl.exe` token，可保留 `.sln` / 调试工程；但受 MSVC 共享 PDB 锁（`/FS`）、cmd 引号转义及 MSBuild 任务封装约束，稳定性与排查成本高于方案 A。

---

## ① 三方案取舍与完整片段

### 方案 A：切 Ninja 生成器（推荐）

**改动面**：不改 VS 工程，新建独立目录 `dx11_work/ninja_build`。只需微调 `ps2xRuntime/CMakeLists.txt` 的 launcher 位置（确保 `raylib` 等 C 子目标同样挂上 `CMAKE_C_COMPILER_LAUNCHER`）与 `ReleaseMode.cmake`（修正 `/GL`、`/LTCG` 未受 `PS2X_ENABLE_LTO` 控制的硬编码）。

**对现有配置的影响与已知坑（逐项核对源码）**：
1. **`CMAKE_BUILD_TYPE` 触发隐藏变化**：VS 多配置生成器下 `CMAKE_BUILD_TYPE` 为空，`ps2xRuntime/CMakeLists.txt:481` 的 `if(CMAKE_BUILD_TYPE STREQUAL "Release" OR ...)` **在 VS 构建中实际未进入**。切 Ninja 单配置并传 `-DCMAKE_BUILD_TYPE=Release` 后，将**首次真正触发** `EnableFastReleaseMode`（`/O2 /Ob2 /Oi /GL /Gy /Gw /GF /Zc:inline /GS- /arch:AVX /Qspectre-` 与 `/LTCG /OPT:REF /OPT:ICF`）。首次构建需留意是否因 `/Qspectre-` 或 `/arch:AVX` 出现告警/耗时上升。
2. **并行参数**：MSBuild 的 `/m:4` 不能传给 Ninja；Ninja 侧改为 `-- -j 4`。
3. **FetchContent / ExternalProject**：`raylib`（C 源码）、`imgui`、`rlImGui` 均由 Ninja 正常构建；`ffmpeg_external` 为预编译 zip 解压（无编译步骤），`POST_BUILD` 拷贝 DLL 钩子在 Ninja 下照常执行。
4. **PCH 不可缓存**：`PS2X_ENABLE_RUNNER_PCH=ON` 生成的 `/Yc`、`/Yu`、`/Fp` 会被 sccache 标记为 Non-cacheable。迭代期建议设 `-DPS2X_ENABLE_RUNNER_PCH=OFF`。
5. **共享 PDB 锁（`/Zi` + `/FS`）**：sccache 无法缓存写出独立 `.pdb` 文件（经 `mspdbsrv.exe` 串行化）的编译。CMake 3.25+ 下用 `-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded` 切到 `/Z7`，把调试信息内嵌 `.obj`，由链接器在最终 `ps2EntryRunner.exe` 上汇总生成 PDB。
6. **回退与隔离**：使用独立目录 `dx11_work/ninja_build`，不删 `dx11_work/baseline_build`，也不删 sccache 磁盘缓存。关闭 sccache 只需传 `-DPS2X_ENABLE_SCCACHE=OFF`。

**补丁落点 1**：`ps2xRuntime/CMakeLists.txt` 第 20–33 行（替换原块，使 C/C++ launcher 无条件写入缓存变量并覆盖 FetchContent 子目标 `raylib`）。

```cmake
# 落点：ps2xRuntime/CMakeLists.txt 第 20-33 行（替换）
if(PS2X_ENABLE_SCCACHE)
    find_program(PS2X_SCCACHE_PROGRAM sccache)

    if(PS2X_SCCACHE_PROGRAM)
        # 无条件写入 CMAKE_C/CXX_COMPILER_LAUNCHER（CACHE + FORCE）：
        # 1. 在 PS2X_IS_VITA=OFF 分支下，raylib 为纯 C 源码，必须确保 C launcher 生效；
        # 2. 对 Ninja / Makefile 生成器，CMake 会把 launcher 写入 build.ninja 的 rule 中，
        #    实际执行命令变为: "<sccache>" "<cl.exe>" ...
        # 3. VS / Xcode 生成器会忽略这两个变量，需走方案 C 或切换 Ninja。
        set(CMAKE_C_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}" CACHE STRING "C compiler launcher" FORCE)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}" CACHE STRING "CXX compiler launcher" FORCE)
        message(STATUS "Using sccache: ${PS2X_SCCACHE_PROGRAM}")
    else()
        message(STATUS "sccache not found; continuing without compiler launcher")
    endif()
else()
    # 显式关闭时清空历史 CACHE，防止复用 build 目录时仍残留旧 launcher
    set(CMAKE_C_COMPILER_LAUNCHER "" CACHE STRING "C compiler launcher" FORCE)
    set(CMAKE_CXX_COMPILER_LAUNCHER "" CACHE STRING "CXX compiler launcher" FORCE)
endif()
```

**Ninja 完整 configure + build 命令（必须在 `vcvars64.bat` / VS Developer PowerShell 环境中执行）**：

```ps1
# 1. 在 PowerShell 中导入 VS 2022 x64 工具链环境（保证 cl.exe / link.exe / LIB / INCLUDE 在 PATH）
$vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmd /c "`"$vcvars`" && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") { Set-Item -Path "Env:$($matches[1])" -Value $matches[2] }
}

$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\ninja_build"

# 2. Configure（独立目录，保留 baseline_build）
#    -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded 将 /Zi 替换为 /Z7，消除 mspdbsrv 锁并恢复可缓存性
cmake -S $root -B $b -G Ninja `
    -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_C_COMPILER=cl.exe `
    -DCMAKE_CXX_COMPILER=cl.exe `
    -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded `
    -DPS2X_ENABLE_SCCACHE=ON `
    -DPS2X_ENABLE_DX11=ON `
    -DPS2X_ENABLE_OPENGL=ON `
    -DPS2X_ENABLE_RUNNER_PCH=OFF `
    -DPS2X_ENABLE_RUNNER_UNITY_BUILD=OFF `
    -DPS2X_ENABLE_LTO=OFF

# 3. 仅构建目标 exe，2C4T 机器推荐 -j 4
cmake --build $b --target ps2EntryRunner -- -j 4
```

*验证 `build.ninja` 落盘*：打开 `dx11_work/ninja_build/build.ninja`，搜索 `sccache`，应看到 `rule C_COMPILER__` / `rule CXX_COMPILER__` 的 `command = ... sccache.exe ... cl.exe ...`。

---

### 方案 B：保留 VS 生成器 + target 级 `COMPILE_LAUNCHER`（不通）

**明确裁决：方案 B 在 Visual Studio 生成器下不通。**

- `set_target_properties(ps2_runtime PROPERTIES CXX_COMPILER_LAUNCHER ...)`、`CMAKE_<LANG>_COMPILER_LAUNCHER` 与 `RULE_LAUNCH_COMPILE` 全部受同一生成器限制：**仅 Ninja / Makefile 生成器消费**，CMake 4.4.4 也没有为 MSBuild `vcxproj` 新增将 launcher 前置到 `<ClCompile>` 的属性。
- `baseline_build` 全树检索 `CLToolExe|CLToolPath|COMPILER_LAUNCHER|RULE_LAUNCH_COMPILE` 为 0 命中，正是该限制的直接证据。

---

### 方案 C：保留 VS 生成器 + `cl.exe` shim 脚本（备选）

**根因对照**：此前 MSBuild 传 `/p:CLToolExe=sccache.exe` 失败，是因为 MSBuild 把编译器可执行文件名整体替换成 `sccache.exe`，生成命令为 `sccache.exe /c /I...`，丢失了 `cl.exe` 参数，导致 sccache 报 `cannot find binary path`。

**修复原理**：把 `CLToolExe` 指向一层 `.cmd` shim，在 shim 内显式补回 `cl.exe` 并透传全部参数与退出码。

**落盘建议**：`dx11_work/03_impl/launch-cl.cmd`（新增文件，不改已有文件）：

```bat
@echo off
setlocal
rem MSBuild 传入 /p:CLToolExe=launch-cl.cmd /p:CLToolPath=<本脚本目录> 后，
rem 命令行不再包含 cl.exe，必须在此显式补回编译器 token。
set "PS2X_SCCACHE=C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe"

if not exist "%PS2X_SCCACHE%" (
    rem 兜底：若 sccache 路径变更或被移除，直接回退 cl.exe，保证构建不断
    cl.exe %*
    exit /b %ERRORLEVEL%
)

rem 通过 call 保留 sccache 退出码；工作目录与 INCLUDE/LIB 均继承自 MSBuild 进程环境
call "%PS2X_SCCACHE%" cl.exe %*
exit /b %ERRORLEVEL%
```

**落法 1（命令行即时生效，零 CMake 改动）**：

```ps1
$shimDir = "C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl"
cmake --build "C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build" `
    --config Release `
    --target ps2EntryRunner `
    -- /m:4 `
       /p:CLToolExe=launch-cl.cmd `
       /p:CLToolPath="$shimDir"
```

**落法 2（CMake 持久化，写进 vcxproj 的 `<PropertyGroup Label="Globals">`）**：

```cmake
# 落点：ps2xRuntime/CMakeLists.txt（MSVC 且 VS 生成器且 PS2X_ENABLE_SCCACHE=ON 时）
if(MSVC AND CMAKE_GENERATOR MATCHES "^Visual Studio" AND PS2X_ENABLE_SCCACHE AND PS2X_SCCACHE_PROGRAM)
    set(PS2X_CL_SHIM_DIR "${CMAKE_SOURCE_DIR}/dx11_work/03_impl" CACHE PATH "Directory containing launch-cl.cmd")
    if(EXISTS "${PS2X_CL_SHIM_DIR}/launch-cl.cmd")
        foreach(_ps2x_tgt IN ITEMS ps2_runtime ps2EntryRunner)
            if(TARGET ${_ps2x_tgt})
                # 仅当目标已创建后设置；将 MSBuild ClCompile 工具重定向至 shim
                set_target_properties(${_ps2x_tgt} PROPERTIES
                    VS_GLOBAL_CLToolExe "launch-cl.cmd"
                    VS_GLOBAL_CLToolPath "${PS2X_CL_SHIM_DIR}"
                )
            endif()
        endforeach()
    endif()
endif()
```

**方案 C 已知坑**：
- **引号/特殊字符**：MSBuild 生成的 `@rsp` 响应文件直接走 `%*` 透传通常没问题，但路径含 `&` / `(` / `)` 时 `cmd.exe` 可能提前解析。
- **PDB 锁与 PCH**：VS 默认 `/Zi`（需 `/FS`）及 `PS2X_ENABLE_RUNNER_PCH=ON` 在 shim 下同样不可缓存。
- **环境变量/cwd**：MSBuild 调 `launch-cl.cmd` 时会注入 `VC_ExecutablePath_x64`、`INCLUDE`、`LIB` 到子进程；`setlocal` 不会丢弃它们。但仍需保证 `cl.exe` 在 MSBuild 继承的 `PATH` 中（否则在 shim 里改为 `cl.exe` 绝对路径）。
- **回退**：命令行去掉 `/p:CLToolExe` `/p:CLToolPath`（或 CMake 传 `-DPS2X_ENABLE_SCCACHE=OFF`）即恢复 `cl.exe` 直连。

### 三方案排序推荐

1. **首选：方案 A（Ninja + `CMAKE_<LANG>_COMPILER_LAUNCHER`）** — 改动最小、官方一等支持、无 cmd 转义/退出码隐患、最可能一次跑通。
2. **备选：方案 C（VS + `launch-cl.cmd`）** — 仅在**必须保留 VS `.sln` 图形调试且不愿新建 `ninja_build` 目录**时使用。
3. **淘汰：方案 B（VS + `COMPILE_LAUNCHER`）** — 生成器不支持。

---

## ② 增量重编提速的配套做法（不依赖 sccache 也有效）

### 1. 只构建目标 exe 与依赖范围
`cmake --build <build_dir> --target ps2EntryRunner` 只编译 `ps2EntryRunner` 及其依赖 `ps2_runtime` / `ps2_iop` / `raylib` 中受改动的 TU，跳过 `ps2xRecomp`、`ps2xAnalyzer`、`ps2xTest`、`ps2xStudio`。修改 `ps2_runtime` 某个 `.cpp`（不改公共头文件）时，仅重编该 1 个 TU + 重打包静态库 + 重链 `ps2EntryRunner.exe`。

### 2. 源码隐藏 Bug 修复：让 `PS2X_ENABLE_LTO=OFF` 真正关闭 `/GL` 与 `/LTCG`
当前 `ps2xRuntime/cmake/ReleaseMode.cmake` 第 48 行硬编码 `/GL`、第 65 行硬编码 `/LTCG`，**即使传 `-DPS2X_ENABLE_LTO=OFF` 也只跳过了 `INTERPROCEDURAL_OPTIMIZATION_RELEASE`，并没有移除 `/GL` 和 `/LTCG`**。在 2C4T + DDR3-1333 弱机上，这会导致单 TU 改动后链接阶段仍做全量 LTCG，且 `/GL` 生成的中间字节码会降低 sccache 跨工具链兼容性。

```cmake
=== FILE: cmake/ReleaseMode.cmake ===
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
            /Gy # function-level linking
            /Gw # global data in COMDAT
            /GF # string pooling
            /Zc:inline # remove unreferenced inline
            /DNDEBUG
            /GS- # Disable Buffer Security Check (faster)
            ${_ps2x_fp_flag}
        )
        # 仅在 PS2X_ENABLE_LTO=ON 时启用 /GL，确保迭代构建 -DPS2X_ENABLE_LTO=OFF 真正生效
        if(PS2X_ENABLE_LTO)
            list(APPEND _ps2x_rel_opts /GL)
        endif()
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
            set(_ps2x_link_opts
                /OPT:REF # remove unreferenced
                /OPT:ICF # fold identical COMDAT
            )
            # 与 /GL 对称：仅在 LTO 开启时挂 /LTCG，避免无 /GL 时的冗余 LTCG 启动开销
            if(PS2X_ENABLE_LTO)
                list(APPEND _ps2x_link_opts /LTCG)
            endif()
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:${_ps2x_link_opts}>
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
```

### 3. 各现有选项在迭代构建 vs 发布基线的推荐配置

| 配置项（CMake option / 环境变量） | 默认/发布基线 | 迭代构建（配 sccache）建议 | 对 sccache 与耗时的影响 |
|---|---|---|---|
| `PS2X_ENABLE_SCCACHE` | `ON` | `ON`（异常时设 `OFF` 回退） | 控制是否挂 launcher |
| `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` | 默认（`/Zi`） | `Embedded`（`/Z7`） | 消除 `/Zi` + `mspdbsrv` 共享 PDB 导致的 Non-cacheable |
| `PS2X_ENABLE_RUNNER_PCH` | `ON` | `OFF` | sccache 不缓存 `/Yc`/`/Yu`/`/Fp`，关 PCH 才能让 runner TU 命中缓存 |
| `PS2X_ENABLE_RUNNER_UNITY_BUILD` | `ON`（批 32） | `OFF`（或将 `PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE` 降为 8） | 批 32 时 1 个 unity TU = 1 条缓存项；改 1 个源文件整批 32 个文件全 miss |
| `PS2X_ENABLE_LTO` | `ON` | `OFF`（需配合上方 `ReleaseMode.cmake` 补丁） | 去掉 `/GL` + `/LTCG`，显著缩短单 TU 重链耗时并保证标准 COFF `.obj` 缓存 |
| 并行度（Ninja `-j` / MSBuild `/m`） | `/m:4` | `-j 4`（2C4T 固定 4，不要开 `-j 8`） | 避免 12GB DDR3-1333 UMA 内存与带宽争抢 |

### 4. 日常迭代脚本草案（建议落盘路径：`dx11_work/03_impl/build_iter_ninja.ps1`）

```ps1
# 建议落盘路径：dx11_work/03_impl/build_iter_ninja.ps1（勿覆盖 03_impl 现有文件）
param(
    [switch]$Reconfigure,
    [switch]$ZeroStats,
    [string]$Dx11 = "ON",
    [string]$OpenGL = "ON",
    [string]$Sccache = "ON",
    [string]$Lto = "OFF",
    [int]$Jobs = 4
)

$ErrorActionPreference = "Stop"
$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\ninja_build"
$sccacheExe = "C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe"

# 1. 导入 VS 2022 x64 工具链环境
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    cmd /c "`"$vcvars`" && set" | ForEach-Object {
        if ($_ -match "^([^=]+)=(.*)$") { Set-Item -Path "Env:$($matches[1])" -Value $matches[2] }
    }
}

# 2. 仅首次或显式 -Reconfigure 时运行 configure
if ($Reconfigure -or -not (Test-Path "$b\build.ninja")) {
    cmake -S $root -B $b -G Ninja `
        -DCMAKE_BUILD_TYPE=Release `
        -DCMAKE_C_COMPILER=cl.exe `
        -DCMAKE_CXX_COMPILER=cl.exe `
        -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded `
        -DPS2X_ENABLE_SCCACHE=$Sccache `
        -DPS2X_ENABLE_DX11=$Dx11 `
        -DPS2X_ENABLE_OPENGL=$OpenGL `
        -DPS2X_ENABLE_RUNNER_PCH=OFF `
        -DPS2X_ENABLE_RUNNER_UNITY_BUILD=OFF `
        -DPS2X_ENABLE_LTO=$Lto
}

# 3. 可选：仅清统计计数器（不删缓存文件）
if ($ZeroStats -and (Test-Path $sccacheExe)) {
    & $sccacheExe --zero-stats
}

# 4. 增量构建目标 exe 并计时
$sw = [System.Diagnostics.Stopwatch]::StartNew()
cmake --build $b --target ps2EntryRunner -- -j $Jobs
$code = $LASTEXITCODE
$sw.Stop()

Write-Host ("BUILD EXIT={0} ELAPSED_SEC={1:N2}" -f $code, $sw.Elapsed.TotalSeconds)

# 5. 采集 sccache 统计
if (Test-Path $sccacheExe) {
    & $sccacheExe --show-stats
}
exit $code
```

---

## ③ 量化验收口径

### 1. 确认 sccache 真正被调用
执行一次 build 后运行 `sccache --show-stats`，以下字段**必须非零**：
- `Compile requests` > 0
- `Compile requests executed` > 0
- `Cache hits` + `Cache misses` > 0（首编全 miss；二编应有 hit）
- 若 `Non-cacheable` 占比较高，查看紧随其后的 `Non-cacheable reasons` 分类表。

### 2. 三步标准验证与计时对照（同口径：Stopwatch + exit code + 日志落盘）

| 步骤 | 操作 | 预期 `sccache --show-stats` 增量 | 基线对比参考 |
|---|---|---|---|
| **Step 0：no-op** | 无源码改动直接再跑一次 build | `requests` +0（Ninja 直接判定 up-to-date） | VS 基线 **4.08 s**（Ninja 预计显著低于 4.08 s） |
| **Step 1：冷编（miss）** | `--zero-stats` 后删除某单 TU 对应 `.obj`（或触碰 `ps2xRuntime/src/lib/gs/gs_frontend.cpp` 时间戳并加/删无副作用注释）→ build | `requests` +1，`executed` +1，`misses` +1，`hits` +0 | 记录首次 `ELAPSED_SEC`（含编译+链接） |
| **Step 2：热编（hit）** | 恢复刚才的注释（使源码内容与此前已缓存版本完全一致）→ 删除该 `.obj` 或 `touch` → build | `requests` +1，`executed` +1，`hits` +1，`misses` +0 | 对比 VS 基线 **10.29 s** 与 Step 1 冷编耗时，确认省掉编译阶段 |

### 3.
WebChannel 会话已建立并关闭 (SID=mQi_sV...RfRg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Helium
会话坐标: conversationId=c_12d10e6d53c7ce2a requestId=r_3f8ca35347665849 responseId=rc_ab389cc786b4ef49
生成遥测: 出 5.5K tok · 解码 44.6 t/s (峰值 327) · 端到端 26.1 t/s · 首字 31.6s · 总 208.4s
