param(
    [string]$Reply,
    [string]$OutDir,
    [string]$Root = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round6"
)
$fp = Join-Path $Root "live\$Reply"
$text = Get-Content -Raw -Encoding UTF8 $fp
$fileRx = [regex]'=== FILE:\s*([^\n=]+?)\s*===\s*\r?\n'
$fm = $fileRx.Matches($text)
for ($i = 0; $i -lt $fm.Count; $i++) {
    $m = $fm[$i]
    $rel = $m.Groups[1].Value.Trim() -replace '^ps2xRuntime/',''
    $start = $m.Index + $m.Length
    $end = if ($i + 1 -lt $fm.Count) { $fm[$i+1].Index } else { $text.Length }
    $body = $text.Substring($start, $end - $start).Trim()
    $body = [regex]::Replace($body, '^```[^\n]*\r?\n','')
    $body = [regex]::Replace($body, '\r?\n```\s*$','')
    $leaf = Split-Path $rel -Leaf
    $dir = Split-Path $rel -Parent
    $outDir = Join-Path $OutDir "ps2xRuntime"
    if ($dir) { $outDir = Join-Path $outDir $dir }
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $out = Join-Path $outDir $leaf
    if (Test-Path -LiteralPath $out) { $out = "$out.frag" }
    [IO.File]::WriteAllText($out, $body, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "$out ($($body.Length)B)"
}
