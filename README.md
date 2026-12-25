# Herramientas Tío Sistemas

> Aquí su Tío Sistemas creando herramientas  
> Created by @tio.sistemas (TikTok)

Kit de **22 programas para Windows** hechos desde cero en **C++ y la API Win32**. Cada uno es un solo `.exe` estático: no necesita instalar nada, ni .NET, ni DLLs extra.

## Herramientas

| Carpeta | Qué es | Admin | Descripción |
|---|---|---|---|
| [`Buscador`](Buscador/) | Buscador de archivos al instante | Algunas funciones | Encuentra cualquier archivo del disco mientras escribes, leyendo directamente la MFT de NTFS. |
| [`Compresor`](Compresor/) | Compresor ZIP y RAR | No | Comprime a ZIP con motor propio en C++ o a RAR con WinRAR, y extrae casi cualquier formato. |
| [`EditorHex`](EditorHex/) | Editor hexadecimal | No | Ve y cambia los bytes de cualquier archivo, aunque pese varios GB, con inspector, cadenas y análisis de ejecutables. |
| [`Esteganografo`](Esteganografo/) | Esteganografía y cifrado | No | Oculta mensajes y archivos dentro de imágenes, audios y videos, y cifra archivos con contraseña o con llave pública y privada. |
| [`Explorador`](Explorador/) | Explorador de archivos con pestañas | No | Un explorador de archivos más avanzado: pestañas, vista previa, buscador y favoritos. |
| [`Hasheador`](Hasheador/) | Hashes de archivos y texto | No | Calcula MD5, SHA-1, SHA-256, SHA-512, SHA3 y más, para verificar descargas y comparar archivos. |
| [`EditorImagen`](EditorImagen/) | Editor de imágenes | No | Editor de imágenes con capas, quitar fondo, textos, formas, censura y ajustes de color. |
| [`EditorVideo`](EditorVideo/) | Editor de video | No | Editor de video con línea de tiempo, superposición, textos animados, filtros y transiciones, que exporta a MP4. |
| [`Grabador`](Grabador/) | Grabador de pantalla (tipo OBS) | No | Graba la pantalla, una ventana o una región en MP4 con audio, y saca capturas, con tu marca de agua. |
| [`VozAvatar`](VozAvatar/) | Cambiador de voz y avatar | No | Cambia tu voz en tiempo real (14 voces y ajuste fino) y tu cara por un avatar animado que sigue tu cabeza, con ventana para OBS. |
| [`CambiarMAC`](CambiarMAC/) | Cambiar la MAC | Sí | Cambia la dirección MAC de tus tarjetas de red con un clic y vuelve a la original cuando quieras. |
| [`CentroRed`](CentroRed/) | Centro de monitoreo de red | Algunas funciones | Un centro de control que vigila toda tu red: quién te habla, qué equipos hay en tu Wi-Fi, qué puertos se abren y qué procesos raros aparecen, con alertas y notificaciones de Windows. |
| [`EscanearRed`](EscanearRed/) | Escáner de red (tipo nmap) | No | Escáner de red al estilo nmap con un recon en vivo que avisa cuando un equipo entra o sale de tu red. |
| [`EscanearWifi`](EscanearWifi/) | Redes Wi-Fi cercanas | No | Muestra en tiempo real las redes Wi-Fi que tienes cerca, con señal, canal, seguridad y fabricante del router. |
| [`EscudoRed`](EscudoRed/) | Firewall en tiempo real | Sí | Un firewall gráfico que muestra cada conexión en vivo y te deja bloquear programas, IPs o puertos con un clic, con modo pánico para cortar todo. |
| [`Repetidor`](Repetidor/) | Peticiones HTTP (tipo Burp Repeater) | No | Un mini Burp Suite: arma y repite peticiones HTTP a mano, con proxy para el navegador, spider y mapa del sitio. |
| [`Sniffer`](Sniffer/) | Capturador de tráfico (tipo Wireshark) | Sí | Un Wireshark ligero que no necesita instalar drivers y además dice qué programa mandó cada paquete. |
| [`VerConexiones`](VerConexiones/) | Monitor de conexiones y puertos | Algunas funciones | Muestra todas las conexiones TCP y UDP del equipo, los puertos abiertos y cuánto consume cada programa, con gráfica de tráfico. |
| [`EscanearArchivos`](EscanearArchivos/) | Archivos abiertos en tiempo real | Sí | Muestra en tiempo real qué archivos abre, crea, borra o renombra cada programa, usando los eventos del kernel (ETW). |
| [`MonitorSistema`](MonitorSistema/) | Monitor del sistema | Algunas funciones | Un panel completo del estado de la PC: CPU, RAM, discos, red, procesos, conexiones y búsqueda de amenazas. |
| [`Terminal`](Terminal/) | Terminal avanzada (tipo Terminator) | No | Una terminal con paneles divididos como Terminator de Linux, pestañas y 16 esquemas de color. |
| [`VerArranque`](VerArranque/) | Lo que se inicia con Windows | Algunas funciones | Lista todo lo que arranca solo con Windows, al estilo Autoruns, y marca lo sospechoso. Solo lee: no cambia nada. |

Cada carpeta tiene `REQUISITOS.txt` (qué necesita y cómo se usa) y `COMANDOS.txt` (opciones de línea de comandos y pruebas).

## Compilar

Requisitos: **MinGW-w64** (GCC 13 o más nuevo; probado con WinLibs GCC 16.2, runtime MSVCRT). Opcional: Visual Studio 2019/2022 (`build_msvc.bat`).

| Qué | Cómo |
|---|---|
| Una herramienta, 64 bits | entra a su carpeta y ejecuta `build_mingw.bat` (necesita `g++` de 64 bits en el PATH) |
| Una herramienta, 32 bits | `build_mingw32.bat` (usa la variable `MINGW32` con la carpeta del MinGW i686; por defecto `C:\mingw32`) |
| Todas, 64 bits | `compilar_todo.bat` |
| Todas, 32 bits | `compilar_todo.bat 32` |

El `.exe` de 64 bits queda en la carpeta de cada herramienta y el de 32 bits en `bin32\`.

Varias herramientas tienen una prueba sin ventana (`/selftest`); se explica en su `COMANDOS.txt`.

## Requisitos para usarlas

- Windows 10 u 11 (la mayoría también funciona en Windows 7/8). 64 bits recomendado; también hay versión de 32 bits.
- Las marcadas con **Admin: Sí** necesitan ejecutarse como administrador (sockets raw, eventos del kernel, firewall, MAC).

## Uso responsable

Algunas herramientas (Sniffer, EscanearRed, Repetidor, CambiarMAC, EscudoRed) sirven para analizar redes y tráfico. Úsalas solo en tus propios equipos y redes, o donde tengas permiso. Todo se procesa en tu PC: ninguna herramienta envía tus datos a internet (salvo lo que tú pidas, como consultar un hash en VirusTotal con tu propia clave).

---
Created by @tio.sistemas (TikTok)
