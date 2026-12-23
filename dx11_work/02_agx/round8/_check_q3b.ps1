$d = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round8\code_q3\ps2xRuntime"
$h = Get-Content "$d\include\runtime\recomp_feedback.h" -Raw -Encoding UTF8
$c = Get-Content "$d\src\lib\recomp_feedback.cpp" -Raw -Encoding UTF8
$defs = [regex]::Matches($c, 'RecompFeedbackEngine::(\w+)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
foreach ($m in $defs) {
    if ($h -notmatch [regex]::Escape($m)) { "MISSING in header: $m" }
}
Write-Host "cpp defs=$($defs.Count)"
# 反向：header 中声明的引擎方法（去掉回调/类型名）粗查
$hdrMethods = [regex]::Matches($h, '(?m)^\s{4}(\w+)\s*\(') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
foreach ($m in $hdrMethods) {
    if ($m -in @('TryPush','TryPop','ClearOnSingleThread','operator==')) { continue }
    if ($c -notmatch [regex]::Escape("RecompFeedbackEngine::$m")) { "MISSING cpp: $m" }
}
Write-Host "hdr methods=$($hdrMethods.Count)"
