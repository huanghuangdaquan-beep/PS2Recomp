# round5-fix 四配置保留式增量编译（复用 baseline_build，不清缓存 / 不 --clean-first）。
# A DX11=ON/GL=OFF；B DX11=OFF/GL=ON；C ON/ON；D OFF/OFF。最终留 C 配置 ON/ON。
# 每配置输出 round5_fix_build_<name>.log，退出码+耗时写 round5_fix_timing.txt。
$ErrorActionPreference = "Continue"
$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\baseline_build"
$report = "$root\dx11_work\03_impl\round5_fix_timing.txt"

$configs = @(
    @{ Name = "A_DX11_ON_GL_OFF"; Dx = "ON";  Gl = "OFF" },
    @{ Name = "B_DX11_OFF_GL_ON"; Dx = "OFF"; Gl = "ON"  },
    @{ Name = "C_DX11_ON_GL_ON";  Dx = "ON";  Gl = "ON"  },
    @{ Name = "D_BOTH_OFF";        Dx = "OFF"; Gl = "OFF" }
)

"=== round5-fix four-config rebuild ($(Get-Date -Format s)) ===" | Out-File $report -Append -Encoding utf8

foreach ($cfg in $configs) {
    $log = "$root\dx11_work\03_impl\round5_fix_build_$($cfg.Name).log"
    "=== $($cfg.Name) DX11=$($cfg.Dx) OPENGL=$($cfg.Gl) ===" | Out-File $report -Append -Encoding utf8
    "=== $($cfg.Name) ===" | Out-File $log -Append -Encoding utf8
    $cfgArgs = @("-S", $root, "-B", $b,
                 "-DPS2X_ENABLE_DX11=$($cfg.Dx)",
                 "-DPS2X_ENABLE_OPENGL=$($cfg.Gl)")
    & cmake @cfgArgs 2>&1 | Out-File $log -Append -Encoding utf8
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & cmake --build $b --config Release --target ps2EntryRunner -- /m:4 2>&1 | Out-File $log -Append -Encoding utf8
    $code = $LASTEXITCODE
    $sw.Stop()
    "CONFIG=$($cfg.Name) EXIT=$code ELAPSED_SEC={0:N2}" -f $sw.Elapsed.TotalSeconds | Out-File $report -Append -Encoding utf8
}
"ALL_FOUR_DONE_R5_FIX" | Out-File $report -Append -Encoding utf8
