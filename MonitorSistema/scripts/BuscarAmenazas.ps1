# BuscarAmenazas.ps1
# Escaneo BASICO de sospechas. NO borra ni modifica nada: solo reporta.
#
# Revisa:
#   1) Estado de Windows Defender y amenazas detectadas recientemente
#   2) Procesos raros (rutas sospechosas, sin firma, nombres que imitan a Windows,
#      PowerShell con comandos ocultos)
#   3) Conexiones de red sospechosas (programas sin firma, puertos tipicos de
#      malware, IPs en lista negra publica de abuse.ch si usas -ListaNegra)
#   4) Autoarranque: claves Run del registro, carpeta Inicio, tareas programadas,
#      servicios y archivo hosts
#   5) VirusTotal: consulta el hash (huella) de los archivos sospechosos
#      (necesita tu clave API gratuita en el archivo vt_apikey.txt)
#
# Uso (ideal: PowerShell como Administrador):
#   .\BuscarAmenazas.ps1                      -> escaneo local
#   .\BuscarAmenazas.ps1 -ListaNegra          -> ademas descarga lista de IPs maliciosas (abuse.ch)
#   .\BuscarAmenazas.ps1 -VirusTotal          -> consulta los archivos sospechosos en VirusTotal
#   .\BuscarAmenazas.ps1 -EscaneoDefender     -> lanza un escaneo rapido de Windows Defender
#   .\BuscarAmenazas.ps1 -Guardar             -> guarda el reporte en .txt
#   Se pueden combinar: -ListaNegra -VirusTotal -Guardar

param(
    [switch]$ListaNegra,
    [switch]$VirusTotal,
    [switch]$EscaneoDefender,
    [switch]$Guardar,
    [int]$MaxVirusTotal = 15
)

$ErrorActionPreference = 'SilentlyContinue'
$ahora   = Get-Date
$salida  = New-Object System.Collections.Generic.List[string]
$sospechas = New-Object System.Collections.Generic.List[object]
function Add-Texto([string]$t) { $script:salida.Add($t); Write-Host $t }

$esAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

# ------------------------------------------------------------------ utilidades
$rxRutaSospechosa = '(?i)\\AppData\\Local\\Temp\\|\\Windows\\Temp\\|\\Users\\Public\\|\\Downloads\\|\\Descargas\\|\$Recycle\.Bin|\\AppData\\Roaming\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1)$|\\ProgramData\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1)$|\\AppData\\[^\\]+\.(exe|scr)$'
$rxComandoOculto  = '(?i)(-e(nc|ncodedcommand)?\s+[A-Za-z0-9+/=]{20,}|frombase64string|invoke-expression|\biex\b|downloadstring|downloadfile|net\.webclient|invoke-webrequest.*\|\s*iex)'
$rxVentanaOculta  = '(?i)(-w(indowstyle)?\s+hidden)'
$rxLolbin         = '(?i)(mshta(\.exe)?\s+["]?(http|javascript|vbscript)|regsvr32.*/i:\s*http|rundll32.*(javascript|http)|certutil.*(-urlcache|-decode)|bitsadmin.*/transfer|wscript(\.exe)?\s|cscript(\.exe)?\s)'
$nombresSistema   = 'svchost','lsass','csrss','winlogon','services','smss','wininit','spoolsv','taskhostw','dllhost','conhost','lsm','explorer','rundll32','sihost','fontdrvhost'
$nombresImitacion = 'scvhost','svch0st','svchosts','svhost','lsas','lsasss','isass','csrs','csrsss','winlogin','expl0rer','explore','explorer32','taskhost32','dllhst','services32','smss32'
$puertosMalware   = 4444,4445,1337,31337,6666,6667,6697,12345,54321,9001,9050,9150,5552,1604,3460,7777

$firmaCache = @{}
function Get-Firma([string]$ruta) {
    if (-not $ruta) { return [pscustomobject]@{ Estado = 'SinRuta'; Firmante = '' } }
    if ($firmaCache.ContainsKey($ruta)) { return $firmaCache[$ruta] }
    if (-not (Test-Path -LiteralPath $ruta -PathType Leaf)) {
        $r = [pscustomobject]@{ Estado = 'NoExiste'; Firmante = '' }
    } else {
        $s = Get-AuthenticodeSignature -LiteralPath $ruta
        $firmante = ''
        if ($s.SignerCertificate) { $firmante = ($s.SignerCertificate.Subject -replace '^CN="?([^",]+).*', '$1') }
        $r = [pscustomobject]@{ Estado = [string]$s.Status; Firmante = $firmante }
    }
    $firmaCache[$ruta] = $r
    return $r
}

function Get-RutaArchivo([string]$cmd) {
    if (-not $cmd) { return $null }
    $c = [Environment]::ExpandEnvironmentVariables($cmd.Trim())
    $p = $null
    if ($c -match '^"([^"]+)"') { $p = $Matches[1] }
    elseif ($c -match '^(.+?\.(exe|com|bat|cmd|ps1|vbs|js|dll|scr|lnk))(\s|$|,|")') { $p = $Matches[1] }
    else { $p = ($c -split '\s')[0] }
    $p = $p -replace '^\\\?\?\\', ''
    $p = $p -replace '^(?i)\\SystemRoot', $env:windir
    if ($p -match '^(?i)system32\\') { $p = Join-Path $env:windir $p }
    if ($p -and -not [IO.Path]::IsPathRooted($p)) {
        $w = Get-Command $p -CommandType Application | Select-Object -First 1
        if ($w) { $p = $w.Source }
    }
    return $p
}

function Add-Sospecha($nivel, $categoria, $elemento, $motivo, $ruta) {
    $script:sospechas.Add([pscustomobject]@{
        Nivel = $nivel; Categoria = $categoria; Elemento = $elemento; Motivo = $motivo; Ruta = $ruta
    })
}

# Evalua un comando de autoarranque / servicio / tarea
function Test-Entrada($categoria, $nombre, $comando) {
    if (-not $comando) { return }
    $ruta = Get-RutaArchivo $comando
    $objetivo = $ruta
    if ($comando -match '(?i)(rundll32|regsvr32)' -and $comando -match '([A-Za-z]:\\[^,"]+?\.(dll|ocx|cpl))') { $objetivo = $Matches[1] }

    $motivos = @(); $nivel = $null
    if ($comando -match $rxComandoOculto) { $motivos += 'comando oculto/codificado (tipico de malware)'; $nivel = 'ALTO' }
    elseif ($comando -match $rxVentanaOculta) { $motivos += 'se ejecuta con ventana oculta (algunos programas legitimos tambien lo hacen)'; $nivel = 'MEDIO' }
    if ($comando -match $rxLolbin)        { $motivos += 'usa herramienta de Windows para ejecutar scripts (mshta/wscript/certutil...)'; if (-not $nivel) { $nivel = 'MEDIO' } }
    if ($objetivo -match $rxRutaSospechosa) { $motivos += 'se ejecuta desde carpeta temporal/descargas/publica'; $nivel = 'ALTO' }

    $f = Get-Firma $objetivo
    if ($f.Estado -eq 'NoExiste') {
        $motivos += 'el archivo ya no existe (entrada huerfana)'
        if (-not $nivel) { $nivel = 'BAJO' }
    } elseif ($f.Estado -ne 'Valid' -and $f.Estado -ne 'SinRuta') {
        $motivos += 'archivo SIN firma digital valida'
        if (-not $nivel) { $nivel = 'MEDIO' }
    }
    if ($nivel) { Add-Sospecha $nivel $categoria $nombre ($motivos -join '; ') $objetivo }
}

Add-Texto "=================================================================="
Add-Texto "        BUSQUEDA BASICA DE AMENAZAS (SOLO SOSPECHAS)"
Add-Texto "=================================================================="
Add-Texto ("Equipo     : {0}" -f $env:COMPUTERNAME)
Add-Texto ("Fecha/Hora : {0}" -f $ahora.ToString('dd/MM/yyyy HH:mm:ss'))
if (-not $esAdmin) { Add-Texto "AVISO      : sin Administrador el escaneo ve menos. Mejor: clic derecho > Ejecutar como administrador." }
Add-Texto "Este script NO borra nada. Solo muestra cosas que conviene revisar."
Add-Texto ""

# ================================================================== 1) DEFENDER
Add-Texto "---------------- 1) WINDOWS DEFENDER ----------------"
$mp = Get-MpComputerStatus
if ($mp) {
    $est = { param($b) if ($b) { 'ACTIVADO' } else { 'DESACTIVADO  <- revisar' } }
    Add-Texto ("Antivirus             : {0}" -f (& $est $mp.AntivirusEnabled))
    Add-Texto ("Proteccion tiempo real: {0}" -f (& $est $mp.RealTimeProtectionEnabled))
    $dias = [math]::Round(($ahora - $mp.AntivirusSignatureLastUpdated).TotalDays, 1)
    $avisoFirma = if ($dias -gt 7) { '  <- desactualizado' } else { '' }
    Add-Texto ("Firmas actualizadas   : hace {0} dias{1}" -f $dias, $avisoFirma)
    if (-not $mp.RealTimeProtectionEnabled) { Add-Sospecha 'ALTO' 'Defender' 'Proteccion en tiempo real' 'esta desactivada (algunos malware la apagan)' '' }

    if ($EscaneoDefender) {
        Add-Texto "Lanzando escaneo rapido de Defender (puede tardar varios minutos)..."
        Start-MpScan -ScanType QuickScan
        Add-Texto "Escaneo rapido terminado."
    }

    $amenazas = Get-MpThreatDetection | Where-Object { $_.InitialDetectionTime -gt $ahora.AddDays(-30) }
    if ($amenazas) {
        $nombresAm = @{}
        Get-MpThreat | ForEach-Object { $nombresAm[$_.ThreatID] = $_.ThreatName }
        Add-Texto ("Amenazas detectadas (ultimos 30 dias): {0}" -f @($amenazas).Count)
        foreach ($a in $amenazas) {
            $n = $nombresAm[$a.ThreatID]; if (-not $n) { $n = "ID $($a.ThreatID)" }
            Add-Texto ("  {0}  {1}  -> {2}" -f $a.InitialDetectionTime.ToString('dd/MM HH:mm'), $n, ($a.Resources -join ', '))
        }
    } else {
        Add-Texto "Amenazas detectadas (ultimos 30 dias): ninguna"
    }
} else {
    Add-Texto "Windows Defender: NO esta instalado o no responde en este equipo."
}
# Antivirus registrados en el Centro de seguridad de Windows
$avs = @(Get-CimInstance -Namespace root/SecurityCenter2 -ClassName AntivirusProduct | Select-Object -ExpandProperty displayName)
if ($avs.Count) {
    Add-Texto ("Antivirus registrados  : {0}" -f ($avs -join ', '))
} else {
    Add-Texto "Antivirus registrados  : NINGUNO"
    if (-not $mp) { Add-Sospecha 'ALTO' 'Antivirus' 'Sin proteccion' 'no hay ningun antivirus activo en el equipo (ni Defender ni otro)' '' }
}
Add-Texto ""

# ================================================================== 2) PROCESOS
Add-Texto "---------------- 2) PROCESOS ----------------"
$procs = Get-CimInstance Win32_Process
$procPorId = @{}
foreach ($p in $procs) { $procPorId[[int]$p.ProcessId] = $p }
Add-Texto ("Procesos en ejecucion: {0}  (revisando...)" -f @($procs).Count)

# No marcar este mismo script ni la ventana que lo lanzo
$propios = @{}
$idActual = $PID
while ($idActual -and -not $propios.ContainsKey($idActual) -and $procPorId.ContainsKey($idActual)) {
    $propios[$idActual] = $true
    $idActual = [int]$procPorId[$idActual].ParentProcessId
}

foreach ($p in $procs) {
    if ($propios.ContainsKey([int]$p.ProcessId)) { continue }
    $nombre = [IO.Path]::GetFileNameWithoutExtension([string]$p.Name).ToLower()
    $ruta = $p.ExecutablePath
    $cmd  = [string]$p.CommandLine

    if ($nombresImitacion -contains $nombre) {
        Add-Sospecha 'ALTO' 'Proceso' "$($p.Name) (PID $($p.ProcessId))" 'nombre que imita a un proceso de Windows' $ruta
        continue
    }
    if ($ruta -and $nombresSistema -contains $nombre) {
        $carpeta = [IO.Path]::GetDirectoryName($ruta)
        $okCarpetas = @("$env:windir\System32", "$env:windir\SysWOW64", $env:windir)
        if (-not ($okCarpetas | Where-Object { $_ -ieq $carpeta })) {
            Add-Sospecha 'ALTO' 'Proceso' "$($p.Name) (PID $($p.ProcessId))" "proceso de Windows ejecutandose fuera de su carpeta normal" $ruta
            continue
        }
    }
    if ($cmd -and $nombre -match '^(powershell|pwsh|cmd|mshta|wscript|cscript)$' -and $cmd -match $rxComandoOculto) {
        Add-Sospecha 'ALTO' 'Proceso' "$($p.Name) (PID $($p.ProcessId))" 'ejecuta un comando oculto/codificado' $ruta
        continue
    }
    if ($ruta -and $ruta -match $rxRutaSospechosa) {
        $f = Get-Firma $ruta
        $nivel = if ($f.Estado -eq 'Valid') { 'MEDIO' } else { 'ALTO' }
        $extra = if ($f.Estado -eq 'Valid') { " (firmado por $($f.Firmante))" } else { ' y SIN firma' }
        Add-Sospecha $nivel 'Proceso' "$($p.Name) (PID $($p.ProcessId))" ("se ejecuta desde carpeta temporal/descargas/publica$extra") $ruta
    }
}
Add-Texto "Listo."
Add-Texto ""

# ================================================================== 3) CONEXIONES
Add-Texto "---------------- 3) CONEXIONES DE RED ----------------"
$ipsMalas = @{}
if ($ListaNegra) {
    Add-Texto "Descargando lista de IPs maliciosas (abuse.ch Feodo Tracker)..."
    try {
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $txt = (New-Object Net.WebClient).DownloadString('https://feodotracker.abuse.ch/downloads/ipblocklist.txt')
        foreach ($l in ($txt -split "`r?`n")) { $l = $l.Trim(); if ($l -and -not $l.StartsWith('#')) { $ipsMalas[$l] = $true } }
        Add-Texto ("IPs en lista negra: {0}" -f $ipsMalas.Count)
    } catch { Add-Texto "No se pudo descargar la lista negra." }
}

$conex = Get-NetTCPConnection -State Established | Where-Object { $_.RemoteAddress -notmatch '^(127\.|::1$|0\.0\.0\.0$|::$)' }
Add-Texto ("Conexiones activas hacia afuera: {0}  (revisando...)" -f @($conex).Count)
$yaVisto = @{}
foreach ($c in $conex) {
    $pr = $procPorId[[int]$c.OwningProcess]
    $pnombre = if ($pr) { $pr.Name } else { "PID $($c.OwningProcess)" }
    $pruta = if ($pr) { $pr.ExecutablePath } else { $null }
    $destino = "$($c.RemoteAddress):$($c.RemotePort)"

    if ($ipsMalas.ContainsKey([string]$c.RemoteAddress)) {
        Add-Sospecha 'ALTO' 'Conexion' "$pnombre -> $destino" 'IP en lista negra de servidores de malware (abuse.ch)' $pruta
    }
    if ($puertosMalware -contains [int]$c.RemotePort) {
        Add-Sospecha 'MEDIO' 'Conexion' "$pnombre -> $destino" "puerto $($c.RemotePort) usado a menudo por malware / Tor" $pruta
    }
    if ($pruta -and -not $yaVisto.ContainsKey($pruta)) {
        $yaVisto[$pruta] = $true
        $f = Get-Firma $pruta
        if ($f.Estado -ne 'Valid') {
            $nivel = if ($pruta -match $rxRutaSospechosa) { 'ALTO' } else { 'MEDIO' }
            Add-Sospecha $nivel 'Conexion' "$pnombre -> $destino" 'programa SIN firma digital conectado a internet' $pruta
        }
    }
}
# Programas sin firma escuchando conexiones desde la red
Get-NetTCPConnection -State Listen | Where-Object { $_.LocalAddress -notmatch '^(127\.|::1$)' } | ForEach-Object {
    $pr = $procPorId[[int]$_.OwningProcess]
    if ($pr -and $pr.ExecutablePath) {
        $f = Get-Firma $pr.ExecutablePath
        if ($f.Estado -ne 'Valid') {
            Add-Sospecha 'MEDIO' 'Puerto abierto' "$($pr.Name) escucha en puerto $($_.LocalPort)" 'programa SIN firma acepta conexiones desde la red' $pr.ExecutablePath
        }
    }
}
Add-Texto "Listo."
Add-Texto ""

# ================================================================== 4) AUTOARRANQUE
Add-Texto "---------------- 4) AUTOARRANQUE / REGISTRO ----------------"
$clavesRun = @(
    'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run',
    'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\RunOnce',
    'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Run',
    'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\RunOnce',
    'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run',
    'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\RunOnce'
)
$totalRun = 0
foreach ($k in $clavesRun) {
    $item = Get-ItemProperty -Path $k
    if (-not $item) { continue }
    foreach ($prop in $item.PSObject.Properties) {
        if ($prop.Name -like 'PS*') { continue }
        $totalRun++
        Test-Entrada 'Registro Run' ("{0} [{1}]" -f $prop.Name, ($k -replace 'SOFTWARE\\(WOW6432Node\\)?Microsoft\\Windows\\CurrentVersion\\', '')) ([string]$prop.Value)
    }
}
Add-Texto ("Entradas de registro Run/RunOnce: {0}" -f $totalRun)

# Winlogon (lugar clasico de malware)
$wl = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
if ($wl) {
    if ($wl.Shell -and $wl.Shell.Trim() -notmatch '^(?i)explorer\.exe,?$') { Add-Sospecha 'ALTO' 'Registro Winlogon' 'Shell' "valor modificado: $($wl.Shell)" '' }
    if ($wl.Userinit -and $wl.Userinit.Trim() -notmatch '^(?i)[a-z]:\\windows\\system32\\userinit\.exe,?$') { Add-Sospecha 'ALTO' 'Registro Winlogon' 'Userinit' "valor modificado: $($wl.Userinit)" '' }
}

# Carpetas de Inicio
$carpetasInicio = @([Environment]::GetFolderPath('Startup'), [Environment]::GetFolderPath('CommonStartup'))
$totalInicio = 0
$shell = New-Object -ComObject WScript.Shell
foreach ($cf in $carpetasInicio) {
    Get-ChildItem -LiteralPath $cf -File | Where-Object { $_.Name -ne 'desktop.ini' } | ForEach-Object {
        $totalInicio++
        $cmd = $_.FullName
        if ($_.Extension -ieq '.lnk') {
            $lnk = $shell.CreateShortcut($_.FullName)
            $cmd = ('"{0}" {1}' -f $lnk.TargetPath, $lnk.Arguments).Trim()
        } elseif ($_.Extension -match '(?i)\.(vbs|js|bat|cmd|ps1|hta)$') {
            Add-Sospecha 'MEDIO' 'Carpeta Inicio' $_.Name 'script que se ejecuta al iniciar sesion' $_.FullName
            return
        }
        Test-Entrada 'Carpeta Inicio' $_.Name $cmd
    }
}
Add-Texto ("Elementos en carpetas de Inicio: {0}" -f $totalInicio)

# Tareas programadas (que no son de Microsoft)
$tareas = Get-ScheduledTask | Where-Object { $_.TaskPath -notlike '\Microsoft\*' -and $_.State -ne 'Disabled' }
foreach ($t in $tareas) {
    foreach ($a in $t.Actions) {
        if ($a.Execute) { Test-Entrada 'Tarea programada' ("{0}{1}" -f $t.TaskPath, $t.TaskName) ('"{0}" {1}' -f $a.Execute.Trim('"'), $a.Arguments) }
    }
}
Add-Texto ("Tareas programadas (no Microsoft, activas): {0}" -f @($tareas).Count)

# Servicios fuera de Windows
$servicios = Get-CimInstance Win32_Service | Where-Object { $_.PathName -and $_.StartMode -ne 'Disabled' }
$totalSrv = 0
foreach ($s in $servicios) {
    $r = Get-RutaArchivo $s.PathName
    if ($r -and $r -like "$env:windir\*" -and $r -notmatch '(?i)\\Temp\\') { continue }
    $totalSrv++
    Test-Entrada 'Servicio' ("{0} ({1})" -f $s.DisplayName, $s.Name) $s.PathName
}
Add-Texto ("Servicios de terceros revisados: {0}" -f $totalSrv)

# Archivo hosts
$hosts = Get-Content "$env:windir\System32\drivers\etc\hosts" | Where-Object { $_ -and $_.Trim() -notmatch '^#' -and $_.Trim() }
if ($hosts) {
    foreach ($h in $hosts) {
        $nivel = if ($h -match '(?i)(google|microsoft|windowsupdate|facebook|bank|banco|paypal|virustotal|avast|kaspersky|eset|malwarebytes)') { 'ALTO' } else { 'BAJO' }
        Add-Sospecha $nivel 'Archivo hosts' $h.Trim() 'redireccion manual de un dominio (el malware lo usa para bloquear antivirus o falsificar sitios)' "$env:windir\System32\drivers\etc\hosts"
    }
}
Add-Texto ("Lineas activas en archivo hosts: {0}" -f @($hosts).Count)
Add-Texto ""

# ================================================================== 5) VIRUSTOTAL
$archivosRevisar = $sospechas | Where-Object { $_.Nivel -ne 'BAJO' -and $_.Ruta -and (Test-Path -LiteralPath $_.Ruta -PathType Leaf) } |
    Select-Object -ExpandProperty Ruta -Unique
$vtResultados = @{}
Add-Texto "---------------- 5) VIRUSTOTAL ----------------"
if (-not $archivosRevisar) {
    Add-Texto "No hay archivos sospechosos que consultar."
} else {
    $claveArchivo = Join-Path $PSScriptRoot 'vt_apikey.txt'
    $clave = if (Test-Path $claveArchivo) { (Get-Content $claveArchivo -TotalCount 1).Trim() } else { '' }
    if ($VirusTotal -and $clave) {
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $lista = @($archivosRevisar | Select-Object -First $MaxVirusTotal)
        Add-Texto ("Consultando {0} archivo(s) en VirusTotal (solo se envia la huella SHA256, no el archivo)..." -f $lista.Count)
        Add-Texto "La version gratuita permite 4 consultas por minuto, asi que tarda ~15 s por archivo."
        $i = 0
        foreach ($ruta in $lista) {
            $i++
            $hash = (Get-FileHash -LiteralPath $ruta -Algorithm SHA256).Hash
            try {
                $resp = Invoke-RestMethod -Uri "https://www.virustotal.com/api/v3/files/$hash" -Headers @{ 'x-apikey' = $clave } -ErrorAction Stop
                $st = $resp.data.attributes.last_analysis_stats
                $total = $st.malicious + $st.suspicious + $st.undetected + $st.harmless
                $vtResultados[$ruta] = "{0} de {1} antivirus lo marcan como malicioso" -f $st.malicious, $total
                if ($st.malicious -ge 3) { Add-Sospecha 'ALTO' 'VirusTotal' ([IO.Path]::GetFileName($ruta)) $vtResultados[$ruta] $ruta }
            } catch {
                $code = $null; if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
                if ($code -eq 404) { $vtResultados[$ruta] = 'VirusTotal no conoce este archivo (no es necesariamente malo)' }
                elseif ($code -eq 401) { $vtResultados[$ruta] = 'clave API invalida'; Add-Texto 'Clave API invalida. Revisa vt_apikey.txt'; break }
                else { $vtResultados[$ruta] = "error al consultar ($code)" }
            }
            Add-Texto ("  [{0}/{1}] {2}: {3}" -f $i, $lista.Count, [IO.Path]::GetFileName($ruta), $vtResultados[$ruta])
            if ($i -lt $lista.Count) { Start-Sleep -Seconds 16 }
        }
    } else {
        if ($VirusTotal -and -not $clave) { Add-Texto "No encontre tu clave en vt_apikey.txt (mira LEEME.txt). Te dejo los enlaces para revisar a mano:" }
        else { Add-Texto "Enlaces para revisar a mano en VirusTotal (o usa -VirusTotal con tu clave API):" }
        foreach ($ruta in $archivosRevisar) {
            $hash = (Get-FileHash -LiteralPath $ruta -Algorithm SHA256).Hash
            Add-Texto ("  {0}" -f [IO.Path]::GetFileName($ruta))
            Add-Texto ("    https://www.virustotal.com/gui/file/{0}" -f $hash)
        }
    }
}
Add-Texto ""

# ================================================================== RESUMEN
Add-Texto "=========================== SOSPECHAS ============================"
$orden = @{ 'ALTO' = 0; 'MEDIO' = 1; 'BAJO' = 2 }
$unicas = $sospechas | Sort-Object { $orden[$_.Nivel] }, Categoria, Elemento -Unique
foreach ($nivel in 'ALTO', 'MEDIO', 'BAJO') {
    $grupo = @($unicas | Where-Object { $_.Nivel -eq $nivel })
    if (-not $grupo.Count) { continue }
    $titulo = switch ($nivel) {
        'ALTO'  { '[ALTO]  Revisar YA' }
        'MEDIO' { '[MEDIO] Revisar si no reconoces el programa' }
        'BAJO'  { '[BAJO]  Informativo, normalmente inofensivo' }
    }
    Add-Texto ""
    Add-Texto ("{0}  ({1})" -f $titulo, $grupo.Count)
    foreach ($s in $grupo) {
        Add-Texto ("  - {0}: {1}" -f $s.Categoria, $s.Elemento)
        Add-Texto ("      Motivo: {0}" -f $s.Motivo)
        if ($s.Ruta) { Add-Texto ("      Ruta  : {0}" -f $s.Ruta) }
        if ($s.Ruta -and $vtResultados.ContainsKey($s.Ruta)) { Add-Texto ("      VT    : {0}" -f $vtResultados[$s.Ruta]) }
    }
}
$nAlto  = @($unicas | Where-Object Nivel -eq 'ALTO').Count
$nMedio = @($unicas | Where-Object Nivel -eq 'MEDIO').Count
Add-Texto ""
Add-Texto "------------------------------------------------------------------"
if ($nAlto -gt 0)      { Add-Texto ("RESULTADO: {0} sospecha(s) ALTA(S). Revisalas y pasa un escaneo completo con un antivirus." -f $nAlto) }
elseif ($nMedio -gt 0) { Add-Texto ("RESULTADO: nada grave. {0} cosa(s) para revisar si no las reconoces." -f $nMedio) }
else                   { Add-Texto "RESULTADO: no se encontro nada sospechoso." }
Add-Texto "Recuerda: 'sin firma' no significa virus; muchos programas legitimos no estan firmados."
Add-Texto "=================================================================="

if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Amenazas_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $salida | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

if ([Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
