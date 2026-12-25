# Conexiones.ps1
# Muestra:
#   1) Que programas estan conectados a que servidores / IPs (conexiones TCP establecidas)
#   2) Que puertos estan abiertos (escuchando) en esta maquina, y que programa los abre
#
# Uso:
#   .\Conexiones.ps1                   -> reporte normal
#   .\Conexiones.ps1 -ResolverNombres  -> intenta mostrar el nombre del servidor (mas lento)
#   .\Conexiones.ps1 -Guardar          -> ademas guarda el reporte en un .txt en esta carpeta
# Consejo: ejecutalo como Administrador para ver el nombre de TODOS los programas.

param(
    [switch]$ResolverNombres,
    [switch]$Guardar
)

$ahora = Get-Date
$salida = New-Object System.Collections.Generic.List[string]
function Add-Texto([string]$t) { $script:salida.Add($t) }

# Tabla de procesos (PID -> nombre y ruta)
$procesos = @{}
Get-Process | ForEach-Object {
    $ruta = $null
    try { $ruta = $_.Path } catch {}
    $procesos[$_.Id] = [pscustomobject]@{ Nombre = $_.ProcessName; Ruta = $ruta }
}
function Get-NombreProceso([int]$procId) {
    if ($procId -eq 0) { return 'Sistema (Idle)' }
    if ($procId -eq 4) { return 'System (Windows)' }
    if ($procesos.ContainsKey($procId)) { return $procesos[$procId].Nombre }
    return "PID $procId"
}

# Cache de nombres DNS
$dnsCache = @{}
function Get-NombreHost([string]$ip) {
    if (-not $ResolverNombres) { return '' }
    if ($dnsCache.ContainsKey($ip)) { return $dnsCache[$ip] }
    $nombre = ''
    try {
        $r = Resolve-DnsName -Name $ip -Type PTR -QuickTimeout -DnsOnly -ErrorAction Stop | Select-Object -First 1
        if ($r.NameHost) { $nombre = $r.NameHost }
    } catch {}
    $dnsCache[$ip] = $nombre
    return $nombre
}

function Test-IpLocal([string]$ip) {
    return ($ip -match '^(127\.|::1$|0\.0\.0\.0$|::$)')
}

$esAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

Add-Texto "=================================================================="
Add-Texto "          CONEXIONES DE RED Y PUERTOS ABIERTOS"
Add-Texto "=================================================================="
Add-Texto ("Equipo     : {0}" -f $env:COMPUTERNAME)
Add-Texto ("Fecha/Hora : {0}" -f $ahora.ToString('dd/MM/yyyy HH:mm:ss'))
if (-not $esAdmin) { Add-Texto "Nota       : sin permisos de Administrador; algunos datos pueden faltar." }
Add-Texto ""

# ---------------- 1) CONEXIONES ESTABLECIDAS ----------------
$conexiones = Get-NetTCPConnection -State Established -ErrorAction SilentlyContinue |
    Where-Object { -not (Test-IpLocal $_.RemoteAddress) }

$filas = foreach ($c in $conexiones) {
    [pscustomobject]@{
        Programa    = Get-NombreProceso $c.OwningProcess
        PID         = $c.OwningProcess
        IP_Remota   = $c.RemoteAddress
        Puerto      = $c.RemotePort
        Servidor    = Get-NombreHost $c.RemoteAddress
        Puerto_Local= $c.LocalPort
    }
}

Add-Texto "------------- 1) PROGRAMAS CONECTADOS A INTERNET / RED -------------"
if ($filas) {
    Add-Texto ("Total de conexiones activas: {0}" -f @($filas).Count)
    Add-Texto ""
    Add-Texto "Resumen por programa:"
    $filas | Group-Object Programa | Sort-Object Count -Descending | ForEach-Object {
        $ips = ($_.Group | Select-Object -ExpandProperty IP_Remota -Unique) -join ', '
        Add-Texto ("  {0,-28} {1,3} conexion(es) -> {2}" -f $_.Name, $_.Count, $ips)
    }
    Add-Texto ""
    Add-Texto "Detalle:"
    $columnas = 'Programa','PID','IP_Remota','Puerto'
    if ($ResolverNombres) { $columnas += 'Servidor' }
    ($filas | Sort-Object Programa, IP_Remota | Format-Table $columnas -AutoSize | Out-String -Width 200).TrimEnd() -split "`r?`n" | ForEach-Object { Add-Texto $_ }
} else {
    Add-Texto "No hay conexiones activas hacia otros equipos."
}
Add-Texto ""

# ---------------- 2) PUERTOS ABIERTOS (ESCUCHANDO) ----------------
Add-Texto "------------- 2) PUERTOS ABIERTOS EN ESTA MAQUINA (TCP) -------------"
$escuchando = Get-NetTCPConnection -State Listen -ErrorAction SilentlyContinue |
    Sort-Object LocalPort -Unique |
    ForEach-Object {
        $alcance = if ($_.LocalAddress -match '^(127\.|::1$)') { 'Solo este equipo' } else { 'Accesible desde la red' }
        [pscustomobject]@{
            Puerto   = $_.LocalPort
            Programa = Get-NombreProceso $_.OwningProcess
            PID      = $_.OwningProcess
            Direccion= $_.LocalAddress
            Alcance  = $alcance
        }
    }
if ($escuchando) {
    ($escuchando | Format-Table -AutoSize | Out-String -Width 200).TrimEnd() -split "`r?`n" | ForEach-Object { Add-Texto $_ }
} else {
    Add-Texto "No se encontraron puertos TCP escuchando."
}
Add-Texto ""

Add-Texto "------------- 3) PUERTOS ABIERTOS EN ESTA MAQUINA (UDP) -------------"
$udp = Get-NetUDPEndpoint -ErrorAction SilentlyContinue |
    Where-Object { $_.LocalAddress -notmatch '^(127\.|::1$)' } |
    Sort-Object LocalPort -Unique |
    ForEach-Object {
        [pscustomobject]@{
            Puerto   = $_.LocalPort
            Programa = Get-NombreProceso $_.OwningProcess
            PID      = $_.OwningProcess
            Direccion= $_.LocalAddress
        }
    }
if ($udp) {
    ($udp | Format-Table -AutoSize | Out-String -Width 200).TrimEnd() -split "`r?`n" | ForEach-Object { Add-Texto $_ }
} else {
    Add-Texto "No se encontraron puertos UDP abiertos."
}
Add-Texto ""
Add-Texto "=================================================================="

# Mostrar
$salida | ForEach-Object { Write-Host $_ }

# Guardar
if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Conexiones_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $salida | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

# Pausa si se abrio con doble clic
if ([Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
