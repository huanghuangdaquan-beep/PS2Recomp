# measure_sccache.ps1 — 保留式增量构建计时 + sccache 命中率测量（不删任何既有文件/缓存/日志）
#
# 阶段 A 只写脚本、不执行；阶段 B 由主控消息触发运行。
#
# 流程：
#   1. sccache --zero-stats（只清零计数器，不删除缓存文件）
#   2. no-op 增量 build 计时（日志 round5_sccache_build_1_noop_<ts>.log）
#   3. touch 一个后端 .cpp（只改时间戳、不改内容）后增量 build 计时（日志 ..._2_touch_<ts>.log）
#   4. 再 touch 同一文件后增量 build 计时（日志 ..._3_repeat_<ts>.log）
#   5. sccache --show-stats；汇总（各步耗时 + 命中率）写入 round5_sccache_timing.txt
#
# 构建命令：cmake --build <build> --config Release --target ps2EntryRunner -- /m:4
# 前提：enable_sccache.ps1 已跑过（launcher 已注入）。本脚本不 configure、不清理、不删日志。

[CmdletBinding()]
param(
    [string]$SourceRoot = "",
    [string]$BuildDir = "",
    [string]$Target = "ps2EntryRunner",
    # 默认触碰 GL 后端实现（baseline_build 当前 PS2X_ENABLE_OPENGL=ON；DX11=OFF）
    [string]$TouchFile = "ps2xRuntime\src\lib\gs\glhw\gs_gl_hw_backend.cpp",
    [int]$Jobs = 4
)

$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrEmpty($SourceRoot)) { $SourceRoot = Split-Path -Parent (Split-Path -Parent $scriptDir) }
if ([string]::IsNullOrEmpty($BuildDir)) { $BuildDir = Join-Path $SourceRoot "dx11_work\baseline_build" }
$logDir = Join-Path $SourceRoot "dx11_work\03_impl"

if (-not (Test-Path $BuildDir)) { throw "构建目录不存在: $BuildDir" }

# --- 定位 sccache.exe（与 enable_sccache.ps1 同一套兜底顺序）---
function Resolve-Sccache {
    $cmd = Get-Command sccache -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $candidates = New-Object System.Collections.Generic.List[string]
    $wingetRoot = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    if (Test-Path $wingetRoot) {
        Get-ChildItem $wingetRoot -Directory -Filter "Mozilla.sccache_*" -ErrorAction SilentlyContinue | ForEach-Object {
            Get-ChildItem $_.FullName -Recurse -Filter "sccache.exe" -ErrorAction SilentlyContinue | ForEach-Object { $candidates.Add($_.FullName) }
        }
    }
    $localBin = Join-Path $env:USERPROFILE ".local\bin"
    if (Test-Path $localBin) {
        Get-ChildItem $localBin -Filter "sccache.exe" -ErrorAction SilentlyContinue | ForEach-Object { $candidates.Add($_.FullName) }
    }
    foreach ($c in $candidates) { if (Test-Path $c) { return $c } }
    throw "未找到 sccache.exe；请先安装 Mozilla.sccache。"
}

$sccache = Resolve-Sccache
$sccacheDir = Split-Path -Parent $sccache
if (-not (($env:Path -split ';') -contains $sccacheDir)) { $env:Path = "$sccacheDir;$env:Path" }

$ts = [DateTime]::UtcNow.ToString("yyyyMMdd_HHmmss")
$summaryPath = Join-Path $logDir "round5_sccache_timing.txt"
$summary = New-Object System.Collections.Generic.List[string]

function Add-Summary { param([string]$Line) $summary.Add($Line); Write-Host $Line }

# 触碰目标文件（只改时间戳，不改内容）；文件不存在则中止（不改源码）
$touchPath = if ([System.IO.Path]::IsPathRooted($TouchFile)) { $TouchFile } else { Join-Path $SourceRoot $TouchFile }
if (-not (Test-Path $touchPath)) { throw "待触碰文件不存在: $touchPath" }

function Invoke-BuildStep {
    param(
        [string]$StepName,
        [string]$LogName,
        [switch]$Touch
    )
    if ($Touch) {
        (Get-Item $touchPath).LastWriteTime = Get-Date
        Write-Host "[measure] touched: $touchPath"
    }

    $logPath = Join-Path $logDir $LogName
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $output = & cmake --build $BuildDir --config Release --target $Target -- "/m:$Jobs" 2>&1
    $code = $LASTEXITCODE
    $sw.Stop()

    $output | Out-File -FilePath $logPath -Encoding utf8
    $secs = [math]::Round($sw.Elapsed.TotalSeconds, 2)
    Add-Summary ("[{0}] exit={1} elapsed={2:N2} s  log={3}" -f $StepName, $code, $secs, $LogName)
    if ($code -ne 0) { Add-Summary ("  !! 构建未通过: $StepName exit=$code（源码编译错误阻断；详见日志 $LogName）") }
    return $secs
}

Add-Summary "=== round5 sccache incremental build timing ($ts) ==="
Add-Summary ("source root : {0}" -f $SourceRoot)
Add-Summary ("build dir   : {0}" -f $BuildDir)
Add-Summary ("target      : {0}  jobs=/m:{1}" -f $Target, $Jobs)
Add-Summary ("sccache     : {0}" -f $sccache)
Add-Summary ""

# 1) 清零统计（不删缓存文件）
Write-Host "[measure] sccache --zero-stats"
& $sccache --zero-stats

# 2) no-op 增量构建
$noopSec = Invoke-BuildStep -StepName "1 no-op" -LogName "round5_sccache_build_1_noop_$ts.log"

# 3) touch 后端 .cpp 后增量构建
$touchSec = Invoke-BuildStep -StepName "2 touch" -LogName "round5_sccache_build_2_touch_$ts.log" -Touch

# 4) 再次 touch 同一文件后增量构建
$repeatSec = Invoke-BuildStep -StepName "3 repeat" -LogName "round5_sccache_build_3_repeat_$ts.log" -Touch

Add-Summary ""
Add-Summary ("elapsed summary: no-op={0:N2}s  touch={1:N2}s  repeat={2:N2}s" -f $noopSec, $touchSec, $repeatSec)
Add-Summary ""
Add-Summary "----- sccache stats (final) -----"
$stats = & $sccache --show-stats
foreach ($s in $stats) { Add-Summary $s }

$summary | Out-File -FilePath $summaryPath -Encoding utf8
Write-Host "[measure] summary written: $summaryPath"
