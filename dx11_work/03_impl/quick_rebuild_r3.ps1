# quick_rebuild_r3.ps1 — round3 保留式四配置增量重编（不删 build / CMakeCache / _deps，不 --clean-first）
# 与 quick_rebuild.ps1 并存，不覆盖旧脚本。
#
# 用法（仓库根 C:\Users\nb\Desktop\ps2recomp 下）：
#   四配置依次 configure+build，逐条写入 round3_rebuild_timing.txt：
#     pwsh -File dx11_work\03_impl\quick_rebuild_r3.ps1 -All
#   仅当前缓存配置跑一次无改动增量（测 no-op 耗时）：
#     pwsh -File dx11_work\03_impl\quick_rebuild_r3.ps1 -Noop
#   触碰一个后端 .cpp 后增量重编（测单文件增量重编耗时）：
#     pwsh -File dx11_work\03_impl\quick_rebuild_r3.ps1 -TouchFile ps2xRuntime\src\lib\gs\glhw\gs_gl_hw_backend.cpp
#
# 说明：
#   - 只构建 ps2EntryRunner；MSBuild /m:4（i3-4170 2C4T）。
#   - 增量：保留式 configure+build；Unity build ON(batch 32)、PCH ON（runner 目标，GS 后端头不在 PCH 内）。
#   - sccache：CMake PS2X_ENABLE_SCCACHE=ON，但本机未安装 sccache，未启用 launcher；本脚本不安装、不删缓存。
#   - 不提供 -Clean；不清 CMakeCache；不动 _deps。

param(
    [switch]$All,
    [switch]$Noop,
    [string]$TouchFile = "",
    [string]$Target = "ps2EntryRunner"
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path))
$build = Join-Path $root "dx11_work\baseline_build"
$timing = Join-Path $root "dx11_work\03_impl\round3_rebuild_timing.txt"

if (-not (Test-Path $build)) {
    throw "构建目录不存在: $build（保留式增量要求复用既有 build 目录）"
}

function Invoke-Config([string]$Tag, [string]$Dx, [string]$Gl) {
    $cfg = @("-S", $root, "-B", $build, "-DPS2X_ENABLE_DX11=$Dx", "-DPS2X_ENABLE_OPENGL=$Gl")
    cmake @cfg | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "CMake configure 失败 ($Tag), exit=$LASTEXITCODE" }

    if (-not [string]::IsNullOrEmpty($TouchFile)) {
        $touchPath = if ([System.IO.Path]::IsPathRooted($TouchFile)) { $TouchFile } else { Join-Path $root $TouchFile }
        if (-not (Test-Path $touchPath)) { throw "待触碰文件不存在: $touchPath" }
        (Get-Item $touchPath).LastWriteTime = Get-Date
        Write-Host "[r3] touched: $touchPath"
    }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    cmake --build $build --config Release --target $Target -- /m:4 | Out-Null
    $code = $LASTEXITCODE
    $sw.Stop()
    $line = "CONFIG=$Tag EXIT=$code ELAPSED_SEC=$([math]::Round($sw.Elapsed.TotalSeconds,2))"
    Add-Content -Path $timing -Encoding utf8 -Value $line
    Write-Host "[r3] $line"
    if ($code -ne 0) { throw "build 失败 ($Tag), exit=$code" }
}

if ($All) {
    Invoke-Config "A(ON/OFF)" "ON"  "OFF"
    Invoke-Config "B(OFF/ON)" "OFF" "ON"
    Invoke-Config "C(ON/ON)"  "ON"  "ON"
    Invoke-Config "D(OFF/OFF)" "OFF" "OFF"
}
elseif ($Noop) {
    Invoke-Config "NOOP" "OFF" "OFF"
}
else {
    Invoke-Config "TOUCH" "OFF" "OFF"
}
