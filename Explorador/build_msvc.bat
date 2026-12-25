@echo off
rem Compila Explorador con Visual Studio (ejecutar desde "Developer Command Prompt for VS").
rem /MT enlaza el runtime de forma estatica: el .exe funciona sin instalar Visual C++ Redistributable.
cd /d "%~dp0"
rc /nologo /fo app.res app.rc || goto :error
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /W3 main.cpp app.res /FeExplorador.exe ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO windowscodecs.lib version.lib propsys.lib gdiplus.lib msimg32.lib ^
   comctl32.lib comdlg32.lib shell32.lib uxtheme.lib gdi32.lib user32.lib advapi32.lib ole32.lib oleaut32.lib uuid.lib propsys.lib winmm.lib dwmapi.lib shlwapi.lib || goto :error
del main.obj app.res
echo.
echo Listo: Explorador.exe
exit /b 0
:error
echo.
echo *** Error de compilacion ***
exit /b 1


