# 四配置保留式增量编译（复用 baseline_build，不清缓存 / 不 --clean-first）。
# 顺序：A DX11=ON/GL=OFF；C DX11=ON/GL=ON；D DX11=OFF/GL=OFF。B OFF/ON 已单独构建通过。
$ErrorActionPreference = "Continue"
$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\baseline_build"
$report = "$root\dx11_work\03_impl\quick_rebuild_timing.txt"

$configs = @(
    @{ Name = "A_DX11_ON_GL_OFF"; Dx = "ON";  Gl = "OFF" },
    @{ Name = "C_DX11_ON_GL_ON";  Dx = "ON";  Gl = "ON"  },
    @{ Name = "D_BOTH_OFF";        Dx = "OFF"; Gl = "OFF" }
)

foreach ($cfg in $configs) {
    "=== $($cfg.Name) DX11=$($cfg.Dx) OPENGL=$($cfg.Gl) ===" | Out-File $report -Append -Encoding utf8
    $cfgArgs = @("-S", $root, "-B", $b,
                 "-DPS2X_ENABLE_DX11=$($cfg.Dx)",
                 "-DPS2X_ENABLE_OPENGL=$($cfg.Gl)")
    & cmake @cfgArgs | Out-Null
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & cmake --build $b --config Release --target ps2EntryRunner -- /m:4 | Out-Null
    $code = $LASTEXITCODE
    $sw.Stop()
    "CONFIG=$($cfg.Name) EXIT=$code ELAPSED_SEC={0:N2}" -f $sw.Elapsed.TotalSeconds | Out-File $report -Append -Encoding utf8
}
"ALL_CONFIGS_DONE" | Out-File $report -Append -Encoding utf8
