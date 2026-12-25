@echo off
rem Compila en 32 bits (MinGW-w64 i686) VozAvatar con MinGW-w64 (g++). Genera un .exe estatico, sin DLLs extra.
rem Si g++ falla con el error 0xC0000135, agrega al PATH la carpeta mingw64\bin real
rem (no el acceso directo de WinGet\Links).
cd /d "%~dp0"
rem Carpeta del MinGW-w64 de 32 bits (i686). Define MINGW32 o cambia esta ruta.
if not defined MINGW32 set MINGW32=C:\mingw32
set PATH=%MINGW32%\bin;%PATH%
if not exist obj32 mkdir obj32
if not exist bin32 mkdir bin32

rem MinGW incrusta su propio manifiesto (default-manifest.o), que choca con app.manifest.
rem Lo reemplazamos por un objeto vacio, que gcc encuentra primero gracias a -Bobj\
echo. > obj32\empty.c
gcc -c obj32\empty.c -o obj32\default-manifest.o || goto :error

windres app.rc -O coff -o obj32\app_res.o || goto :error
g++ -Bobj\ -O2 -std=c++17 -municode -mwindows -static -Wl,--large-address-aware -s -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function ^
    main.cpp obj32\app_res.o -o bin32\VozAvatar.exe ^
    -lgdiplus -lwindowscodecs -lmf -lmfplat -lmfreadwrite -lmfuuid -lksuser -lavrt -lwinmm -lshlwapi -lws2_32 -liphlpapi -lversion -lcomctl32 -lcomdlg32 -lshell32 -luxtheme -lgdi32 -luser32 -ladvapi32 -lole32 -loleaut32 -luuid -lmsimg32 || goto :error
echo.
echo Listo: bin32\VozAvatar.exe
exit /b 0
:error
echo.
echo *** Error de compilacion ***
exit /b 1


