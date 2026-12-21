# 复现 B（DX11=OFF/GL=ON）并把完整 MSBuild 输出落盘，便于定位编译错误。
$ErrorActionPreference = "Continue"
$root = "C:\Users\nb\Desktop\ps2recomp"
$b = "$root\dx11_work\baseline_build"
$log = "$root\dx11_work\03_impl\round2_final_build_b.log"

& cmake -S $root -B $b "-DPS2X_ENABLE_DX11=OFF" "-DPS2X_ENABLE_OPENGL=ON" 2>&1 | Out-File $log -Encoding utf8
& cmake --build $b --config Release --target ps2EntryRunner -- /m:4 2>&1 | Out-File $log -Append -Encoding utf8
$code = $LASTEXITCODE
"B_EXIT=$code" | Out-File $log -Append -Encoding utf8
"$code" | Out-File "$root\dx11_work\03_impl\build_b_exit.txt" -Encoding utf8
