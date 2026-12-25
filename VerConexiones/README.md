# VerConexiones: monitor gráfico de conexiones de red

Un `netstat` / `ss` con interfaz gráfica para Windows, hecho en **C++ puro con la API Win32**.
No necesita librerías externas: un solo `.exe` que funciona en **Windows Vista, 7, 8, 8.1, 10 y 11** (32 y 64 bits).

## Qué hace

| Función | Detalle |
|---|---|
| Pestaña Conexiones | Conexiones **TCP / UDP**, **IPv4 / IPv6**, con proceso y PID (como `netstat -ano`, pero con el nombre del programa) |
| Pestaña Puertos abiertos | Cada puerto en escucha con su proceso, servicio, conexiones entrantes activas y **exposición**: toda la red (naranja) o solo este equipo (verde) |
| Pestaña Consumo por app | Descarga/subida por segundo y totales de la sesión de cada aplicación (TCP), con barras comparativas. Requiere administrador |
| Colores | **Verde** = conexión nueva · **Rojo** = recién cerrada · Azul = LISTEN · Verde oscuro = ESTABLISHED · Morado = UDP · Gris = cerrándose |
| Servicio | Reconoce puertos comunes (HTTPS, DNS, RDP, SMB, SSH, MySQL…) |
| Buscador | Escribe varias palabras (todas deben coincidir). `-chrome` **excluye** filas que contienen "chrome" |
| Filtros | Protocolo, estado (escuchando, establecidas, otros, **cambios recientes**), IPv4/IPv6 |
| Gráfica | Velocidad de descarga/subida de tus adaptadores en los últimos 120 s, con totales de la sesión |
| Orden | Clic en cualquier columna (otra vez para invertir) |
| Menú contextual | Detalles, copiar fila/IP, filtrar por proceso o IP, abrir ubicación del .exe, **cerrar conexión TCP**, **finalizar proceso** |
| Exportar | CSV (UTF-8, abre bien en Excel) |
| Actualización | 0.5 s / 1 s / 2 s / 5 s, con pausa |

### Atajos de teclado
`Ctrl+1/2/3` pestañas · `F5` refrescar · `Ctrl+F` buscar · `Esc` limpiar búsqueda · `Ctrl+C` copiar fila · `Ctrl+E` exportar · `Ctrl+P` pausar

### Permisos
Funciona como usuario normal. Para **cerrar conexiones**, ver la ruta de procesos del sistema o finalizar
servicios, usa el botón **"Reiniciar como admin"**.

## Compilar

### Opción A: Visual Studio (recomendado)
1. Instala *Visual Studio Community* o *Build Tools* con la carga "Desarrollo para el escritorio con C++".
2. Abre **Developer Command Prompt for VS**, entra a esta carpeta y ejecuta:
   ```
   build_msvc.bat
   ```

### Opción B: MinGW-w64 (g++)
1. Instala MinGW-w64 (por ejemplo con MSYS2: `pacman -S mingw-w64-x86_64-gcc`, o con `winget install BrechtSanders.WinLibs.POSIX.UCRT`).
2. Con `g++` en el PATH:
   ```
   build_mingw.bat
   ```

### Opción C: CMake
```
cmake -B build
cmake --build build --config Release
```

> Para un ejecutable de 32 bits (Windows de 32 bits), compila desde el *x86 Native Tools Command Prompt*
> o con el MinGW de 32 bits (`i686`).

## Archivos
- `main.cpp`: todo el programa
- `app.rc` / `app.manifest`: estilos visuales modernos, soporte DPI alto y compatibilidad declarada con Vista–11
- `build_msvc.bat`, `build_mingw.bat`, `CMakeLists.txt`: scripts de compilación
