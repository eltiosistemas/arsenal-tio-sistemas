@echo off
rem Compila VozAvatar con Visual Studio (ejecutar desde "Developer Command Prompt for VS").
rem /MT enlaza el runtime de forma estatica: el .exe funciona sin instalar Visual C++ Redistributable.
cd /d "%~dp0"
rc /nologo /fo app.res app.rc || goto :error
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /W3 main.cpp app.res /FeVozAvatar.exe ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO gdiplus.lib windowscodecs.lib mf.lib mfplat.lib winmm.lib avrt.lib mfreadwrite.lib mfuuid.lib shlwapi.lib iphlpapi.lib ws2_32.lib version.lib advapi32.lib msimg32.lib comctl32.lib comdlg32.lib shell32.lib uxtheme.lib ^
   gdi32.lib user32.lib ole32.lib oleaut32.lib uuid.lib || goto :error
del main.obj app.res
echo.
echo Listo: VozAvatar.exe
exit /b 0
:error
echo.
echo *** Error de compilacion ***
exit /b 1


