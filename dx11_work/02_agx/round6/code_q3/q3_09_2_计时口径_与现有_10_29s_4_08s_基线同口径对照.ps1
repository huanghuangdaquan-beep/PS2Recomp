# 建议仅作验收命令参考；不删任何既有缓存目录
$root   = "C:\Users\nb\Desktop\ps2recomp"
$script = "$root\dx11_work\03_impl\dev_build_ninja.ps1"
$timing = "$root\dx11_work\03_impl\round6_sccache_ninja_timing.txt"
$targetCpp = "$root\ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp"
$targetObj = "$root\dx11_work\ninja_build\ps2xRuntime\CMakeFiles\ps2_runtime.dir\src\lib\gs\dx11\gs_dx11_config.cpp.obj"

function Measure-Step([string]$Name, [scriptblock]$Action) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & $Action
    $rc = $LASTEXITCODE
    $sw.Stop()
    "CASE=$Name EXIT=$rc ELAPSED_SEC={0:N2}" -f $sw.Elapsed.TotalSeconds |
        Tee-Object -FilePath $timing -Append
}

# T0: 真 no-op（前提：已完成一次预热构建）
Measure-Step "T0_NOOP" { & $script }

# T2: 单 TU 冷 miss（先归零统计，追加唯一时间戳注释）
sccache --zero-stats
Add-Content -Path $targetCpp -Value "`n// sccache_probe_$(Get-Date -Format yyyyMMddHHmmss)"
Measure-Step "T2_SINGLE_TU_COLD_MISS_LTO_OFF" { & $script }

# T3: 同内容热 hit（仅删该 TU 的 .obj，不动源码也不删 sccache 缓存）
if (Test-Path $targetObj) { Remove-Item $targetObj -Force }
Measure-Step "T3_SINGLE_TU_WARM_HIT_LTO_OFF" { & $script }

# 还原探测文件
git -C $root checkout -- "ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp"