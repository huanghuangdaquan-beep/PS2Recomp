param(
  [string]$Method = "GET",
  [string]$Path = "/proxies",
  [string]$Body = ""
)
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "verge-mihomo", [System.IO.Pipes.PipeDirection]::InOut)
$pipe.Connect(5000)
$sw = New-Object System.IO.StreamWriter($pipe)
$sw.NewLine = "`r`n"
$sw.AutoFlush = $true
$req = "$Method $Path HTTP/1.1`r`nHost: localhost`r`nConnection: close`r`n"
if ($Body) { $req += "Content-Length: $($Body.Length)`r`nContent-Type: application/json`r`n" }
$req += "`r`n$Body"
$sw.Write($req)
$sr = New-Object System.IO.StreamReader($pipe)
$out = $sr.ReadToEnd()
$pipe.Close()
$out
