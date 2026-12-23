@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set INC_IOP=%ROOT%\ps2xIOP\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set IOP_LIB=%ROOT%\dx11_work\baseline_build\ps2xIOP\Release\ps2_iop.lib
set RAYLIB_LIB=%ROOT%\dx11_work\baseline_build\_deps\raylib-build\raylib\Release\raylib.lib
set FFMPEG_BIN=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin
set SMOKE=%ROOT%\dx11_work\03_impl\smoke

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set SDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0
set INCLUDE=%MSVC%\include;%SDK_INC%\um;%SDK_INC%\ucrt;%SDK_INC%\shared
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK_LIB%\um\x64;%SDK_LIB%\ucrt\x64

cl /nologo /std:c++20 /EHsc /MD /utf-8 /I "%INC%" /I "%INC_IOP%" ^
   /Fe:"%SMOKE%\ee_table_selfcheck.exe" ^
   /Fo:"%SMOKE%\ee_table_selfcheck.obj" ^
   "%SMOKE%\ee_table_selfcheck.cpp" ^
   "%RT_LIB%" "%IOP_LIB%" "%RAYLIB_LIB%" ^
   "%FFMPEG_BIN%\swscale.lib" "%FFMPEG_BIN%\avcodec.lib" "%FFMPEG_BIN%\avutil.lib" "%FFMPEG_BIN%\avformat.lib" "%FFMPEG_BIN%\swresample.lib" ^
   d3d11.lib dxgi.lib dxguid.lib d3dcompiler.lib winmm.lib shell32.lib ^
   "%SDK_LIB%\um\x64\OpenGL32.Lib" "%SDK_LIB%\um\x64\User32.Lib" "%SDK_LIB%\um\x64\Gdi32.Lib"
endlocal
