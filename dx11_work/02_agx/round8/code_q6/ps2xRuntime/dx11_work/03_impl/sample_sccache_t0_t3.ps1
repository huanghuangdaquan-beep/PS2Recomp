# 落盘路径：dx11_work/03_impl/sample_sccache_t0_t3.ps1
# 独立目录冷 configure -> T0 全量编译 -> T1 改单 cpp -> T2 改 runner 头 -> T3 再改单 cpp（还原验证命中）
# 严禁删除任何 sccache 磁盘缓存目录；finally 保证无损恢复测试修改的源文件。
param(
    [switch]$DisableSccache,       # Kill-switch：跑无 sccache 基线对照
    [switch]$ReleaseLto,           # 可选：开 LTO 对照发布基线
    [int]$Jobs = 4,                # i3-4170(2C4T) 建议 4；内存紧/开 LTO 建议 3
    [string]$SingleCpp    = "ps2xRuntime\src\lib\gs\dx11\gs_dx11_batcher.cpp",
    [string]$RunnerHeader = "ps2xRuntime\include\runtime\ps2_runtime.h"
)

$ErrorActionPreference = "Stop"

$root      = "C:\Users\nb\Desktop\ps2recomp"
$devScript = "$root\dx11_work\03_impl\dev_build_ninja.ps1"
$ts        = Get-Date -Format "yyyyMMdd_HHmmss"
$coldBuild = "$root\dx11_work\ninja_sample_$ts"
$outCsv    = "$root\dx11_work\03_impl\sccache_sample_$ts.csv"

$cppPath = Join-Path $root $SingleCpp
$hdrPath = Join-Path $root $RunnerHeader
if (-not (Test-Path $cppPath)) { throw "SingleCpp not found: $cppPath" }
if (-not (Test-Path $hdrPath)) { throw "RunnerHeader not found: $hdrPath" }

$origCpp = Get-Content -Raw -Path $cppPath
$origHdr = Get-Content -Raw -Path $hdrPath

function Parse-SccacheStats([string[]]$Lines) {
    $res = [ordered]@{ Requests = 0; Hits = 0; Misses = 0; NonCacheable = 0; HitRatePct = 0.0 }
    foreach ($ln in $Lines) {
        if ($ln -match '^\s*Compile requests\s+(\d+)')        { $res.Requests     = [int]$matches[1] }
        elseif ($ln -match '^\s*Cache hits\s+(\d+)')          { $res.Hits         = [int]$matches[1] }
        elseif ($ln -match '^\s*Cache misses\s+(\d+)')        { $res.Misses       = [int]$matches[1] }
        elseif ($ln -match '^\s*Non-cacheable calls\s+(\d+)') { $res.NonCacheable = [int]$matches[1] }
    }
    $denom = $res.Hits + $res.Misses
    if ($denom -gt 0) { $res.HitRatePct = [math]::Round((100.0 * $res.Hits) / $denom, 2) }
    return $res
}

function Invoke-Stage([string]$StageName, [switch]$DoReconfigure) {
    $argsMap = @{ BuildDir = $coldBuild; Jobs = $Jobs; ZeroStats = $true }
    if ($DoReconfigure)  { $argsMap.Reconfigure    = $true }
    if ($DisableSccache) { $argsMap.DisableSccache = $true }
    if ($ReleaseLto)     { $argsMap.ReleaseLto     = $true }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $out = & $devScript @argsMap 2>&1
    $exitCode = $LASTEXITCODE
    $sw.Stop()
    if ($exitCode -ne 0) {
        $out | ForEach-Object { Write-Host $_ }
        throw "Stage $StageName failed with exit code $exitCode"
    }

    $cfgSec = 0.0; $buildSec = 0.0; $ninjaSteps = 0
    foreach ($ln in $out) {
        if ($ln -match 'CFG_SEC=([0-9.]+)\s+BUILD_SEC=([0-9.]+)\s+NINJA_STEPS=(\d+)') {
            $cfgSec = [double]$matches[1]; $buildSec = [double]$matches[2]; $ninjaSteps = [int]$matches[3]
        }
    }
    $sc = if ($DisableSccache) { [ordered]@{ Requests=0; Hits=0; Misses=0; NonCacheable=0; HitRatePct=0.0 } } else { Parse-SccacheStats $out }

    return [pscustomobject]@{
        Stage = $StageName; Sccache = (-not $DisableSccache); Lto = $ReleaseLto.IsPresent; Jobs = $Jobs
        CfgSec = $cfgSec; BuildSec = $buildSec; WallSec = [math]::Round($sw.Elapsed.TotalSeconds, 2)
        NinjaSteps = $ninjaSteps; Requests = $sc.Requests; Hits = $sc.Hits
        Misses = $sc.Misses; NonCacheable = $sc.NonCacheable; HitRatePct = $sc.HitRatePct
    }
}

$records = New-Object System.Collections.Generic.List[object]
try {
    # T0：独立空目录冷 configure + 全量构建
    $records.Add((Invoke-Stage -StageName "T0_ColdCfg_FullBuild" -DoReconfigure))
    # T1：改单个 .cpp
    Add-Content -Path $cppPath -Value "`n// sccache_sample_T1_$ts"
    $records.Add((Invoke-Stage -StageName "T1_EditSingleCpp"))
    # T2：改 runner 公共头文件
    Add-Content -Path $hdrPath -Value "`n// sccache_sample_T2_$ts"
    $records.Add((Invoke-Stage -StageName "T2_EditRunnerHeader"))
    # T3：还原头文件与单 cpp（验证再次改回单 cpp / 历史状态时的缓存命中）
    Set-Content -Path $hdrPath -Value $origHdr -NoNewline
    Set-Content -Path $cppPath -Value $origCpp -NoNewline
    $records.Add((Invoke-Stage -StageName "T3_RestoreAndRebuild"))
}
finally {
    Set-Content -Path $cppPath -Value $origCpp -NoNewline
    Set-Content -Path $hdrPath -Value $origHdr -NoNewline
}

$records | Export-Csv -Path $outCsv -NoTypeInformation -Encoding UTF8
$records | Format-Table -AutoSize
Write-Host "CSV saved: $outCsv (ColdBuildDir retained at $coldBuild; sccache disk cache untouched)"