# enable_sccache.ps1 — 为 baseline_build 启用 sccache 编译器缓存（保留式，不删任何既有文件/缓存/日志）
#
# 阶段 A 只写脚本、不执行；阶段 B 由主控消息触发运行。
#
# 作用：
#   1. 定位 sccache.exe（当前 PATH 优先；winget 包目录兜底；%USERPROFILE%\.local\bin 兜底），
#      把其目录补进当前会话 PATH（不写用户/机器环境变量）。
#   2. 以保留式 configure 复用 dx11_work\baseline_build（不删 CMakeCache / _deps / 构建产物），
#      仅注入 CMAKE_C/CXX_COMPILER_LAUNCHER=sccache；其他 PS2X_* 缓存选项保持不动。
#   3. configure 前后各打印一次 `sccache --show-stats`（只读统计，不删缓存）。
#
# 明确不做：不执行 cmake --build；不清理任何目录；不改 PS2X_ENABLE_DX11 / PS2X_ENABLE_OPENGL
#           / PS2X_ENABLE_AGRESSIVE_LOGS 等既有缓存选项；不 --clean-first。

[CmdletBinding()]
param(
    [string]$SourceRoot = "",
    [string]$BuildDir = ""
)

$ErrorActionPreference = "Stop"

# 路径解析：脚本位于 dx11_work\03_impl\，仓库根为上两级
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrEmpty($SourceRoot)) { $SourceRoot = Split-Path -Parent (Split-Path -Parent $scriptDir) }
if ([string]::IsNullOrEmpty($BuildDir)) { $BuildDir = Join-Path $SourceRoot "dx11_work\baseline_build" }

if (-not (Test-Path $BuildDir)) { throw "构建目录不存在: $BuildDir（保留式增量要求复用既有 build 目录）" }

# --- 定位 sccache.exe ---
function Resolve-Sccache {
    $cmd = Get-Command sccache -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $candidates = New-Object System.Collections.Generic.List[string]

    # winget 包目录（Mozilla.sccache_*）
    $wingetRoot = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    if (Test-Path $wingetRoot) {
        Get-ChildItem $wingetRoot -Directory -Filter "Mozilla.sccache_*" -ErrorAction SilentlyContinue | ForEach-Object {
            Get-ChildItem $_.FullName -Recurse -Filter "sccache.exe" -ErrorAction SilentlyContinue | ForEach-Object { $candidates.Add($_.FullName) }
        }
    }

    # 用户本地工具目录（GitHub release 解压兜底位置）
    $localBin = Join-Path $env:USERPROFILE ".local\bin"
    if (Test-Path $localBin) {
        Get-ChildItem $localBin -Filter "sccache.exe" -ErrorAction SilentlyContinue | ForEach-Object { $candidates.Add($_.FullName) }
    }

    foreach ($c in $candidates) { if (Test-Path $c) { return $c } }
    throw "未找到 sccache.exe；请先安装 Mozilla.sccache（winget install --id Mozilla.sccache）。"
}

$sccache = Resolve-Sccache
$sccacheDir = Split-Path -Parent $sccache
# 补进当前会话 PATH（不改用户/机器环境变量）
if (-not (($env:Path -split ';') -contains $sccacheDir)) { $env:Path = "$sccacheDir;$env:Path" }

Write-Host "[enable_sccache] sccache : $sccache"
& $sccache --version

function Show-SccacheStats {
    param([string]$Tag)
    Write-Host "----- sccache stats [$Tag] -----"
    & $sccache --show-stats
}

Show-SccacheStats "before configure"

# 保留式 configure：仅注入 launcher；其他 PS2X_* 选项沿用既有缓存（CMakeCache.txt 不动其他项）
$cmakeArgs = @(
    "-S", $SourceRoot,
    "-B", $BuildDir,
    "-DCMAKE_C_COMPILER_LAUNCHER=$sccache",
    "-DCMAKE_CXX_COMPILER_LAUNCHER=$sccache",
    "-DPS2X_ENABLE_SCCACHE=ON"
)
Write-Host "[enable_sccache] cmake $($cmakeArgs -join ' ')"
cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure 失败，exit=$LASTEXITCODE" }

Show-SccacheStats "after configure"

# 复核缓存里的 launcher / sccache 配置
Write-Host "----- CMakeCache launcher / sccache lines -----"
Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") -Pattern 'LAUNCHER|SCCACHE' | ForEach-Object { $_.Line }
