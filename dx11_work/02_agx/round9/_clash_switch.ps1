$ErrorActionPreference = "Stop"
$o = Get-Content "$env:TEMP\clash_body.json" -Raw -Encoding UTF8 | ConvertFrom-Json

function Send-Pipe([string]$Method, [string]$Path, [string]$BodyText) {
  $pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "verge-mihomo", [System.IO.Pipes.PipeDirection]::InOut)
  $pipe.Connect(5000)
  $sw = New-Object System.IO.StreamWriter($pipe)
  $sw.NewLine = "`r`n"; $sw.AutoFlush = $true
  $req = "$Method $Path HTTP/1.1`r`nHost: localhost`r`nConnection: close`r`n"
  if ($BodyText) { $req += "Content-Length: $($BodyText.Length)`r`nContent-Type: application/json`r`n" }
  $req += "`r`n$BodyText"
  $sw.Write($req)
  $sr = New-Object System.IO.StreamReader($pipe)
  $resp = $sr.ReadToEnd(); $pipe.Close()
  return $resp
}

# 找到主选择组（名字含“节点选择”）与自动选择组（URLTest）
$main = $null; $auto = $null
foreach ($g in $o.proxies.PSObject.Properties) {
  if ($g.Value.type -eq "Selector" -and $g.Name -match "节点选择") { $main = $g }
  if ($g.Value.type -eq "URLTest") { $auto = $g }
}
if (-not $main) { throw "main selector not found" }
Write-Host ("main={0} now={1}" -f $main.Name, $main.Value.now)
if ($auto) { Write-Host ("auto={0} now={1}" -f $auto.Name, $auto.Value.now) }

$target = if ($auto) { $auto.Name } else { $main.Value.now }
$body = '{"name":"' + $target + '"}'
$encGroup = [Uri]::EscapeDataString($main.Name)
$resp = Send-Pipe "PUT" "/proxies/$encGroup/select" $body
Write-Host ("select -> {0} : {1}" -f $target, ($resp -split "`r?`n" | Select-Object -First 1))
