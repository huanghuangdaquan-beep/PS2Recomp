param(
  [string]$Method = "GET",
  [string]$Path = "/proxies",
  [string]$Body = ""
)
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "verge-mihomo", [System.IO.Pipes.PipeDirection]::InOut)
$pipe.Connect(5000)
$sw = New-Object System.IO.StreamWriter($pipe)
$sw.NewLine = "`r`n"; $sw.AutoFlush = $true
$req = "$Method $Path HTTP/1.1`r`nHost: localhost`r`nConnection: close`r`n"
if ($Body) { $req += "Content-Length: $($Body.Length)`r`nContent-Type: application/json`r`n" }
$req += "`r`n$Body"
$sw.Write($req)

$ms = New-Object System.IO.MemoryStream
$pipe.CopyTo($ms)
$pipe.Close()
$raw = $ms.ToArray()

# 找头/体分隔 \r\n\r\n（字节）
$sep = [byte[]](13,10,13,10)
$idx = -1
for ($i = 0; $i -le $raw.Length - 4; $i++) {
  if ($raw[$i] -eq 13 -and $raw[$i+1] -eq 10 -and $raw[$i+2] -eq 13 -and $raw[$i+3] -eq 10) { $idx = $i; break }
}
$headers = [System.Text.Encoding]::ASCII.GetString($raw, 0, $idx)
$bodyBytes = New-Object System.IO.MemoryStream
$pos = $idx + 4
if ($headers -match "(?i)chunked") {
  while ($pos -lt $raw.Length) {
    $nl = $pos
    while ($nl -lt $raw.Length -and -not ($raw[$nl] -eq 13 -and $raw[$nl+1] -eq 10)) { $nl++ }
    $sizeLine = [System.Text.Encoding]::ASCII.GetString($raw, $pos, $nl - $pos).Trim()
    if ($sizeLine -eq "") { $pos = $nl + 2; continue }
    $size = [Convert]::ToInt32($sizeLine, 16)
    if ($size -eq 0) { break }
    $start = $nl + 2
    $take = [Math]::Min($size, $raw.Length - $start)
    $bodyBytes.Write($raw, $start, $take)
    $pos = $start + $size + 2
  }
} else {
  $bodyBytes.Write($raw, $pos, $raw.Length - $pos)
}
$bodyArr = $bodyBytes.ToArray()
[System.IO.File]::WriteAllBytes("$env:TEMP\clash_body.json", $bodyArr)
$text = [System.Text.Encoding]::UTF8.GetString($bodyArr)
Write-Output $text
