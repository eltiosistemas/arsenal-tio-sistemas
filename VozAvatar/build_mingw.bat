@echo off
rem Compila VozAvatar con MinGW-w64 (g++). Genera un .exe estatico, sin DLLs extra.
rem Si g++ falla con el error 0xC0000135, agrega al PATH la carpeta mingw64\bin real
rem (no el acceso directo de WinGet\Links).
cd /d "%~dp0"
if not exist obj mkdir obj

rem MinGW incrusta su propio manifiesto (default-manifest.o), que choca con app.manifest.
rem Lo reemplazamos por un objeto vacio, que gcc encuentra primero gracias a -Bobj\
echo. > obj\empty.c
gcc -c obj\empty.c -o obj\default-manifest.o || goto :error

windres app.rc -O coff -o obj\app_res.o || goto :error
g++ -Bobj\ -O2 -std=c++17 -municode -mwindows -static -s -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function ^
    main.cpp obj\app_res.o -o VozAvatar.exe ^
    -lgdiplus -lwindowscodecs -lmf -lmfplat -lmfreadwrite -lmfuuid -lksuser -lavrt -lwinmm -lshlwapi -lws2_32 -liphlpapi -lversion -lcomctl32 -lcomdlg32 -lshell32 -luxtheme -lgdi32 -luser32 -ladvapi32 -lole32 -loleaut32 -luuid -lmsimg32 || goto :error
echo.
echo Listo: VozAvatar.exe
exit /b 0
:error
echo.
echo *** Error de compilacion ***
exit /b 1


