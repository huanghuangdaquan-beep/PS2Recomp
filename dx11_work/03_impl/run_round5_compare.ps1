# run_round5_compare.ps1 — round5 ELF 三后端真机对照（阶段 B 执行）
#
# 用法：
#   pwsh -File dx11_work\03_impl\run_round5_compare.ps1
#   pwsh -File dx11_work\03_impl\run_round5_compare.ps1 -ComparePass
#
# 流程：对 cpu（默认）/ gl / dx11 三个后端分别启动 ps2EntryRunner，传 ELF 路径作为 argv[1]，
# 后台等待超时（默认 75s），超时只结束本次启动的 runner 进程（不碰其他进程）；
# stdout 落盘 round5_elf_compare_<backend>.txt，stderr 落盘 round5_elf_compare_<backend>_stderr.txt。
#
# 约束：不删/不清任何既有文件、缓存、日志；工作目录固定为 exe 所在目录（DLL 与相对 IO 路径依赖）。

[CmdletBinding()]
param(
    [string]$Exe = "C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe",
    [string]$Elf = "C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44",
    [int]$TimeoutSeconds = 75,
    [switch]$ComparePass,
    [string[]]$Only = @(),
    [string]$Prefix = "round5_elf_compare"
)

$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir = $scriptDir

if (-not (Test-Path $Exe)) { throw "runner exe 不存在: $Exe" }
if (-not (Test-Path $Elf)) { throw "ELF 不存在: $Elf" }

$exeDir = Split-Path -Parent $Exe

# 后端 → 后端选择 env 取值（cpu 走默认，不显式设置）
$backends = @(
    @{ Name = "cpu";  Backend = $null },
    @{ Name = "gl";   Backend = "gl" },
    @{ Name = "dx11"; Backend = "dx11" }
)
if ($Only.Count -gt 0) { $backends = $backends | Where-Object { $Only -contains $_.Name } }

function Invoke-OneBackend {
    param([string]$Name, [string]$BackendToken, [switch]$Compare)

    $tag = if ($Compare) { "${Name}_compare" } else { $Name }
    $outFile = Join-Path $outDir "${Prefix}_$tag.txt"
    $errFile = Join-Path $outDir "${Prefix}_${tag}_stderr.txt"

    # 环境块：继承当前环境，仅覆盖后端选择与比对开关
    Remove-Item Env:\PS2X_GS_BACKEND -ErrorAction SilentlyContinue
    Remove-Item Env:\PS2X_GS_COMPARE -ErrorAction SilentlyContinue
    if ($BackendToken) { $env:PS2X_GS_BACKEND = $BackendToken }
    if ($Compare) { $env:PS2X_GS_COMPARE = "1" }

    $argList = "`"$Elf`""
    $proc = Start-Process -FilePath $Exe -ArgumentList $argList -WorkingDirectory $exeDir `
        -RedirectStandardOutput $outFile -RedirectStandardError $errFile -PassThru -NoNewWindow

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $exited = $proc.WaitForExit($TimeoutSeconds * 1000)
    $timedOut = $false
    if (-not $exited) {
        $timedOut = $true
        try { $proc.Kill() } catch { }
        $proc.WaitForExit(3000) | Out-Null
    }
    $code = $proc.HasExited ? $proc.ExitCode : -1
    $sw.Stop()

    $stdout = ""
    $stderr = ""
    if (Test-Path $outFile) { $stdout = Get-Content $outFile -Raw }
    if (Test-Path $errFile) { $stderr = Get-Content $errFile -Raw }

    $header = @(
        "=== round5 ELF compare: backend=$Name$($(if ($BackendToken) { " (PS2X_GS_BACKEND=$BackendToken)" } else { " (default CPU)" } )) ===",
        "exe        : $Exe",
        "elf        : $Elf",
        "compare    : $([bool]$Compare)",
        "timeout    : ${TimeoutSeconds}s",
        "elapsed    : $([math]::Round($sw.Elapsed.TotalSeconds, 2)) s",
        "exit code  : $code",
        "timed out  : $timedOut",
        "------------------------------------------------------------"
    )
    $report = @($header)
    if ($stdout) { $report += "----- stdout -----", $stdout } else { $report += "----- stdout -----", "(空)" }
    if ($stderr) { $report += "----- stderr -----", $stderr }
    $report | Out-File -FilePath $outFile -Encoding utf8

    Write-Host ("[compare] {0,-6} exit={1} timeout={2} elapsed={3:N2}s -> {4}" -f $Name, $code, $timedOut, $sw.Elapsed.TotalSeconds, (Split-Path -Leaf $outFile))
}

foreach ($b in $backends) {
    Invoke-OneBackend -Name $b.Name -BackendToken $b.Backend -Compare:$ComparePass
}
