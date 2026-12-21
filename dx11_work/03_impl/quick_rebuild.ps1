# quick_rebuild.ps1 — 保留式增量重编 ps2EntryRunner（不删 build 目录 / CMakeCache / _deps，不 --clean-first）
#
# 用法（在仓库根 C:\Users\nb\Desktop\ps2recomp 下）：
#   仅按当前缓存配置跑一次无改动增量（测 no-op 耗时）：
#     pwsh -File dx11_work\03_impl\quick_rebuild.ps1 -Noop
#   配置 DX11=ON / GL=ON 后增量重编：
#     pwsh -File dx11_work\03_impl\quick_rebuild.ps1 -Dx11 -Gl
#   触碰一个后端 .cpp 后增量重编（测单文件增量重编耗时）：
#     pwsh -File dx11_work\03_impl\quick_rebuild.ps1 -TouchFile ps2xRuntime\src\lib\gs\glhw\gs_gl_hw_backend.cpp
#
# 说明：
#   - 只构建 ps2EntryRunner 目标；MSBuild 并行 /m:4（本机 i3-4170 为 2C4T，4 逻辑核）。
#   - 增量措施：保留式 configure + build；Unity build ON（batch 32）、PCH ON；
#     PCH 头仅 ps2_runtime_macros/ps2_runtime/ps2_recompiled_functions/ps2_recompiled_stubs/
#     ps2_syscalls/ps2_stubs，GS 后端头不在 PCH 内，改后端头不会触发 PCH 全量重编。
#   - sccache：CMake 侧 PS2X_ENABLE_SCCACHE=ON，但本机未安装 sccache（不在 PATH），
#     实际未启用编译器 launcher；本脚本不安装、不删除任何缓存。
#   - 不提供 -Clean / 不清 CMakeCache / 不动 _deps。

param(
    [switch]$Dx11,
    [switch]$Gl,
    [switch]$Noop,
    [string]$TouchFile = "",
    [string]$Target = "ps2EntryRunner"
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$build = Join-Path $root "dx11_work\baseline_build"

if (-not (Test-Path $build)) {
    throw "构建目录不存在: $build（保留式增量要求复用既有 build 目录）"
}

$dx = if ($Dx11) { "ON" } else { "OFF" }
$gl = if ($Gl) { "ON" } else { "OFF" }

Write-Host "[quick_rebuild] source root : $root"
Write-Host "[quick_rebuild] build dir   : $build"
Write-Host "[quick_rebuild] DX11=$dx OPENGL=$gl target=$Target"

# 1) 增量 configure（CMake 自动检测 CMakeLists 变化；不清理缓存）
cmake -S $root -B $build -DPS2X_ENABLE_DX11=$dx -DPS2X_ENABLE_OPENGL=$gl
if ($LASTEXITCODE -ne 0) { throw "CMake configure 失败，exit=$LASTEXITCODE" }

# 2) 可选：触碰一个后端 .cpp 制造单文件增量（不改内容）
if (-not [string]::IsNullOrEmpty($TouchFile)) {
    $touchPath = if ([System.IO.Path]::IsPathRooted($TouchFile)) { $TouchFile } else { Join-Path $root $TouchFile }
    if (-not (Test-Path $touchPath)) { throw "待触碰文件不存在: $touchPath" }
    (Get-Item $touchPath).LastWriteTime = Get-Date
    Write-Host "[quick_rebuild] touched: $touchPath"
}

# 3) 增量 build，Stopwatch 计时
$sw = [System.Diagnostics.Stopwatch]::StartNew()
cmake --build $build --config Release --target $Target -- /m:4
$code = $LASTEXITCODE
$sw.Stop()

Write-Host ("[quick_rebuild] build exit={0}  elapsed={1:N2} s" -f $code, $sw.Elapsed.TotalSeconds)
if ($code -ne 0) { throw "build 失败，exit=$code" }
