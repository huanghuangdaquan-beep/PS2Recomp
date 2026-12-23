param(
    [string]$Resume = "",
    [int]$MaxRetries = 8
)
$ErrorActionPreference = "Stop"
$repo = "C:\Users\nb\Desktop\ps2recomp"
$dir  = Join-Path $repo "dx11_work\03_impl\agx_review"
$agx  = "C:\Users\nb\.local\bin\agx.cmd"
$enc  = New-Object System.Text.UTF8Encoding($false)

$promptPath = Join-Path $dir "round7_prompt.md"
$suffix = if ($Resume -ne "") { "_02r" } else { "" }
$replyPath  = Join-Path $dir ("round7_reply" + $suffix + ".md")
$errPath    = Join-Path $dir ("round7_reply" + $suffix + ".err")
$resultPath = Join-Path $dir ("round7_result" + $suffix + ".txt")

$argList = @("chat", "-m", "neon", "-e", "max", "--mode", "webchannel", "--feature-mode", "remy",
    "--output-format", "text", "--color", "never", "--timeout", "1500", "--markdown", "raw")
if ($Resume -ne "") { $argList += @("-r", $Resume) }
$argList += "-"

$retryLog = Join-Path $dir "round7_agx_retry_log.md"
function Log-Retry([string]$line) {
    $ts = Get-Date -Format "yyyy-MM-dd HH:mm:ss"
    [System.IO.File]::AppendAllText($retryLog, "[$ts] $line`r`n", $enc)
}

$ok = $false; $cfgOk = $false; $modelOk = $false; $badModel = $false
$conv = ""; $req = ""; $resp = ""; $telemetry = $false; $closed = $true; $reply = ""; $err = ""
for ($attempt = 1; $attempt -le $MaxRetries; $attempt++) {
    [System.IO.File]::WriteAllText($replyPath, "", $enc)
    [System.IO.File]::WriteAllText($errPath, "", $enc)
    $argLine = ($argList | ForEach-Object { '"' + $_ + '"' }) -join " "
    $inner = '"' + $agx + '" ' + $argLine + ' < "' + $promptPath + '" > "' + $replyPath + '" 2> "' + $errPath + '"'
    Write-Host ("[attempt " + $attempt + "] " + $inner)
    & cmd.exe /c $inner
    $reply = if (Test-Path $replyPath) { Get-Content -Raw -Encoding UTF8 $replyPath } else { "" }
    $err   = if (Test-Path $errPath)   { Get-Content -Raw -Encoding UTF8 $errPath } else { "" }

    $handshakeFail = ($err -match "curl: \(35\)" -or [string]::IsNullOrWhiteSpace($reply) -or
                      $reply -match "Precondition check failed|code=1060|执行阶段: FAILED")
    if ($handshakeFail) {
        $wait = 30 + $attempt * 4
        Log-Retry "attempt=$attempt handshake/empty/1060 errBytes=$($err.Length) replyBytes=$($reply.Length) wait=${wait}s"
        Write-Host "[attempt $attempt] wait ${wait}s..."
        Start-Sleep -Seconds $wait
        continue
    }

    $cfgOk = ($reply -match "模型=4 Neon \(pro\)") -or ($reply -match "模型=Neon \(pro\)") -or ($reply -match "Neon High")
    $modelOk = ($reply -match "实际响应模型:\s*Neon")
    $badModel = ($reply -match "Hydrogen|Flash-Lite|flash_lite")
    $conv = [regex]::Match($reply, "conversationId=(c_\S+)").Groups[1].Value
    $req  = [regex]::Match($reply, "requestId=(r_\S+)").Groups[1].Value
    $resp = [regex]::Match($reply, "responseId=(rc_\S+)").Groups[1].Value
    $telemetry = ($reply -match "生成遥测")
    $fences = ([regex]::Matches($reply, '```')).Count
    $closed = ($fences % 2 -eq 0)

    if ($badModel) {
        Log-Retry "attempt=$attempt BAD MODEL discarded ($conv) req=$req resp=$resp"
        Start-Sleep -Seconds 30
        continue
    }
    $ok = $true
    break
}

$truncated = (-not $closed) -or (-not $telemetry)
Write-Host "===== RESULT ====="
Write-Host ("attempts_ok=" + $ok)
Write-Host ("config_Neon=" + $cfgOk + "  model_Neon=" + $modelOk + "  badModel=" + $badModel)
Write-Host ("conversationId=" + $conv)
Write-Host ("requestId=" + $req)
Write-Host ("responseId=" + $resp)
Write-Host ("telemetry=" + $telemetry + "  fenceCount=" + ([regex]::Matches($reply,'```')).Count + "  closed=" + $closed + "  truncated=" + $truncated)
Write-Host ("replyBytes=" + $reply.Length + "  errBytes=" + $err.Length)
if (-not [string]::IsNullOrWhiteSpace($err)) { Write-Host "---- err ----"; Write-Host $err }

$result = "ok=$ok cfg=$cfgOk model=$modelOk bad=$badModel conv=$conv req=$req resp=$resp tele=$telemetry closed=$closed trunc=$truncated bytes=$($reply.Length)"
[System.IO.File]::WriteAllText($resultPath, $result, $enc)
