# 建议落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 日常迭代构建脚本（方案 A：独立 ninja_build 目录 + sccache，不改动 baseline_build，不删除任何缓存文件）
# 来源：round6 Q3 回执 reply_03_03r.md ②6；仅做落盘，未在本轮执行冷 configure。
param(
    [switch]$Reconfigure,          # 强制重新执行 cmake configure
    [switch]$ZeroStats,            # 构建前仅清零 sccache 内存统计计数器（不删磁盘缓存）
    [switch]$ReleaseLto,           # 默认迭代关闭 LTO(/GL+/LTCG)；加此开关按发布基线开启 LTO
    [switch]$KeepPch,              # 默认 sccache 迭代关闭 runner PCH 以消除 /Fp Non-cacheable；加此开关保留 PCH
    [switch]$DisableUnity,         # 频繁改 src/runner/*.cpp 时关闭 Unity Build 细化缓存粒度
    [int]$UnityBatchSize = 32,     # Unity 批大小（默认 32；改 runner 时可传 4）
    [switch]$DisableSccache,       # Kill-switch：置为 true 时不挂 launcher，直连 cl.exe
    [string]$Dx11        = "ON",   # PS2X_ENABLE_DX11
    [string]$OpenGL      = "ON",   # PS2X_ENABLE_OPENGL
    [int]$Jobs           = 4       # 2C4T(i3-4170) 建议 4；内存吃紧或开 LTO 时可降为 3
)

$ErrorActionPreference = "Stop"

$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = "$root\dx11_work\ninja_build"
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

# 1) 导入 VS2022 x64 编译环境（保证 cl.exe / link.exe / Windows SDK 在当前进程 PATH）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found at $vswhere"
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) {
    throw "Visual Studio 2022 x64 C++ toolset not found."
}
$vsDevCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
cmd /c "`"$vsDevCmd`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

# 2) 探测 Ninja 与 sccache.exe（按 -DisableSccache 决定是否启用 launcher）
$ninjaCmd   = Get-Command ninja.exe -ErrorAction Stop
$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-not $DisableSccache) -and ($null -ne $sccacheCmd)

# 延长 sccache 守护进程空闲超时至 1 小时，避免两次构建间隔 >10 分钟导致 --show-stats 归零
if ($useSccache) {
    $env:SCCACHE_IDLE_TIMEOUT = "3600"
}

"=== dev_build_ninja ($ts) useSccache=$useSccache DX11=$Dx11 OPENGL=$OpenGL LTO=$($ReleaseLto.IsPresent) Jobs=$Jobs ===" |
    Tee-Object -FilePath $log -Append

# 可选：构建前仅清零统计计数器（不触碰本地磁盘缓存目录）
if ($useSccache -and $ZeroStats) {
    & $sccacheCmd.Source --zero-stats 2>&1 | Tee-Object -FilePath $log -Append
}

# 3) 首次或显式 -Reconfigure 时在独立 ninja_build 目录执行 CMake Configure
if ($Reconfigure -or -not (Test-Path "$build\build.ninja")) {
    $ltoFlag   = if ($ReleaseLto)   { "ON" }  else { "OFF" }
    $pchFlag   = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag    = if ($useSccache)   { "ON" }  else { "OFF" }

    $cfgArgs = @(
        "-S", $root,
        "-B", $build,
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe",
        "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11",
        "-DPS2X_ENABLE_OPENGL=$OpenGL",
        # 日常迭代仅构建运行时与执行器，跳过无关子工程以缩短配置与依赖图开销
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF",
        "-DPS2X_BUILD_STUDIO=OFF"
    )

    if ($useSccache) {
        # 显式传入全局 launcher，覆盖 ps2xIOP / raylib / ps2_runtime / ps2EntryRunner 全目标
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=$($sccacheCmd.Source)",
            "-DCMAKE_CXX_COMPILER_LAUNCHER=$($sccacheCmd.Source)"
        )
    } else {
        # kill-switch：清空已有缓存变量，确保切回 cl.exe 直连
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=",
            "-DCMAKE_CXX_COMPILER_LAUNCHER="
        )
    }

    "--- cmake configure ---" | Tee-Object -FilePath $log -Append
    & cmake @cfgArgs 2>&1 | Tee-Object -FilePath $log -Append
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }
}

# 4) 只构建目标 ps2EntryRunner，按与 build_four_r5_fix.ps1 一致的 Stopwatch 口径计时
"--- cmake build --target ps2EntryRunner -j $Jobs ---" | Tee-Object -FilePath $log -Append
$sw = [System.Diagnostics.Stopwatch]::StartNew()
& cmake --build $build --target ps2EntryRunner -j $Jobs 2>&1 | Tee-Object -FilePath $log -Append
$buildExit = $LASTEXITCODE
$sw.Stop()

"RESULT EXIT=$buildExit ELAPSED_SEC={0:N2} BUILD_DIR=$build LOG=$log" -f $sw.Elapsed.TotalSeconds |
    Tee-Object -FilePath $log -Append

# 5) 采样 sccache 统计（只读 --show-stats，不删缓存）
if ($useSccache) {
    "--- sccache --show-stats ---" | Tee-Object -FilePath $log -Append
    & $sccacheCmd.Source --show-stats 2>&1 | Tee-Object -FilePath $log -Append
}

exit $buildExit
