@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set DX11INC=%ROOT%\ps2xRuntime\src\lib\gs\dx11
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set SMOKE=%ROOT%\dx11_work\03_impl\smoke
set STAGED=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\shaders
set FFMPEG=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK%\um\x64;%SDK%\ucrt\x64

if not exist "%SMOKE%\shaders" mkdir "%SMOKE%\shaders"
copy /y "%STAGED%\*.hlsl" "%SMOKE%\shaders\" >nul

cl /nologo /std:c++20 /EHsc /MD /utf-8 /I "%INC%" /I "%DX11INC%" ^
   /Fe:"%SMOKE%\gs_dx11_q5_compare_test.exe" ^
   /Fo:"%SMOKE%\gs_dx11_q5_compare_test.obj" ^
   "%SMOKE%\gs_dx11_q5_compare_test.cpp" ^
   "%RT_LIB%" d3d11.lib d3dcompiler.lib dxguid.lib "%SDK%\um\x64\OpenGL32.Lib" "%SDK%\um\x64\User32.Lib" "%SDK%\um\x64\Gdi32.Lib" ^
   "%FFMPEG%\avcodec.lib" "%FFMPEG%\avformat.lib" "%FFMPEG%\avutil.lib" "%FFMPEG%\swscale.lib" "%FFMPEG%\swresample.lib"
endlocal
