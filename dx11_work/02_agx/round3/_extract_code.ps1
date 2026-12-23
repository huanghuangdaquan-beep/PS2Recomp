param(
    [Parameter(Mandatory=$true)][string]$N,
    [string]$CodeRoot = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round3\code\ps2xRuntime",
    [switch]$Force
)
$ErrorActionPreference = "Stop"
$live = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round3\live"
$replyPath = Join-Path $live ("reply_" + $N + ".md")
$lines = Get-Content -Encoding UTF8 $replyPath

# 定位 FILE 标记
$markers = @()
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^=== FILE:\s*(.+?)\s*===\s*$') {
        $markers += [pscustomobject]@{ Line = $i; Path = $Matches[1].Trim() }
    }
}

$written = @()
for ($m = 0; $m -lt $markers.Count; $m++) {
    $start = $markers[$m].Line
    $end = if ($m + 1 -lt $markers.Count) { $markers[$m+1].Line } else { $lines.Count }
    $rel = $markers[$m].Path
    # 取标记之后第一个代码围栏
    $fenceStart = -1
    for ($j = $start + 1; $j -lt $end; $j++) {
        if ($lines[$j] -match '^\s*```') { $fenceStart = $j; break }
    }
    if ($fenceStart -lt 0) {
        $written += [pscustomobject]@{ Rel = $rel; Status = "无代码围栏/仅片段"; Lines = 0; Bytes = 0 }
        continue
    }
    $fenceEnd = -1
    for ($j = $fenceStart + 1; $j -lt $end; $j++) {
        if ($lines[$j] -match '^\s*```') { $fenceEnd = $j; break }
    }
    $closed = ($fenceEnd -ge 0)
    if (-not $closed) { $fenceEnd = $end - 1 }
    $last = if ($closed) { $fenceEnd - 1 } else { $fenceEnd }
    $body = $lines[($fenceStart + 1)..$last] -join "`r`n"
    $target = Join-Path $CodeRoot $rel
    $targetDir = Split-Path $target -Parent
    New-Item -ItemType Directory -Force -Path $targetDir | Out-Null
    # 不覆盖既有落盘文件：已存在则加轮次后缀
    if ((Test-Path $target) -and (-not $Force)) {
        $alt = [System.IO.Path]::ChangeExtension($target, ".r" + $N + [System.IO.Path]::GetExtension($target))
        [System.IO.File]::WriteAllText($alt, $body, (New-Object System.Text.UTF8Encoding($false)))
        $written += [pscustomobject]@{ Rel = $rel; Status = "已存在→另存 " + (Split-Path $alt -Leaf); Lines = ($body -split "`r`n").Count; Bytes = $body.Length }
    } else {
        [System.IO.File]::WriteAllText($target, $body, (New-Object System.Text.UTF8Encoding($false)))
        $status = if ($closed) { "完整" } else { "截断/围栏未闭合" }
        $written += [pscustomobject]@{ Rel = $rel; Status = $status; Lines = ($body -split "`r`n").Count; Bytes = $body.Length }
    }
}

Write-Host "===== EXTRACT N=$N ====="
foreach ($w in $written) {
    Write-Host ("{0} | {1} | {2} 行 | {3} B" -f $w.Status, $w.Rel, $w.Lines, $w.Bytes)
}
$written | ConvertTo-Json | Set-Content -Encoding UTF8 (Join-Path $live ("extract_" + $N + ".json"))
