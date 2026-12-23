@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set FFMPEG_ROOT=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external
set FFMPEG_INC=%FFMPEG_ROOT%\include
set FFMPEG_BIN=%FFMPEG_ROOT%\bin
set SMOKE=%ROOT%\dx11_work\03_impl\smoke

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK%\um\x64;%SDK%\ucrt\x64

echo [1/2] Building Layer 1 offline test (no FFmpeg dependency)...
cl /nologo /std:c++20 /EHsc /MD /utf-8 /DPS2X_MPEG_AB_OFFLINE_ONLY=1 ^
   /Fe:"%SMOKE%\test_mpeg_zero_copy_ab_offline.exe" ^
   /Fo:"%SMOKE%\test_mpeg_zero_copy_ab_offline.obj" ^
   "%SMOKE%\test_mpeg_zero_copy_ab.cpp"
if errorlevel 1 exit /b %errorlevel%

echo [2/2] Building Layer 2 FFmpeg integration A/B test...
cl /nologo /std:c++20 /EHsc /MD /utf-8 /DPS2X_HAS_FFMPEG=1 ^
   /I "%INC%" /I "%FFMPEG_INC%" ^
   /Fe:"%SMOKE%\test_mpeg_zero_copy_ab.exe" ^
   /Fo:"%SMOKE%\test_mpeg_zero_copy_ab.obj" ^
   "%SMOKE%\test_mpeg_zero_copy_ab.cpp" ^
   "%RT_LIB%" ^
   "%FFMPEG_BIN%\avcodec.lib" "%FFMPEG_BIN%\avformat.lib" "%FFMPEG_BIN%\avutil.lib" ^
   "%FFMPEG_BIN%\swscale.lib" "%FFMPEG_BIN%\swresample.lib"
endlocal
