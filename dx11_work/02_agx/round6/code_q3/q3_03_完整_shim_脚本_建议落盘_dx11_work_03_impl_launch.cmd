@echo off
setlocal

REM Kill-switch：设置环境变量 PS2X_DISABLE_SCCACHE=1 时立即直连 cl.exe
if "%PS2X_DISABLE_SCCACHE%"=="1" goto :direct_cl

REM 定位 sccache（优先环境变量，否则走 PATH）
set "SCCACHE_EXE=%PS2X_SCCACHE_EXE%"
if "%SCCACHE_EXE%"=="" (
    for /f "delims=" %%I in ('where sccache.exe 2^>nul') do (
        set "SCCACHE_EXE=%%I"
        goto :found_sccache
    )
)
:found_sccache

REM 定位真实 MSVC cl.exe（优先环境变量 PS2X_REAL_CL_EXE，否则按 VCToolsInstallDir 解析，避免递归调用自身）
set "REAL_CL=%PS2X_REAL_CL_EXE%"
if "%REAL_CL%"=="" (
    if not "%VCToolsInstallDir%"=="" (
        set "REAL_CL=%VCToolsInstallDir%bin\Hostx64\x64\cl.exe"
    )
)
if "%REAL_CL%"=="" (
    echo [launch-cl] ERROR: PS2X_REAL_CL_EXE and VCToolsInstallDir are both unset. 1>&2
    exit /b 1
)
if not exist "%REAL_CL%" (
    echo [launch-cl] ERROR: real cl.exe not found at "%REAL_CL%". 1>&2
    exit /b 1
)

if "%SCCACHE_EXE%"=="" goto :direct_cl

REM 显式补回真实 cl.exe 编译器 token，完整透传 MSBuild 参数（含 @rsp 响应文件）并保留退出码
"%SCCACHE_EXE%" "%REAL_CL%" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%

:direct_cl
if "%REAL_CL%"=="" set "REAL_CL=%VCToolsInstallDir%bin\Hostx64\x64\cl.exe"
"%REAL_CL%" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%