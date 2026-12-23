$group = "🚀 节点选择"
$node = "🇮🇩印尼-M(通用)"
$encG = [Uri]::EscapeDataString($group)
$body = '{"name":"' + $node + '"}'

$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "verge-mihomo", [System.IO.Pipes.PipeDirection]::InOut)
$pipe.Connect(5000)
$sw = New-Object System.IO.StreamWriter($pipe)
$sw.NewLine = "`r`n"; $sw.AutoFlush = $true
$req = "PUT /proxies/$encG/select HTTP/1.1`r`nHost: localhost`r`nConnection: close`r`nContent-Length: $($body.Length)`r`nContent-Type: application/json`r`n`r`n$body"
$sw.Write($req)
$sr = New-Object System.IO.StreamReader($pipe)
$resp = $sr.ReadToEnd(); $pipe.Close()
Write-Output $resp
