$root = "C:\Users\nb\Desktop\ps2recomp"
$b    = "$root\dx11_work\baseline_build"
$shimDir = "$root\dx11_work\03_impl"

# 锁定真实 cl.exe 绝对路径（可通过 vswhere 自动获取，避免硬编码版本号）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcVer   = (Get-Content "$vsPath\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt").Trim()
$env:PS2X_REAL_CL_EXE = "$vsPath\VC\Tools\MSVC\$vcVer\bin\Hostx64\x64\cl.exe"

cmake --build $b --config Release --target ps2EntryRunner -- `
    /m:4 `
    /p:CLToolExe=launch-cl.cmd `
    /p:CLToolPath="$shimDir" `
    /p:TrackFileAccess=false