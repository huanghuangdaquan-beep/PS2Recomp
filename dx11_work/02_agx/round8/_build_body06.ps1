$ErrorActionPreference = "Stop"
$root = "C:\Users\nb\Desktop\ps2recomp"
$r8   = Join-Path $root "dx11_work\02_agx\round8"
$body = Get-Content -Raw -Encoding UTF8 (Join-Path $r8 "body_06.md")

# 去掉末尾占位 FILE 块章节
$body = [regex]::Replace($body, '(?ms)\r?\n## 现状源码与参考件 FILE 块\s*\r?\n.*$', "`r`n")

$srcs = @(
    @{ Rel = "ps2xRuntime/cmake/ReleaseMode.cmake"; Lang = "cmake" },
    @{ Rel = "dx11_work/03_impl/dev_build_ninja.ps1"; Lang = "ps1" },
    @{ Rel = "ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h"; Lang = "cpp" },
    @{ Rel = "ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp"; Lang = "cpp" }
)

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("## 现状源码（贴入供核对，禁止照抄）")
foreach ($s in $srcs) {
    $fp = Join-Path $root ($s.Rel -replace '/', '\')
    $content = Get-Content -Raw -Encoding UTF8 $fp
    [void]$sb.AppendLine("### $($s.Rel)")
    [void]$sb.AppendLine("````$($s.Lang)")
    [void]$sb.AppendLine($content.TrimEnd())
    [void]$sb.AppendLine("````")
    [void]$sb.AppendLine("")
}

$out = $body.TrimEnd() + "`r`n`r`n" + $sb.ToString()
[IO.File]::WriteAllText((Join-Path $r8 "body_06.md"), $out, (New-Object System.Text.UTF8Encoding($false)))
"body_06.md bytes=$((Get-Item (Join-Path $r8 'body_06.md')).Length)"
