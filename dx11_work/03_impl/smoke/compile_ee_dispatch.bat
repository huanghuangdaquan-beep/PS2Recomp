@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set SMOKE=%ROOT%\dx11_work\03_impl\smoke

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK%\um\x64;%SDK%\ucrt\x64

cl /nologo /std:c++20 /EHsc /MD /utf-8 /I "%INC%" ^
   /Fe:"%SMOKE%\ee_fast_dispatch_smoke.exe" ^
   /Fo:"%SMOKE%\\" ^
   "%SMOKE%\ee_fast_dispatch_smoke.cpp" ^
   "%ROOT%\ps2xRuntime\src\lib\ee_fast_dispatch_table.cpp"
endlocal
