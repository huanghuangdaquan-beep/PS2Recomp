生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Setting up sccache for MSVC incremental builds
[Agent 状态] Configuring Ninja generator for compiler caching
[Agent 状态] Implementing cl.exe shim for VS generator
[Agent 状态] Validating cache performance and hit rates
[思考] 编写你的项目编译配置以便集成缓存工具
模型输出:
### 总结与失败点裁决

- **根本失败点**：CMake 的 Visual Studio（MSBuild）生成器（含 CMake 4.4.4）会忽略 `CMAKE_<LANG>_COMPILER_LAUNCHER`、target 级 `<LANG>_COMPILER_LAUNCHER` 及 `RULE_LAUNCH_COMPILE`，这些变量仅对 Ninja 与 Makefile 生成器生效。因此 `ps2xRuntime/CMakeLists.txt:20-33` 虽写入了 `CMakeCache.txt`，却未落进任何 `.vcxproj`。
- **贴入源码中同步检出的 3 个隐性阻断点**：
  1. **`ReleaseMode.cmake` 门控缺陷**：`ps2xRuntime/cmake/ReleaseMode.cmake:42-67` 在 `MSVC` 分支无条件注入 `/GL` 与 `/LTCG`，`PS2X_ENABLE_LTO=OFF` 仅跳过了末尾的 `INTERPROCEDURAL_OPTIMIZATION_RELEASE`，并未真正关闭 MSVC 的全程序优化与链接期代码生成。
  2. **`CMAKE_BUILD_TYPE` 单/多配置差异**：`ps2xRuntime/CMakeLists.txt:408` 以 `if(CMAKE_BUILD_TYPE STREQUAL "Release" ...)` 门控 `EnableFastReleaseMode`。在 VS 多配置生成器下（未显式传 `-DCMAKE_BUILD_TYPE` 时）该块不执行；切到 Ninja 单配置 `-DCMAKE_BUILD_TYPE=Release` 后会立刻生效并带入 `/GL` + `/LTCG`。
  3. **MSVC 不可缓存标志**：sccache 不支持 MSVC 预编译头（`/Yc`、`/Yu`、`/Fp`）与外部共享 PDB（`/Zi`，即使加了 `/FS`），都会被记为 `Non-cacheable` 绕过缓存。
- **三方案裁决**：
  - **方案 A（独立目录切 Ninja 生成器）**：**可行，首选（推荐 #1）**。CMake 原生生成 `sccache.exe cl.exe ...` 规则，不破坏现有 `baseline_build` VS 工程，一次跑通概率最高。
  - **方案 B（保留 VS 生成器，target 级 `COMPILE_LAUNCHER`）**：**在 VS 生成器下彻底不通（否决）**。目录级与 target 级 launcher 属性及 `RULE_LAUNCH_COMPILE` 均被 VS 生成器忽略；CMake 4.x 下唯一可持久化写入 `.vcxproj` 的等价机制是 `CMAKE_VS_GLOBALS`（`CLToolExe`/`CLToolPath`/`TrackFileAccess=false`），本质上归入方案 C。
  - **方案 C（保留 VS 生成器 + `cl` shim 包装器）**：**技术可行，次选（推荐 #2）**。通过包装器补回丢失的 `cl.exe` token 可修复 `cannot find binary path`，但必须关闭 `TrackFileAccess=false`（会弱化 MSBuild 自身的头文件增量依赖追踪），且存在批处理/响应文件维护成本。

---

## ① 三方案取舍与完整片段

### 方案 A：独立目录切 Ninja 生成器（推荐 #1）

**原理与影响**：
- 在 `VsDevCmd.bat -arch=amd64 -host_arch=amd64` 导出的 MSVC 环境下，新建平行目录（如 `dx11_work\ninja_build`）执行 `-G Ninja -DCMAKE_BUILD_TYPE=Release`，完全不动原有 `dx11_work\baseline_build`（VS `.sln`/`.vcxproj` 与调试配置零改动，也不删任何缓存）。
- **Ninja 如何落到 `sccache cl ...`**：Ninja 生成器会把 `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER` 直接拼进 `build.ninja` 的编译规则前缀（`command = sccache.exe cl.exe /nologo /TP ...`）。
- **与现有配置的兼容性**：
  - **并行**：Ninja 不吃 MSBuild `/m:4`，改用 `cmake --build <dir> -j 4`。
  - **Release 选项**：`-DCMAKE_BUILD_TYPE=Release` 会触发 `ps2xRuntime/CMakeLists.txt:408` 的 `EnableFastReleaseMode`，因此建议同步修补 `ReleaseMode.cmake` 使 `/GL`、`/LTCG` 受 `PS2X_ENABLE_LTO` 控制。
  - **raylib / imgui / rlImGui（FetchContent）**：完全兼容。首次在新目录 configure 会拉取源码，若想复用 `baseline_build\_deps` 已有源码避免重复克隆，可在 configure 时附加 `-DFETCHCONTENT_SOURCE_DIR_RAYLIB=...` 等参数。
  - **FFmpeg（ExternalProject）**：`ps2xRuntime/CMakeLists.txt:236-251` 已完整声明 5 个 `.lib` 的 `BUILD_BYPRODUCTS`，满足 Ninja 对外部产物显式声明的严格要求；新 build 目录首次构建会下载/解压一次预编译包，随后增量构建零开销。
  - **`/FS`、PCH、LTCG**：纯 `Release` 默认不带 `/Zi`，保留 `/FS` 无害；`RelWithDebInfo`/`Debug` 需切 `/Z7`（见下文 CMake 补丁）。`PS2X_ENABLE_RUNNER_PCH=ON` 下可正常编译，但 `ps2EntryRunner` 的 TU 会被 sccache 标为 `Non-cacheable`（`ps2_runtime` 未开 PCH，可全量命中缓存）。
- **回退方式**：切回 `baseline_build` 构建，或传 `-DPS2X_ENABLE_SCCACHE=OFF` 即可回退 `cl.exe` 直连。

#### 落点 1：CMake 补丁（`ps2xRuntime/CMakeLists.txt`，替换第 20–34 行）
将 `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT`（`CMP0141=NEW` → `Embedded` 即 `/Z7`） 与 sccache 配置收口，并默认保留 `PS2X_ENABLE_SCCACHE=OFF` 即直连 `cl.exe` 的回退能力：

```cmake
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
```

> 注：上述写法作用于 `ps2xRuntime` 及其 `FetchContent` 子目标（`raylib`/`imgui`/`rlImGui`）。若希望 `ps2xIOP`、`ps2xRecomp` 等兄弟目录也走 sccache，在 configure 命令行直接显式传入 `-DCMAKE_C_COMPILER_LAUNCHER=... -DCMAKE_CXX_COMPILER_LAUNCHER=...` 即可覆盖全仓，无需改根 `CMakeLists.txt`。

#### 方案 A 完整 Configure + Build 命令（PowerShell，不删任何缓存）

```ps1
# 1) 在独立 build 目录使用 Ninja 配置（先导入 VS2022 x64 编译环境）
$root    = "C:\Users\nb\Desktop\ps2recomp"
$build   = "$root\dx11_work\ninja_build"
$sccache = (Get-Command sccache.exe -ErrorAction Stop).Source

# 导入 VS2022 x64 环境变量（确保 cl.exe / link.exe / Windows SDK 在 PATH）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
cmd /c "`"$vsPath\Common7\Tools\VsDevCmd.bat`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process") }
}

# 2) Configure：独立 ninja_build 目录，不触碰 baseline_build；
#    通过显式传入 CMAKE_C/CXX_COMPILER_LAUNCHER 覆盖 ps2xIOP + ps2xRuntime 全仓
cmake -S $root -B $build -G Ninja `
    -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_C_COMPILER=cl.exe `
    -DCMAKE_CXX_COMPILER=cl.exe `
    -DCMAKE_C_COMPILER_LAUNCHER="$sccache" `
    -DCMAKE_CXX_COMPILER_LAUNCHER="$sccache" `
    -DCMAKE_POLICY_DEFAULT_CMP0141=NEW `
    -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT="Embedded" `
    -DPS2X_ENABLE_SCCACHE=ON `
    -DPS2X_ENABLE_DX11=ON `
    -DPS2X_ENABLE_OPENGL=ON `
    -DPS2X_BUILD_RECOMP=OFF `
    -DPS2X_BUILD_ANALYZER=OFF `
    -DPS2X_BUILD_TEST=OFF `
    -DPS2X_BUILD_STUDIO=OFF

# 3) 只构建目标 exe（2C4T 建议 -j 4）
cmake --build $build --target ps2EntryRunner -j 4
```

---

### 方案 B：保留 VS 生成器，target 级显式 `COMPILE_LAUNCHER`（裁决：不通）

- **明确裁决**：**在 Visual Studio 生成器下不通**，不要实施。
- **依据**：
  1. CMake 中并不存在名为 `COMPILE_LAUNCHER` 的 target 属性，合法属性名是 `C_COMPILER_LAUNCHER` 与 `CXX_COMPILER_LAUNCHER`（目录级 `CMAKE_<LANG>_COMPILER_LAUNCHER` 只是它们的初始化默认值）。
  2. 无论是目录级 `CMAKE_CXX_COMPILER_LAUNCHER`、target 级 `set_target_properties(ps2_runtime PROPERTIES CXX_COMPILER_LAUNCHER ...)`，还是目录/全局属性 `RULE_LAUNCH_COMPILE`，CMake 的 Visual Studio（MSBuild）生成器（包含 4.4.4）在生成 `.vcxproj` 时**全部忽略**，因为 MSBuild `<ClCompile>` 任务不通过命令行前缀拼装编译器，而是直接按 `CLToolPath` + `CLToolExe` 启动单个工具进程。
  3. CMake 4.x 下唯一能从 CMake 侧持久化改写 `.vcxproj` 编译入口的等价机制是 `CMAKE_VS_GLOBALS`（或 target 级 `VS_GLOBAL_*` 属性），写入 `CLToolExe`、`CLToolPath` 与 `TrackFileAccess=false`——这实质上就是**方案 C 的 CMake 持久化落法**。

---

### 方案 C：保留 VS 生成器 + `cl` shim 包装器（次选 #2）

**失败原因对照（§5）**：
此前 `/p:CLToolExe=sccache.exe /p:CLToolPath=<dir>` 失败，是因为 MSBuild 把原本的 `cl.exe <args>` 整体替换成了 `sccache.exe <args>`，参数列表里没有编译器可执行文件名，sccache 解析第 1 个参数时找不到编译器路径，报 `cannot find binary path`。

**shim 设计要点**：
- 包装器内必须**显式补上真实 `cl.exe` 的绝对路径**（不可只写裸 `cl.exe`，否则若 `CLToolPath` 在 `PATH` 前面或与同目录文件重名会触发递归死循环）。
- 工作目录由 MSBuild 保持在 `.vcxproj` 所在目录，shim 不 `cd`，从而保证相对路径、`.obj`/`.pdb` 输出路径与 `@*.rsp` 响应文件（MSBuild 用 `@` 传长命令行，sccache 原生支持 MSVC 响应文件）原样生效。
- 必须透传真实退出码（`exit /b %ERRORLEVEL%`）。
- **MSBuild 已知坑**：
  1. 必须加 `TrackFileAccess=false`：否则 MSBuild 的 `Tracker.exe`（文件访问追踪器）在拦截 `sccache` C/S 守护进程架构时会卡死或产生错误依赖记录。代价是关闭 `TrackFileAccess` 后，MSBuild 对头文件修改的增量检测会变弱（改 `.h` 时可能漏编，需手动重建受影响目标）。
  2. 部分 VS 2022 MSBuild 版本的 `CL` 任务对 `.cmd` 批处理包装器存在响应文件或进程创建兼容差异；若实测 `launch-cl.cmd` 报找不到可执行文件或参数截断，应改为同名极简 C 程序编译成 `launch-cl.exe`（通过 `CreateProcessW` 直接执行 `sccache.exe <real_cl.exe> <cmdline>`）。

#### 完整 shim 脚本（建议落盘：`dx11_work/03_impl/launch-cl.cmd`）

```bat
@echo off
setlocal

REM Kill-switch：设置环境变量 PS2X_DISABLE_SCCACHE=1 时立即直连 cl.exe
if "%PS2X_DISABLE_SCCACHE%"=="1" goto :direct_cl

REM 定位 sccache（优先环境变量，否则走 PATH）
set "SCCACHE_EXE=%PS2X_SCCACHE_EXE%"
if "%SCCACHE_EXE%"=="" (
    for /f "delims=" %%I in ('where sccache.exe 2^>nul') do (
        set "SCCACHE_EXE=%%I"
        goto :found_sccache
    )
)
:found_sccache

REM 定位真实 MSVC cl.exe（优先环境变量 PS2X_REAL_CL_EXE，否则按 VCToolsInstallDir 解析，避免递归调用自身）
set "REAL_CL=%PS2X_REAL_CL_EXE%"
if "%REAL_CL%"=="" (
    if not "%VCToolsInstallDir%"=="" (
        set "REAL_CL=%VCToolsInstallDir%bin\Hostx64\x64\cl.exe"
    )
)
if "%REAL_CL%"=="" (
    echo [launch-cl] ERROR: PS2X_REAL_CL_EXE and VCToolsInstallDir are both unset. 1>&2
    exit /b 1
)
if not exist "%REAL_CL%" (
    echo [launch-cl] ERROR: real cl.exe not found at "%REAL_CL%". 1>&2
    exit /b 1
)

if "%SCCACHE_EXE%"=="" goto :direct_cl

REM 显式补回真实 cl.exe 编译器 token，完整透传 MSBuild 参数（含 @rsp 响应文件）并保留退出码
"%SCCACHE_EXE%" "%REAL_CL%" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%

:direct_cl
if "%REAL_CL%"=="" set "REAL_CL=%VCToolsInstallDir%bin\Hostx64\x64\cl.exe"
"%REAL_CL%" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
```

#### 方案 C 落法 1：MSBuild 命令行临时注入（不改 CMakeLists.txt）

```ps1
$root = "C:\Users\nb\Desktop\ps2recomp"
$b    = "$root\dx11_work\baseline_build"
$shimDir = "$root\dx11_work\03_impl"

# 锁定真实 cl.exe 绝对路径（可通过 vswhere 自动获取，避免硬编码版本号）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcVer   = (Get-Content "$vsPath\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt").Trim()
$env:PS2X_REAL_CL_EXE = "$vsPath\VC\Tools\MSVC\$vcVer\bin\Hostx64\x64\cl.exe"

cmake --build $b --config Release --target ps2EntryRunner -- `
    /m:4 `
    /p:CLToolExe=launch-cl.cmd `
    /p:CLToolPath="$shimDir" `
    /p:TrackFileAccess=false
```

#### 方案 C 落法 2：CMake 持久化（仅当显式开启 `PS2X_ENABLE_VS_SCCACHE_SHIM=ON` 时写入 `.vcxproj`）

```cmake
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
```

---

### 三方案排序与选型判据

| 方案 | 可行性 | 改动面 | 对 VS 调试 / 依赖追踪影响 | 推荐序与适用条件 |
| :--- | :--- | :--- | :--- | :--- |
| **方案 A（独立 Ninja 目录）** | **原生可行** | 零改或微调 CMake | 原 `baseline_build` 完全保留；Ninja 依赖追踪精确无损 | **#1 首选**：允许新建平行 `ninja_build` 目录做日常迭代 |
| **方案 C（VS + `cl` shim）** | **可行有代价** | 新增 shim + MSBuild 参数 | 需 `TrackFileAccess=false`，弱化 MSBuild 改头文件增量检测 | **#2 次选**：强约束必须留在原 VS `.sln` 内编译且不愿建新目录 |
| **方案 B（VS + `COMPILE_LAUNCHER`）** | **不通** | 无效改动 | VS 生成器直接忽略 | **否决**：CMake 机制不支持 |

**本机决策判据**：i3-4170（2C4T）日常改代码追求“改动最小 + 一次跑通 + 稳定命中”，直接用 **方案 A**（新建 `dx11_work\ninja_build`，保留 `dx11_work\baseline_build` 给偶尔需要 VS IDE 图形调试的场景）。

---

## ② 增量重编提速的配套做法（不依赖 sccache 也应落地）

### 1. 只构建目标 exe，隔离 `ps2_runtime` 改动面
- **Ninja 单配置**：`cmake --build dx11_work\ninja_build --target ps2EntryRunner -j 4`
- **VS 多配置**：`cmake --build dx11_work\baseline_build --config Release --target ps2EntryRunner -- /m:4`
- 并在 configure 阶段关闭无关子工程（`-DPS2X_BUILD_RECOMP=OFF -DPS2X_BUILD_ANALYZER=OFF -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF`），缩短 CMake 生成与构建图扫描时间。
- **静态库增量机制**：`ps2_runtime` 未开 Unity Build 也未开 PCH，修改其中任意 1 个 `.cpp`（如 `gs_dx11_backend.cpp`）时，Ninja/MSBuild 只重编这 1 个 `.obj` → `lib.exe` 增量打包 `ps2_runtime.lib` → 重链 `ps2EntryRunner.exe`，不会触发 `ps2_runtime` 其余 TU 重编。

### 2. PCH 与 `/Zi` / `/FS` / `/Z7` 口径
- **不可缓存项**：
  1. `PS2X_ENABLE_RUNNER_PCH=ON` 产生的 `/Yc`、`/Yu`、`/Fp`：sccache 对 MSVC PCH 全部记为 `Non-cacheable`。
  2. `Debug` / `RelWithDebInfo` 默认的 `/Zi`（即使配 `/FS`）：依赖 `mspdbsrv.exe` 并发写共享 `.pdb`，sccache 无法缓存单个 `.obj` 产物，必须改用 `/Z7`（通过 `CMP0141=NEW` + `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded`，链接器仍会为 `ps2EntryRunner.exe` 生成完整 `.pdb`）。
- **开关建议**：
  - 发布基线保持 `PS2X_ENABLE_RUNNER_PCH=ON` 不变。
  - 日常迭代（配合 sccache）传 `-DPS2X_ENABLE_RUNNER_PCH=OFF`，让 `ps2EntryRunner` 侧 TU 也能被 sccache 缓存；若迭代只改 `ps2_runtime`（不改 `runner/`），保持 `PCH=ON` 也不影响 `ps2_runtime` 的缓存命中。

### 3. 并行度（2C4T）与 Unity Build 批大小
- **2C4T 并行度**：
  - Ninja：`-j 4`（满载 4 逻辑线程；若带 `/LTCG` 链接或同时开浏览器导致内存紧张，降为 `-j 3`）。
  - MSBuild：`/m:4`（注意不要同时在 `cl.exe` 上叠加无上限 `/MP`，否则 4×4 进程争抢 2C4T 与 12GB 内存会反向拖慢）。
- **Unity Build（批大小 32）对 sccache 的影响**：
  - `ps2EntryRunner` 开启 `UNITY_BUILD_BATCH_SIZE=32` 后，每 32 个 `.cpp` 合并为 1 个 `unity_N_cxx.cxx`，对应 **1 个 sccache 缓存项**。
  - 改动批内任意 1 个 `.cpp`，整批 32 个文件的哈希一起失效、整批重编。
  - **建议**：发布/全量基线保留 `32`；日常频繁修改 `src/runner/*.cpp` 时，迭代目录传 `-DPS2X_ENABLE_RUNNER_UNITY_BUILD=OFF`（或 `-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=4`）；若日常只改 `ps2_runtime` 内部（不改 `runner`），保持 `32` 反而能减少首次冷构建耗时。

### 4. LTO / `/GL` / `/LTCG` 门控修复（不改发布基线）
- **现状问题**：`/GL` 会把完整优化推迟到链接期 `/LTCG`，每次哪怕只改 `ps2_runtime` 里 1 行代码，链接 `ps2EntryRunner.exe` 都要对所有 `/GL` 目标文件做全程序代码生成，在 2C4T 上是增量构建最大耗时大头；且当前 `ReleaseMode.cmake` 无视 `PS2X_ENABLE_LTO=OFF` 仍强加 `/GL` 与 `/LTCG`。
- **补丁落点**：`ps2xRuntime/cmake/ReleaseMode.cmake`，替换函数 `EnableFastReleaseMode`（第 22–77 行）。默认 `PS2X_ENABLE_LTO=ON` 保持发布基线行为完全不变；日常迭代传 `-DPS2X_ENABLE_LTO=OFF` 即可同时移除 `/GL` 与 `/LTCG`，显著缩短每次增量链接时间。

```cmake
# 落点：ps2xRuntime/cmake/ReleaseMode.cmake，替换第 22–77 行完整 EnableFastReleaseMode 函数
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
        # 仅在 PS2X_ENABLE_LTO=ON 时启用 /GL，确保迭代构建传 -DPS2X_ENABLE_LTO=OFF 真正生效
        if(PS2X_ENABLE_LTO)
            list(APPEND _ps2x_rel_opts /GL) # whole program opt
        endif()
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()
        list(APPEND _ps2x_rel_opts /Qspectre-) # Disable Spectre mitigations (faster), cl.exe only

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            set(_ps2x_rel_link_opts
                /OPT:REF # remove unreferenced
                /OPT:ICF # fold identical COMDAT
            )
            # /LTCG 与 /GL 成对受 PS2X_ENABLE_LTO 控制；关闭后增量链接不再触发全程序代码生成
            if(PS2X_ENABLE_LTO)
                list(APPEND _ps2x_rel_link_opts /LTCG)
            endif()

            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:${_ps2x_rel_link_opts}>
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
        message(WARNING "Interprocedural optimization not supported: ${IPO_ERROR}")
    endif()
endfunction()
```

### 5. 新增/复用配置项与默认值清单

| 配置项 / 环境变量 | 类型 | 默认值 | 读取落点 | 用途与回退 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_ENABLE_SCCACHE` | CMake option | `ON` | `ps2xRuntime/CMakeLists.txt:11,20` | 设为 `OFF` 立即取消 launcher，回退 `cl.exe` 直连 |
| `PS2X_ENABLE_LTO` | CMake option | `ON` | `ps2xRuntime/cmake/ReleaseMode.cmake:3` | 迭代传 `OFF` 同时关闭 `/GL` + `/LTCG` + IPO；发布基线保持 `ON` |
| `PS2X_ENABLE_RUNNER_PCH` | CMake option | `ON` | `ps2xRuntime/CMakeLists.txt:10` | 迭代传 `OFF` 消除 sccache `/Fp`/`/Yu` 不可缓存项 |
| `PS2X_ENABLE_RUNNER_UNITY_BUILD` | CMake option | `ON` | `ps2xRuntime/CMakeLists.txt:8` | 改 `runner/` 时传 `OFF` 或将 `BATCH_SIZE` 降至 `4` |
| `PS2X_ENABLE_VS_SCCACHE_SHIM` | CMake option（仅方案 C） | `OFF` | `ps2xRuntime/CMakeLists.txt` | 仅 VS shim 持久化启用，默认 `OFF` |
| `PS2X_DISABLE_SCCACHE` | 环境变量（仅方案 C） | 未设置 | `launch-cl.cmd` | 设为 `1` 时 shim 直接透传 `cl.exe` |

### 6. 日常迭代脚本草案（建议落盘：`dx11_work/03_impl/dev_build_ninja.ps1`，不改现有文件）

```ps1
# 建议落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 日常迭代构建脚本（方案 A：独立 ninja_build 目录，不触碰 baseline_build，不删 sccache 缓存）
param(
    [switch]$Reconfigure,
    [switch]$ZeroStats,
    [switch]$ReleaseLto,          # 默认迭代关 LTO(/GL+/LTCG)；加此开关按发布口径开 LTO
    [switch]$DisableSccache,      # kill-switch：直连 cl.exe
    [string]$Dx11   = "ON",
    [string]$OpenGL = "ON",
    [int]$Jobs      = 4
)

$ErrorActionPreference = "Stop"
$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = "$root\dx11_work\ninja_build"
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

# 1) 导入 VS2022 x64 工具链环境
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
cmd /c "`"$vsPath\Common7\Tools\VsDevCmd.bat`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-
WebChannel 会话已建立并关闭 (SID=Fgm7sE...BMNA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_9594d48085e4692a requestId=r_da882471ce308803 responseId=rc_3cde8f39c3da861d
生成遥测: 出 6.6K tok · 解码 55.4 t/s (峰值 262) · 端到端 27.9 t/s · 首字 78.9s · 总 236.0s
