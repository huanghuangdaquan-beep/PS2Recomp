@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set FFMPEG=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin
set FFMPEG_INC=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\include
set SMOKE=%ROOT%\dx11_work\03_impl\smoke
set RUNTIME_BIN=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release
set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK%\um\x64;%SDK%\ucrt\x64
cl /nologo /std:c++20 /EHsc /MD /utf-8 /DPS2X_HAS_FFMPEG=1 /I "%INC%" /I "%FFMPEG_INC%" ^
   /Fe:"%RUNTIME_BIN%\round11b_mpeg_zero_copy_selfcheck.exe" ^
   /Fo:"%SMOKE%\round11b_mpeg_zero_copy_selfcheck.obj" ^
   "%SMOKE%\round11b_mpeg_zero_copy_selfcheck.cpp" ^
   "%RT_LIB%" ^
   "%FFMPEG%\avcodec.lib" "%FFMPEG%\avformat.lib" "%FFMPEG%\avutil.lib" ^
   "%FFMPEG%\swscale.lib" "%FFMPEG%\swresample.lib"
endlocal
