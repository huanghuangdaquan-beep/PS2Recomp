# run_round7_regression.ps1 — round7 合入后 8 项既有回归 + dx11_compare off/on
$ErrorActionPreference = "Continue"
$sm = "C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\smoke"
$d  = "C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl"

$jobs = @(
    @{ exe = "dx11_selfcheck.exe";            tag = "dx11" },
    @{ exe = "gs_compare_selfcheck.exe";      tag = "compare" },
    @{ exe = "cpu_present_selfcheck.exe";     tag = "cpu_present" },
    @{ exe = "gs_pages_selfcheck.exe";        tag = "pages" },
    @{ exe = "gl_selfcheck_hw.exe";           tag = "hw" },
    @{ exe = "gl_selfcheck2.exe";             tag = "gl1" },
    @{ exe = "gl_selfcheck3.exe";             tag = "gl3" },
    @{ exe = "vu1_guards_selfcheck.exe";      tag = "vu1" }
)

function Run-One {
    param([string]$Exe, [string]$Tag, [string]$CompareMode)
    Remove-Item Env:\PS2X_GS_COMPARE -ErrorAction SilentlyContinue
    if ($CompareMode -eq "on") { $env:PS2X_GS_COMPARE = "1" }
    $out = Join-Path $d "round7_selfcheck_$Tag.txt"
    $err = Join-Path $d "round7_selfcheck_$Tag`_stderr.txt"
    Set-Location $sm
    & (Join-Path $sm $Exe) *> $out
    $code = $LASTEXITCODE
    "EXIT=$code" | Add-Content $out
    Write-Host "[reg] $Tag ($CompareMode) exit=$code"
}

foreach ($j in $jobs) { Run-One $j.exe $j.tag "off" }

# dx11_compare selfcheck: off / on 两遍
Run-One "dx11_compare_selfcheck.exe" "dx11_compare_off" "off"
Run-One "dx11_compare_selfcheck.exe" "dx11_compare_on"  "on"
