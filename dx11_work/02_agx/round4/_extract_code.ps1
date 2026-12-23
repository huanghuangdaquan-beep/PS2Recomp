# 从 live/reply_*.md 抽取 === FILE: === 代码块到 code/ps2xRuntime/（碰撞存 .r<NN>）
param([string]$Root = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round4")
$live = Join-Path $Root "live"
$code = Join-Path $Root "code"
New-Item -ItemType Directory -Force -Path $code | Out-Null

$replies = Get-ChildItem $live -Filter "reply_*.md" | Sort-Object Name
$rx = [regex]'=== FILE:\s*([^\n=]+?)\s*===\s*\n'
$manifest = @()

function Split-Rel([string]$rel) {
    $rel = $rel.Trim()
    $rel = $rel -replace '^ps2xRuntime/',''
    $dirPart = Split-Path $rel -Parent
    $leafRaw = Split-Path $rel -Leaf
    $note = ""
    if ($leafRaw -match '^(.*?)\s*\(([^)]+)\)\s*$') {
        $leafRaw = $Matches[1].Trim()
        $note = ($Matches[2] -replace '\s+','_')
    }
    $isExternal = $rel -match '^\.\./'
    return @{ DirPart = $dirPart; Leaf = $leafRaw; Note = $note; External = $isExternal }
}

foreach ($f in $replies) {
    $text = Get-Content -Raw -Encoding UTF8 $f.FullName
    $matches = $rx.Matches($text)
    for ($i = 0; $i -lt $matches.Count; $i++) {
        $m = $matches[$i]
        $norm = Split-Rel $m.Groups[1].Value
        $start = $m.Index + $m.Length
        $end = if ($i + 1 -lt $matches.Count) { $matches[$i+1].Index } else { $text.Length }
        $body = $text.Substring($start, $end - $start).Trim()
        $body = [regex]::Replace($body, '^```[^\n]*\n', '')
        $body = [regex]::Replace($body, '\n```\s*$', '')

        if ($norm.External) {
            $outDir = Join-Path $code "smoke"
        } else {
            $outDir = Join-Path $code "ps2xRuntime"
            if ($norm.DirPart) { $outDir = Join-Path $outDir $norm.DirPart }
        }
        $leaf = $norm.Leaf
        if ($norm.Note -ne "") {
            $base = [IO.Path]::GetFileNameWithoutExtension($leaf)
            $ext = [IO.Path]::GetExtension($leaf)
            $leaf = "$base.$($norm.Note)$ext"
        }
        $outPath = Join-Path $outDir $leaf
        New-Item -ItemType Directory -Force -Path (Split-Path $outPath -Parent) | Out-Null
        if (Test-Path -LiteralPath $outPath) {
            $tag = $f.BaseName -replace 'reply_',''
            $outPath = "$outPath.r$tag"
        }
        $enc = New-Object System.Text.UTF8Encoding($false)
        [System.IO.File]::WriteAllText($outPath, $body, $enc)
        $manifest += ("{0} <- {1}  ({2}B)" -f $outPath, $f.Name, $body.Length)
    }
}
$manifest | ForEach-Object { Write-Host $_ }
[System.IO.File]::WriteAllText((Join-Path $code "manifest_extract.txt"), ($manifest -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
