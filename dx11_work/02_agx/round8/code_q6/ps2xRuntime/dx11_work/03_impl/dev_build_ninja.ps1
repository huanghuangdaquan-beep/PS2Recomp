# 落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 独立目录 Ninja + sccache 构建脚本（不改动 baseline_build，不删除任何缓存文件）
param(
    [switch]$Reconfigure,
    [switch]$ZeroStats,            # 仅清零 sccache 内存统计计数器（不删磁盘缓存）
    [switch]$ReleaseLto,           # 加此开关按发布基线开启 LTO；默认迭代传 PS2X_FAST_ITER=ON
    [switch]$KeepPch,
    [switch]$DisableUnity,
    [int]$UnityBatchSize = 32,
    [switch]$DisableSccache,       # Kill-switch：置为 true 时直连 cl.exe
    [string]$Dx11        = "ON",
    [string]$OpenGL      = "ON",
    [int]$Jobs           = 4,      # i3-4170(2C4T) 建议 4；内存吃紧或开 LTO 建议 3
    [string]$BuildDir    = "",
    [string]$Target      = "ps2EntryRunner"
)

$ErrorActionPreference = "Stop"

$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = if ([string]::IsNullOrWhiteSpace($BuildDir)) { "$root\dx11_work\ninja_build" } else { $BuildDir }
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found at $vswhere" }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) { throw "VS2022 x64 C++ toolset not found." }
$vsDevCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
cmd /c "`"$vsDevCmd`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process") }
}

$ninjaCmd   = Get-Command ninja.exe -ErrorAction Stop
$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-not $DisableSccache) -and ($null -ne $sccacheCmd)
if ($useSccache) { $env:SCCACHE_IDLE_TIMEOUT = "3600" }

$fastIterFlag = if ($ReleaseLto) { "OFF" } else { "ON" }
"=== dev_build_ninja ($ts) useSccache=$useSccache FAST_ITER=$fastIterFlag LTO=$($ReleaseLto.IsPresent) Jobs=$Jobs BuildDir=$build ===" |
    Tee-Object -FilePath $log -Append

if ($useSccache -and $ZeroStats) {
    & $sccacheCmd.Source --zero-stats 2>&1 | Tee-Object -FilePath $log -Append
}

$cfgSec = 0.0
if ($Reconfigure -or -not (Test-Path "$build\build.ninja")) {
    $ltoFlag   = if ($ReleaseLto) { "ON" } else { "OFF" }
    $pchFlag   = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag    = if ($useSccache) { "ON" } else { "OFF" }

    $cfgArgs = @(
        "-S", $root, "-B", $build, "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe", "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_FAST_ITER=$fastIterFlag",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11", "-DPS2X_ENABLE_OPENGL=$OpenGL",
        "-DPS2X_BUILD_RECOMP=OFF", "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF", "-DPS2X_BUILD_STUDIO=OFF"
    )
    if ($useSccache) {
        $cfgArgs += @("-DCMAKE_C_COMPILER_LAUNCHER=$($sccacheCmd.Source)", "-DCMAKE_CXX_COMPILER_LAUNCHER=$($sccacheCmd.Source)")
    } else {
        $cfgArgs += @("-DCMAKE_C_COMPILER_LAUNCHER=", "-DCMAKE_CXX_COMPILER_LAUNCHER=")
    }

    "--- cmake configure ---" | Tee-Object -FilePath $log -Append
    $swCfg = [System.Diagnostics.Stopwatch]::StartNew()
    & cmake @cfgArgs 2>&1 | Tee-Object -FilePath $log -Append
    $cfgExit = $LASTEXITCODE
    $swCfg.Stop()
    $cfgSec = $swCfg.Elapsed.TotalSeconds
    if ($cfgExit -ne 0) { throw "CMake configure failed with exit code $cfgExit" }
}

"--- cmake build --target $Target -j $Jobs ---" | Tee-Object -FilePath $log -Append
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$buildLines = & cmake --build $build --target $Target -j $Jobs 2>&1
$buildExit = $LASTEXITCODE
$sw.Stop()

$buildLines | Tee-Object -FilePath $log -Append
$ninjaSteps = ($buildLines | Where-Object { $_ -match '^\[(\d+)/(\d+)\]\s+' }).Count

"RESULT EXIT=$buildExit CFG_SEC={0:N2} BUILD_SEC={1:N2} NINJA_STEPS=$ninjaSteps BUILD_DIR=$build LOG=$log" -f $cfgSec, $sw.Elapsed.TotalSeconds |
    Tee-Object -FilePath $log -Append

if ($useSccache) {
    "--- sccache --show-stats ---" | Tee-Object -FilePath $log -Append
    & $sccacheCmd.Source --show-stats 2>&1 | Tee-Object -FilePath $log -Append
}
exit $buildExit