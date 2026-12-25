@echo off
rem Compila EscanearArchivos con Visual Studio (ejecutar desde "Developer Command Prompt for VS").
rem /MT enlaza el runtime de forma estatica: el .exe funciona sin instalar Visual C++ Redistributable.
cd /d "%~dp0"
rc /nologo /fo app.res app.rc || goto :error
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /W3 main.cpp app.res /FeEscanearArchivos.exe ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO || goto :error
del main.obj app.res
echo.
echo Listo: EscanearArchivos.exe
exit /b 0
:error
echo.
echo *** Error de compilacion ***
exit /b 1
