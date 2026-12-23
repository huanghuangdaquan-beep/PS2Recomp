$ErrorActionPreference = "Stop"
$r8 = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round8"
$reply = Get-Content -Raw -Encoding UTF8 (Join-Path $r8 "live\reply_03_03r.md")
$patch = Get-Content -Raw -Encoding UTF8 (Join-Path $r8 "code_q3\patches\q_01_1_src_lib_recomp_feedback_cpp_截断尾部补全.cpp")

# 03r 从 FILE 围栏后的代码注释开始；在第二个 isActionRequiresRestart 定义处截断（03r 尾部不完整，由 patch 权威补齐）
$cutMarker = "bool RecompFeedbackEngine::isActionRequiresRestart"
$fileHeader = "=== FILE: src/lib/recomp_feedback.cpp ==="
$hdrIdx = $reply.IndexOf($fileHeader)
$afterHdr = $reply.Substring($hdrIdx + $fileHeader.Length)
$cutRel = $afterHdr.IndexOf($cutMarker)
if ($cutRel -lt 0) { throw "cut marker not found" }
$fenceOpen = $afterHdr.IndexOf("```cpp")
$bodyStart = $afterHdr.IndexOf("`n", $fenceOpen) + 1
$bodyPart = $afterHdr.Substring($bodyStart, $cutRel - $bodyStart)
$bodyPart = $bodyPart.TrimEnd()

# patch 去掉首行注释说明（落点说明），保留代码直到文件末尾
$patchLines = $patch -split "`r?`n"
$codeStart = 0
for ($i = 0; $i -lt $patchLines.Count; $i++) {
    if ($patchLines[$i] -match '^\s*bool\s+RecompFeedbackEngine::isActionRequiresRestart') { $codeStart = $i; break }
}
$patchBody = ($patchLines[$codeStart..($patchLines.Count-1)] -join "`r`n").TrimEnd()

$out = $bodyPart + "`r`n`r`n" + $patchBody + "`r`n"
$outDir = Join-Path $r8 "code_q3\ps2xRuntime\src\lib"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$outPath = Join-Path $outDir "recomp_feedback.cpp"
[IO.File]::WriteAllText($outPath, $out, (New-Object System.Text.UTF8Encoding($false)))
"assembled recomp_feedback.cpp bytes=$((Get-Item $outPath).Length)"
