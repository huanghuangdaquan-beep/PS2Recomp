param(
    [Parameter(Mandatory=$true)][string]$N,
    [string]$Resume = ""
)
$ErrorActionPreference = "Stop"
$root = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round3"
$agx = "C:\Users\nb\.local\bin\agx.cmd"
$common = Get-Content -Raw -Encoding UTF8 (Join-Path $root "_common.md")
$body = Get-Content -Raw -Encoding UTF8 (Join-Path $root ("body_" + $N + ".md"))
$promptPath = Join-Path $root ("prompt_" + $N + ".md")
$replyPath  = Join-Path $root ("reply_" + $N + ".md")
$errPath    = Join-Path $root ("reply_" + $N + ".err")
[System.IO.File]::WriteAllText($promptPath, ($common + "`r`n`r`n" + $body), (New-Object System.Text.UTF8Encoding($false)))

$argList = @("chat", "-m", "neon", "-e", "max", "--mode", "webchannel", "--feature-mode", "remy",
    "--output-format", "text", "--color", "never", "--timeout", "1500", "--markdown", "raw")
if ($Resume -ne "") { $argList += @("-r", $Resume) }
$argList += "-"

$ok = $false
for ($attempt = 1; $attempt -le 3; $attempt++) {
    # 硬性要求：不删除任何既有文件；cmd '>' 重定向会自行截断本脚本上一轮生成的 reply/err。
    [System.IO.File]::WriteAllText($replyPath, "", (New-Object System.Text.UTF8Encoding($false)))
    [System.IO.File]::WriteAllText($errPath, "", (New-Object System.Text.UTF8Encoding($false)))
    $argLine = ($argList | ForEach-Object { '"' + $_ + '"' }) -join " "
    $inner = '"' + $agx + '" ' + $argLine + ' < "' + $promptPath + '" > "' + $replyPath + '" 2> "' + $errPath + '"'
    Write-Host ("[attempt " + $attempt + "] cmd /c " + $inner)
    & cmd.exe /c $inner
    $err = if (Test-Path $errPath) { Get-Content -Raw -Encoding UTF8 $errPath } else { "" }
    $reply = if (Test-Path $replyPath) { Get-Content -Raw -Encoding UTF8 $replyPath } else { "" }
    if ($err -match "curl: \(35\)" -or [string]::IsNullOrWhiteSpace($reply) -or $reply -match "Precondition check failed|code=1060|执行阶段: FAILED") {
        Write-Host "[attempt $attempt] handshake/empty, wait 10s..."
        Start-Sleep -Seconds 10
        continue
    }
    $ok = $true
    break
}

$reply = if (Test-Path $replyPath) { Get-Content -Raw -Encoding UTF8 $replyPath } else { "" }
$err = if (Test-Path $errPath) { Get-Content -Raw -Encoding UTF8 $errPath } else { "" }

$cfgOk = ($reply -match "模型=4 Neon \(pro\)")
$modelOk = ($reply -match "实际响应模型:\s*Neon")
$badModel = ($reply -match "Hydrogen|Flash-Lite|flash_lite")
$conv = [regex]::Match($reply, "conversationId=(c_\S+)").Groups[1].Value
$req  = [regex]::Match($reply, "requestId=(r_\S+)").Groups[1].Value
$resp = [regex]::Match($reply, "responseId=(rc_\S+)").Groups[1].Value
$telemetry = ($reply -match "生成遥测")
$fences = ([regex]::Matches($reply, '```')).Count
$closed = ($fences % 2 -eq 0)
$truncated = (-not $closed) -or (-not $telemetry)

Write-Host "===== RESULT ====="
Write-Host ("attempts_ok=" + $ok)
Write-Host ("config_4Neon=" + $cfgOk + "  model_Neon=" + $modelOk + "  badModel=" + $badModel)
Write-Host ("conversationId=" + $conv)
Write-Host ("requestId=" + $req)
Write-Host ("responseId=" + $resp)
Write-Host ("telemetry=" + $telemetry + "  fenceCount=" + $fences + "  closed=" + $closed + "  truncated=" + $truncated)
Write-Host ("replyBytes=" + $reply.Length + "  errBytes=" + $err.Length)
if (-not [string]::IsNullOrWhiteSpace($err)) { Write-Host "---- err ----"; Write-Host $err }
