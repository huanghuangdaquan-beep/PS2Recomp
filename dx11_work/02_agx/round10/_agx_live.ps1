param(
    [Parameter(Mandatory=$true)][string]$N,
    [string]$Resume = "",
    [string]$BodyFile = "",
    [int]$MaxRetries = 8
)
$ErrorActionPreference = "Stop"
$root  = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round10"
$repo  = "C:\Users\nb\Desktop\ps2recomp"
$r4code= Join-Path $repo "dx11_work\02_agx\round5\code\ps2xRuntime"
$live  = Join-Path $root "live"
New-Item -ItemType Directory -Force -Path $live | Out-Null
$agx   = "C:\Users\nb\.local\bin\agx.cmd"

$commonPath = Join-Path $root "_common.md"
$common = if (Test-Path $commonPath) { Get-Content -Raw -Encoding UTF8 $commonPath } else { "" }
if ($BodyFile -ne "") { $bodyName = $BodyFile } else { $bodyName = "body_" + $N + ".md" }
$bodyPath = Join-Path $root $bodyName
$body = Get-Content -Raw -Encoding UTF8 $bodyPath
$suffix = if ($BodyFile -ne "") { "_" + ([IO.Path]::GetFileNameWithoutExtension($bodyName) -replace "body_","") } else { "" }

# 解析 <<<FILE:rel>>> / <<<FILE:r5code/rel>>> 占位符，把原文贴进 prompt
$rx = [regex]'<<<FILE:([^>]+)>>>'
$body = $rx.Replace($body, {
    param($m)
    $rel = $m.Groups[1].Value
    if ($rel.StartsWith("r5code/")) {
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
    # round6 补充：阶段未 COMPLETED 或正文结尾不完整，判截断（围栏/遥测之外的启发式）
    $stageOk = ($reply -match "COMPLETED")
    $bodyNoFooter = [regex]::Replace($reply, '(?m)^(WebChannel 会话已建立|执行阶段:|实际响应模型:|会话坐标:|生成遥测:|模型输出:|\[Agent 状态\]|\[思考\]|\[dt\]).*$', '')
    $bodyNoFooter = $bodyNoFooter.TrimEnd('`', ' ', "`t", "`r", "`n")
    $bodyLines = @($bodyNoFooter -split "`r?`n" | Where-Object { $_.Trim() -ne '' })
    $bodyIncomplete = $false
    if ($bodyLines.Count -gt 0) {
        $last = $bodyLines[-1].Trim()
        if ($last -match '[，,、：:；;（(【[「『—–…]$') { $bodyIncomplete = $true }
        elseif ($last -match '(但|然而|不过|因为|所以|如果|若|则|即以|例如|比如|以及|并且|然后|其中|通过|对于|按照|根据|由于|为了|等|的|地|得|和|与|或|及|之|其|该|本|上|下|中|后|前|时|个|种|项|条|次|帧|页|段|块|位|线|行|列|组|槽|表|层|路|侧|端|点|处|面|名|号|值|码|序|标|记|志|计|数|控|制|状|态|配|置|参|数|开|关|档|位|内|存|缓|冲|队|列|流|水|线|程|序|函|数|方|法|接|口|结|构|成|员|变|量|常|量|类|型|字|段|属|性|引|用|指|针|句|柄|事|件|事|务|回|调|队|列|缓|存|池|槽|位|页|面|扇|区|文|件|目|录|路|径|地|址|偏|移|长|度|大|小|宽|高|深|度|角|度|方|向|位|置|坐|标|距|离|范|围|边|界|框|容|器|区|段|落|间|片|分|连|续|间|断|离|散|碎|片|整|块|全|量|增|量|差|量|余|量|溢|出|回|绕|折|返|退|化|简|单|复|杂|复|用|共|享|独|占|并|发|同|步|异|步|阻|塞|同|序|逆|序|按|序|轮|转|交|替|刷|新|更|新|覆|盖|擦|写|读|写|只|读|绑|定|解|绑|挂|载|摘|载|建|立|销|毁|创|建|释|放|申|请|分|配|回|收|归|还|占|用|预|留|保|留|临|时|永|久|持|久|生|命|周|期|生|成|消|息|完|成|失|败|挂|起|待|命|令|排|队|就|绪|空|闲|忙|碌|在|途|未|完|成|已|完|成|超|时|取|消|放|弃|重|试|退|避|绕|过|跳|过|忽|略|保|守|激|进|开|放|收|紧|宽|松|严|格|宽|松|默|认|显|式|隐|式|动|态|静|态|编|译|运|行|时|期|望|编|码|解|码|打|包|解|包|封|装|拆|包|对|齐|偏|移|补|齐|填|充|截|断|取|整|舍|入|圆|整|向|上|向|下|向|内|向|外)$') { $bodyIncomplete = $true }
        elseif ($last -notmatch '[。.！?！？…」』）)】]\s*$' -and $last -notmatch '^```') { $bodyIncomplete = $true }
    }

    if ($badModel) {
        Log-Retry "N=$N attempt=$attempt BAD MODEL discarded ($conv) req=$req resp=$resp"
        Start-Sleep -Seconds 30
        continue
    }
    $ok = $true
    break
}

$truncated = (-not $closed) -or (-not $telemetry) -or (-not $stageOk) -or $bodyIncomplete
Write-Host "===== RESULT ====="
Write-Host ("attempts_ok=" + $ok)
Write-Host ("config_Neon=" + $cfgOk + "  model_Neon=" + $modelOk + "  badModel=" + $badModel)
Write-Host ("conversationId=" + $conv)
Write-Host ("requestId=" + $req)
Write-Host ("responseId=" + $resp)
Write-Host ("telemetry=" + $telemetry + "  stageOk=" + $stageOk + "  bodyIncomplete=" + $bodyIncomplete + "  fenceCount=" + ([regex]::Matches($reply,'```')).Count + "  closed=" + $closed + "  truncated=" + $truncated)
Write-Host ("replyBytes=" + $reply.Length + "  errBytes=" + $err.Length)
if (-not [string]::IsNullOrWhiteSpace($err)) { Write-Host "---- err ----"; Write-Host $err }

$result = "N=$N ok=$ok cfg=$cfgOk model=$modelOk bad=$badModel conv=$conv req=$req resp=$resp tele=$telemetry closed=$closed stage=$stageOk bodyIncomplete=$bodyIncomplete trunc=$truncated bytes=$($reply.Length)"
[System.IO.File]::WriteAllText((Join-Path $live ("result_" + $N + $suffix + ".txt")), $result, $enc)
