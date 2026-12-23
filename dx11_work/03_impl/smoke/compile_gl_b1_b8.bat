@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set SMOKE=%ROOT%\dx11_work\03_impl\smoke
set FFMPEG=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set SDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0
set INCLUDE=%MSVC%\include;%SDK_INC%\um;%SDK_INC%\ucrt;%SDK_INC%\shared
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK_LIB%\um\x64;%SDK_LIB%\ucrt\x64

cl /nologo /std:c++20 /EHsc /MD /utf-8 /I "%INC%" ^
   /Fo"%SMOKE%\\" /Fe:"%SMOKE%\gl_b1_b8_selfcheck.exe" ^
   "%SMOKE%\gl_b1_b8_selfcheck.cpp" "%SMOKE%\gl_b1_b8_main.cpp" ^
   "%RT_LIB%" "%SDK_LIB%\um\x64\OpenGL32.Lib" "%SDK_LIB%\um\x64\User32.Lib" "%SDK_LIB%\um\x64\Gdi32.Lib" ^
   "%FFMPEG%\avcodec.lib" "%FFMPEG%\avformat.lib" "%FFMPEG%\avutil.lib" "%FFMPEG%\swscale.lib" "%FFMPEG%\swresample.lib"
set RC=%ERRORLEVEL%
endlocal & exit /b %RC%