@echo off
setlocal
set ROOT=C:\Users\nb\Desktop\ps2recomp
set SMOKE=%ROOT%\dx11_work\03_impl\smoke
set REL=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release

:: headless 自检链接了 FFmpeg import lib；运行时需能找到 avcodec/avutil/... 等 DLL。
set PATH=%REL%;%PATH%

"%SMOKE%\ee_table_selfcheck.exe"
"%SMOKE%\vu_headless_selfcheck.exe"
endlocal
