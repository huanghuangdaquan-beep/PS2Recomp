param(
    [int]$MaxAttempts = 20,
    [string]$ResumeId = "c_3f8e1cee3bcf9228"
)
$ErrorActionPreference = "Continue"
$root = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round3"
$retryDir = Join-Path $root "retry"
New-Item -ItemType Directory -Force -Path $retryDir | Out-Null

# 日志文件：已存在则递增后缀，绝不覆盖
$logPath = Join-Path $root "agx_retry_log.md"
$n = 2
while (Test-Path $logPath) { $logPath = Join-Path $root ("agx_retry_log_" + $n + ".md"); $n++ }

$probePath = Join-Path $retryDir "probe.txt"
[System.IO.File]::WriteAllText($probePath, "收到请回复两个字：正常。", (New-Object System.Text.UTF8Encoding($false)))

$agx = "C:\Users\nb\.local\bin\agx.cmd"
$header = @"
# agx 退避重试日志（round3）

- 启动时间: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
- 模板: agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -
- 规则: 奇数尝试新会话，偶数尝试续问 `$ResumeId；间隔 30-60s；出现 Hydrogen/Flash-Lite 判失败；1060 判上游阻断。
- 不删除/不改写既有文件；本日志为新文件。

"@
[System.IO.File]::WriteAllText($logPath, $header, (New-Object System.Text.UTF8Encoding($false)))

function Append-Log([string]$text) {
    Add-Content -Path $logPath -Value $text -Encoding UTF8
}

$success = $false
$successAttempt = 0

for ($i = 1; $i -le $MaxAttempts; $i++) {
    $isResume = ($i % 2 -eq 0)
    $replyPath = Join-Path $retryDir ("probe_{0:d2}.md" -f $i)
    $errPath = Join-Path $retryDir ("probe_{0:d2}.err" -f $i)
    $suffix = 1
    while (Test-Path $replyPath) { $replyPath = Join-Path $retryDir ("probe_{0:d2}_{1}.md" -f $i, $suffix); $errPath = Join-Path $retryDir ("probe_{0:d2}_{1}.err" -f $i, $suffix); $suffix++ }

    $argList = @("chat", "-m", "neon", "-e", "max", "--mode", "webchannel", "--feature-mode", "remy",
        "--output-format", "text", "--color", "never", "--timeout", "1500", "--markdown", "raw")
    if ($isResume) { $argList += @("-r", $ResumeId) }
    $argList += "-"

    $ts = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    $sessionTag = if ($isResume) { "续问 $ResumeId" } else { "新会话" }
    $argLine = ($argList | ForEach-Object { '"' + $_ + '"' }) -join " "
    $cmdLine = '"' + $agx + '" ' + $argLine

    Append-Log ("## 尝试 {0} ({1}) — {2}" -f $i, $ts, $sessionTag)
    Append-Log ("- 命令: `$ $cmdLine < probe.txt")
    Append-Log ("- 回执文件: retry/" + (Split-Path $replyPath -Leaf))

    [System.IO.File]::WriteAllText($replyPath, "", (New-Object System.Text.UTF8Encoding($false)))
    [System.IO.File]::WriteAllText($errPath, "", (New-Object System.Text.UTF8Encoding($false)))

    $inner = '"' + $agx + '" ' + $argLine + ' < "' + $probePath + '" > "' + $replyPath + '" 2> "' + $errPath + '"'
    & cmd.exe /c $inner

    $reply = if (Test-Path $replyPath) { Get-Content -Raw -Encoding UTF8 $replyPath } else { "" }
    $err = if (Test-Path $errPath) { Get-Content -Raw -Encoding UTF8 $errPath } else { "" }

    $is1060 = ($reply -match "1060" -and $reply -match "Precondition")
    $cfgOk = ($reply -match "模型=4 Neon \(pro\)") -or ($reply -match "模型=Neon \(pro\)")
    $bodyNeon = ($reply -match "实际响应模型:\s*Neon")
    $badModel = ($reply -match "Hydrogen|Flash-Lite|flash_lite")
    $conv = [regex]::Match($reply, "conversationId=(c_\S+)").Groups[1].Value
    $req  = [regex]::Match($reply, "requestId=(r_\S+)").Groups[1].Value
    $resp = [regex]::Match($reply, "responseId=(rc_\S+)").Groups[1].Value
    $telemetry = ($reply -match "生成遥测")
    $fences = ([regex]::Matches($reply, '```')).Count
    $closed = ($fences % 2 -eq 0)
    $truncated = (-not $closed) -or (-not $telemetry)
    $replyBytes = $reply.Length

    $excerpt = ($reply -replace "`r?`n", " | ").Trim()
    if ($excerpt.Length -gt 600) { $excerpt = $excerpt.Substring(0, 600) + " …[截断摘录]" }
    Append-Log ("- 回执摘录: " + $(if ($excerpt) { $excerpt } else { "(空)" }))
    if ($err.Trim()) { Append-Log ("- stderr: " + ($err.Trim() -replace "`r?`n", " | ")) }
    Append-Log ("- 坐标: conversationId={0} requestId={1} responseId={2}" -f ($(if($conv){$conv}else{"(空)"})), ($(if($req){$req}else{"(空)"})), ($(if($resp){$resp}else{"(空)"})))
    Append-Log ("- 模型核对: 配置Neon={0} 正文Neon={1} 降级模型={2}; 遥测={3} 代码块闭合={4} 截断={5} 字节={6}" -f $cfgOk, $bodyNeon, $badModel, $telemetry, $closed, $truncated, $replyBytes)

    $judge = ""
    if ($badModel) { $judge = "失败: 命中 Hydrogen/Flash-Lite 降级，丢弃重问" }
    elseif ($is1060) { $judge = "失败: 上游 1060 Precondition check failed" }
    elseif (-not $bodyNeon -and -not $telemetry) { $judge = "失败: 未识别到 Neon 正文/遥测" }
    elseif ([string]::IsNullOrWhiteSpace($reply)) { $judge = "失败: 空回执" }
    else { $judge = "成功: 回执为 Neon，可进入取码" }
    Append-Log ("- 判定: **" + $judge + "**")
    Append-Log ""

    if (-not $is1060 -and -not $badModel -and $bodyNeon -and $telemetry) {
        $success = $true
        $successAttempt = $i
        break
    }

    if ($i -lt $MaxAttempts) {
        $wait = Get-Random -Minimum 30 -Maximum 61
        Append-Log ("- 退避: 等待 ${wait}s 后进行下一次尝试")
        Append-Log ""
        Start-Sleep -Seconds $wait
    }
}

$final = if ($success) { "窗口内第 $successAttempt 次尝试成功（Neon 回执），可进入 20 轮取码。" } else { "窗口用尽（$MaxAttempts 次）仍 1060 / 未取得 Neon 回执。" }
Append-Log ("## 结束: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
Append-Log ("- 结论: " + $final)
Write-Host ("RETRY_DONE success=" + $success + " attempt=" + $successAttempt)
