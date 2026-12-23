# 1) 在独立 build 目录使用 Ninja 配置（先导入 VS2022 x64 编译环境）
$root    = "C:\Users\nb\Desktop\ps2recomp"
$build   = "$root\dx11_work\ninja_build"
$sccache = (Get-Command sccache.exe -ErrorAction Stop).Source

# 导入 VS2022 x64 环境变量（确保 cl.exe / link.exe / Windows SDK 在 PATH）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
cmd /c "`"$vsPath\Common7\Tools\VsDevCmd.bat`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process") }
}

# 2) Configure：独立 ninja_build 目录，不触碰 baseline_build；
#    通过显式传入 CMAKE_C/CXX_COMPILER_LAUNCHER 覆盖 ps2xIOP + ps2xRuntime 全仓
cmake -S $root -B $build -G Ninja `
    -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_C_COMPILER=cl.exe `
    -DCMAKE_CXX_COMPILER=cl.exe `
    -DCMAKE_C_COMPILER_LAUNCHER="$sccache" `
    -DCMAKE_CXX_COMPILER_LAUNCHER="$sccache" `
    -DCMAKE_POLICY_DEFAULT_CMP0141=NEW `
    -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT="Embedded" `
    -DPS2X_ENABLE_SCCACHE=ON `
    -DPS2X_ENABLE_DX11=ON `
    -DPS2X_ENABLE_OPENGL=ON `
    -DPS2X_BUILD_RECOMP=OFF `
    -DPS2X_BUILD_ANALYZER=OFF `
    -DPS2X_BUILD_TEST=OFF `
    -DPS2X_BUILD_STUDIO=OFF

# 3) 只构建目标 exe（2C4T 建议 -j 4）
cmake --build $build --target ps2EntryRunner -j 4