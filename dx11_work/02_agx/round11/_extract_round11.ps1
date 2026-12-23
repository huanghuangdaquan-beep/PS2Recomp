# round6 通用抽取：FILE 围栏 -> codeDir/ps2xRuntime（或 smoke）；其余 ``` 围栏 -> codeDir/patches
# 用法: pwsh -File _extract_round6.ps1 -Replies reply_05_05r.md,reply_05_neon_partial.md -CodeDir code_q5
param(
    [Parameter(Mandatory=$true)][string[]]$Replies,
    [Parameter(Mandatory=$true)][string]$CodeDir,
    [string]$Root = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round11"
)
$live = Join-Path $Root "live"
$code = Join-Path $Root $CodeDir
New-Item -ItemType Directory -Force -Path $code | Out-Null
$pat = Join-Path $code "patches"
New-Item -ItemType Directory -Force -Path $pat | Out-Null

$fileRx = [regex]'=== FILE:\s*([^\n=]+?)\s*===\s*\r?\n'
$fenceRx = [regex]'```(\w*)\r?\n'
$langExt = @{ cmake="cmake"; ps1="ps1"; bat="cmd"; c="c"; cpp="cpp"; h="h"; hlsl="hlsl"; glsl="glsl" }
$manifest = @()
$seq = 0

function Split-Rel([string]$rel) {
    $rel = $rel.Trim()
    $rel = $rel -replace '^ps2xRuntime/',''
    $dirPart = Split-Path $rel -Parent
    $leafRaw = Split-Path $rel -Leaf
    $note = ""
    if ($leafRaw -match '^(.*?)\s*\(([^)]+)\)\s*$') { $leafRaw = $Matches[1].Trim(); $note = ($Matches[2] -replace '\s+','_') }
    $isExt = $rel -match '^\.\./'
    return @{ DirPart=$dirPart; Leaf=$leafRaw; Note=$note; External=$isExt }
}

foreach ($f in $Replies) {
    $fp = Join-Path $live $f
    if (-not (Test-Path $fp)) { continue }
    $text = Get-Content -Raw -Encoding UTF8 $fp

    # 按围栏配对遍历；每个围栏块关联其上方最近、尚未消费的 === FILE: === 头
    $fm = $fileRx.Matches($text)
    $fileQueue = New-Object System.Collections.ArrayList
    foreach ($m in $fm) { [void]$fileQueue.Add($m) }

    $fences = $fenceRx.Matches($text)
    for ($i = 0; $i + 1 -lt $fences.Count; $i += 2) {
        $open = $fences[$i]; $close = $fences[$i+1]
        $lang = $open.Groups[1].Value
        $ext = $langExt[$lang]; if (-not $ext) { $ext = "txt" }
        $body = $text.Substring($open.Index + $open.Length, $close.Index - ($open.Index + $open.Length)).Trim()
        $body = [regex]::Replace($body, '^```[^\n]*\r?\n', '')
        $body = [regex]::Replace($body, '\r?\n```\s*$', '')

        # 消费位于本围栏之前的 FILE 头
        $rel = $null
        while ($fileQueue.Count -gt 0 -and $fileQueue[0].Index -lt $open.Index) {
            $rel = $fileQueue[0].Groups[1].Value
            $fileQueue.RemoveAt(0)
        }

        $before = $text.Substring(0, $open.Index)
        $hl = [regex]::Matches($before, '(?m)^#{1,4}\s+(.+)$')
        $head = ""; if ($hl.Count -gt 0) { $head = $hl[$hl.Count-1].Groups[1].Value.Trim() }

        if ($rel) {
            $norm = Split-Rel $rel
            if ($norm.External) { $outDir = Join-Path $code "smoke" } else {
                $outDir = Join-Path $code "ps2xRuntime"
                if ($norm.DirPart) { $outDir = Join-Path $outDir $norm.DirPart }
            }
            $leaf = $norm.Leaf
            if ($norm.Note -ne "") {
                $base = [IO.Path]::GetFileNameWithoutExtension($leaf); $e2 = [IO.Path]::GetExtension($leaf)
                $leaf = "$base.$($norm.Note)$e2"
            }
            New-Item -ItemType Directory -Force -Path $outDir | Out-Null
            $outPath = Join-Path $outDir $leaf
            if (Test-Path -LiteralPath $outPath) { $outPath = "$outPath.r6" }
            [IO.File]::WriteAllText($outPath, $body, (New-Object System.Text.UTF8Encoding($false)))
            $manifest += ("{0} <- FILE {1} ({2}B)" -f $outPath, $f, $body.Length)
        } else {
            $seq++
            $slug = ($head -replace '[^\w一-龥]+','_' -replace '^_|_$','')
            if ($slug.Length -gt 36) { $slug = $slug.Substring(0,36) }
            $name = ("q_{0:d2}_{1}.{2}" -f $seq, $slug, $ext)
            [IO.File]::WriteAllText((Join-Path $pat $name), $body, (New-Object System.Text.UTF8Encoding($false)))
            $manifest += ("{0} <- inline {1} | {2} | {3}B" -f $name, $f, $head, $body.Length)
        }
    }
}

$manifest | ForEach-Object { Write-Host $_ }
[IO.File]::WriteAllText((Join-Path $code "manifest_extract.txt"), ($manifest -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
