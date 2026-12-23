$d = "C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round8"
foreach ($q in 1..6) {
    $f = Get-ChildItem -Recurse "$d\code_q$q" -File
    Write-Host "code_q${q}: $($f.Count) files"
}
Write-Host ("summary bytes=" + (Get-Item "$d\round8_summary.md").Length)
