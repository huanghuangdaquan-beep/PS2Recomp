$f = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round8\code_q3\ps2xRuntime\src\lib\recomp_feedback.cpp"
$c = Get-Content -Raw -Encoding UTF8 $f
$open = [regex]::Matches($c, '\{').Count
$close = [regex]::Matches($c, '\}').Count
$def = [regex]::Matches($c, 'isActionRequiresRestart').Count
$ns = [regex]::Matches($c, 'namespace ps2x::feedback').Count
Write-Host "braces=$open/$close defs=$def namespaceOpen=$ns"
Get-Content $f -Encoding UTF8 | Select-Object -Last 6
