@echo off
rem Compila todas las herramientas.
rem   compilar_todo.bat      -> 64 bits (g++ de 64 bits en el PATH)
rem   compilar_todo.bat 32   -> 32 bits (variable MINGW32 = carpeta del MinGW i686)
rem Created by @tio.sistemas (TikTok)
setlocal enabledelayedexpansion
set RAIZ=%~dp0
cd /d "%RAIZ%"
set BAT=build_mingw.bat
if "%~1"=="32" set BAT=build_mingw32.bat
set OK=0
set FAIL=0
set FALLARON=
for /d %%D in ("%RAIZ%*") do (
    if exist "%%~fD\!BAT!" (
        echo === %%~nxD
        call "%%~fD\!BAT!" >"%%~fD\compilar.log" 2>&1
        if errorlevel 1 (
            set /a FAIL+=1
            set FALLARON=!FALLARON! %%~nxD
            echo     ERROR - mira %%~nxD\compilar.log
        ) else (
            set /a OK+=1
            del "%%~fD\compilar.log" >nul 2>&1
        )
        cd /d "%RAIZ%"
    )
)
echo.
echo Compiladas: %OK%   Con error: %FAIL% %FALLARON%
if %FAIL% gtr 0 exit /b 1
exit /b 0
