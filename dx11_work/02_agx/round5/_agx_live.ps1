param(
    [Parameter(Mandatory=$true)][string]$N,
    [string]$Resume = "",
    [string]$BodyFile = "",
    [int]$MaxRetries = 8
)
$ErrorActionPreference = "Stop"
$root  = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round5"
$repo  = "C:\Users\nb\Desktop\ps2recomp"
$r4code= Join-Path $repo "dx11_work\02_agx\round4\code\ps2xRuntime"
$live  = Join-Path $root "live"
New-Item -ItemType Directory -Force -Path $live | Out-Null
$agx   = "C:\Users\nb\.local\bin\agx.cmd"

$commonPath = Join-Path $root "_common.md"
$common = if (Test-Path $commonPath) { Get-Content -Raw -Encoding UTF8 $commonPath } else { "" }
if ($BodyFile -ne "") { $bodyName = $BodyFile } else { $bodyName = "body_" + $N + ".md" }
$bodyPath = Join-Path $root $bodyName
$body = Get-Content -Raw -Encoding UTF8 $bodyPath
$suffix = if ($BodyFile -ne "") { "_" + ([IO.Path]::GetFileNameWithoutExtension($bodyName) -replace "body_","") } else { "" }

# 解析 <<<FILE:rel>>> / <<<FILE:r4code/rel>>> 占位符，把原文贴进 prompt
$rx = [regex]'<<<FILE:([^>]+)>>>'
$body = $rx.Replace($body, {
    param($m)
    $rel = $m.Groups[1].Value
    if ($rel.StartsWith("r4code/")) {
        $rel2 = $rel.Substring(7)
        if ($rel2.StartsWith("ps2xRuntime/")) { $rel2 = $rel2.Substring(12) }
        $p = Join-Path $r4code $rel2
    } else {
        $p = Join-Path $repo $rel
    }
    if (Test-Path -LiteralPath $p) {
        $txt = Get-Content -Raw -Encoding UTF8 -LiteralPath $p
        return "`n----- FILE: $rel -----`n" + $txt + "`n----- END FILE -----`n"
    } else {
        return "`n[MISSING FILE: $rel]`n"
    }
})

$promptPath = Join-Path $live ("prompt_" + $N + $suffix + ".md")
$replyPath  = Join-Path $live ("reply_"  + $N + $suffix + ".md")
$errPath    = Join-Path $live ("reply_"  + $suffix + ".err")
$enc = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($promptPath, ($common + "`r`n`r`n" + $body), $enc)

$argList = @("chat", "-m", "neon", "-e", "max", "--mode", "webchannel", "--feature-mode", "remy",
    "--output-format", "text", "--color", "never", "--timeout", "1500", "--markdown", "raw")
if ($Resume -ne "") { $argList += @("-r", $Resume) }
$argList += "-"

$retryLog = Join-Path $root "agx_retry_log.md"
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
        Log-Retry "N=$N attempt=$attempt handshake/empty/1060 errBytes=$($err.Length) replyBytes=$($reply.Length) wait=${wait}s"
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
        Log-Retry "N=$N attempt=$attempt BAD MODEL discarded ($conv) req=$req resp=$resp"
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

$result = "N=$N ok=$ok cfg=$cfgOk model=$modelOk bad=$badModel conv=$conv req=$req resp=$resp tele=$telemetry closed=$closed trunc=$truncated bytes=$($reply.Length)"
[System.IO.File]::WriteAllText((Join-Path $live ("result_" + $N + $suffix + ".txt")), $result, $enc)
