# Discos.ps1
# Vista rapida de los discos duros:
#   - Cuantos discos fisicos tienes (HDD / SSD / USB)
#   - Modelo, capacidad y estado de salud
#   - Particiones de cada disco con su uso (letra, usado, libre)
#   - Espacio sin asignar (que no estas usando)
#   - Temperatura y horas de uso si Windows las reporta (mejor como Administrador)
#
# Uso:
#   .\Discos.ps1           -> reporte en pantalla
#   .\Discos.ps1 -Guardar  -> ademas lo guarda en un .txt en esta carpeta

param(
    [switch]$Guardar
)

$ahora = Get-Date
$salida = New-Object System.Collections.Generic.List[string]
function Add-Texto([string]$t) { $script:salida.Add($t) }
function Format-GB($bytes) { "{0:N1} GB" -f ($bytes / 1GB) }
function Get-Barra([double]$pct) {
    $llenos = [math]::Round($pct / 5)
    if ($llenos -lt 0) { $llenos = 0 } elseif ($llenos -gt 20) { $llenos = 20 }
    return '[' + ('#' * $llenos) + ('.' * (20 - $llenos)) + ']'
}

$esAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

$discos = Get-Disk | Sort-Object Number
$fisicos = @{}
try { Get-PhysicalDisk -ErrorAction Stop | ForEach-Object { $fisicos[[string]$_.DeviceId] = $_ } } catch {}

Add-Texto "=================================================================="
Add-Texto "                 DISCOS DUROS - VISTA RAPIDA"
Add-Texto "=================================================================="
Add-Texto ("Equipo     : {0}" -f $env:COMPUTERNAME)
Add-Texto ("Fecha/Hora : {0}" -f $ahora.ToString('dd/MM/yyyy HH:mm:ss'))
Add-Texto ("Discos fisicos encontrados: {0}" -f @($discos).Count)
if (-not $esAdmin) { Add-Texto "Nota       : ejecuta como Administrador para ver temperatura y horas de uso." }
Add-Texto ""

$problemas = 0

foreach ($d in $discos) {
    $pd = $fisicos[[string]$d.Number]
    $tipo  = if ($pd) { [string]$pd.MediaType } else { 'Desconocido' }
    if ($tipo -eq 'Unspecified' -or -not $tipo) { $tipo = 'Desconocido' }
    $bus   = [string]$d.BusType
    $salud = [string]$d.HealthStatus
    $estadoOp = ($d.OperationalStatus -join ', ')

    $saludTxt = switch ($salud) {
        'Healthy'   { 'BUENA (Healthy)' }
        'Warning'   { 'ADVERTENCIA - haz copia de seguridad'; $problemas++ }
        'Unhealthy' { 'MALA - respalda tus datos YA'; $problemas++ }
        default     { $salud }
    }

    Add-Texto ("------------------------ DISCO {0} ------------------------" -f $d.Number)
    Add-Texto ("Modelo      : {0}" -f $d.FriendlyName.Trim())
    Add-Texto ("Tipo        : {0}  (conexion {1})" -f $tipo, $bus)
    Add-Texto ("Capacidad   : {0}" -f (Format-GB $d.Size))
    Add-Texto ("Salud       : {0}" -f $saludTxt)
    Add-Texto ("Estado      : {0}" -f $estadoOp)
    if ($d.IsBoot -or $d.IsSystem) { Add-Texto "Uso         : disco del sistema (aqui esta Windows)" }

    # Datos de confiabilidad (temperatura, horas, errores)
    if ($pd) {
        try {
            $rc = $pd | Get-StorageReliabilityCounter -ErrorAction Stop
            if ($rc.Temperature) {
                $estT = if ($rc.Temperature -ge 55) { ' <- CALIENTE' } elseif ($rc.Temperature -ge 45) { ' (algo tibio)' } else { ' (normal)' }
                if ($rc.TemperatureMax -gt 0) { Add-Texto ("Temperatura : {0} C{1} (max registrada: {2} C)" -f $rc.Temperature, $estT, $rc.TemperatureMax) }
                else { Add-Texto ("Temperatura : {0} C{1}" -f $rc.Temperature, $estT) }
            }
            if ($rc.PowerOnHours)  { Add-Texto ("Horas de uso: {0:N0} h (aprox. {1:N1} anos encendido)" -f $rc.PowerOnHours, ($rc.PowerOnHours / 8760)) }
            if ($null -ne $rc.Wear -and $tipo -eq 'SSD') { Add-Texto ("Desgaste SSD: {0}%" -f $rc.Wear) }
            $errores = 0 + $rc.ReadErrorsUncorrected + $rc.WriteErrorsUncorrected
            if ($errores -gt 0) { Add-Texto ("ERRORES     : {0} errores de lectura/escritura no corregidos" -f $errores); $problemas++ }
        } catch {}
    }

    # Particiones y uso
    Add-Texto ""
    Add-Texto "Particiones:"
    $usadoParticiones = 0
    $partes = Get-Partition -DiskNumber $d.Number -ErrorAction SilentlyContinue | Sort-Object Offset
    foreach ($p in $partes) {
        $usadoParticiones += $p.Size
        $vol = $null
        try { $vol = $p | Get-Volume -ErrorAction Stop } catch {}
        $letra = if ($p.DriveLetter -and [string]$p.DriveLetter -ne "`0") { "$($p.DriveLetter):" } else { '(sin letra)' }
        if ($vol -and $vol.Size -gt 0) {
            $usado = $vol.Size - $vol.SizeRemaining
            $pct = [math]::Round($usado / $vol.Size * 100, 1)
            $etiqueta = if ($vol.FileSystemLabel) { $vol.FileSystemLabel } else { [string]$p.Type }
            $aviso = if ($pct -ge 90) { '  <- CASI LLENO'; $problemas++ } elseif ($pct -ge 80) { '  <- poco espacio' } else { '' }
            Add-Texto ("  {0,-11} {1,-18} {2} {3,5}%  usado {4} de {5}, libre {6}{7}" -f $letra, $etiqueta, (Get-Barra $pct), $pct, (Format-GB $usado), (Format-GB $vol.Size), (Format-GB $vol.SizeRemaining), $aviso)
        } else {
            Add-Texto ("  {0,-11} {1,-18} {2} (particion del sistema/oculta)" -f $letra, [string]$p.Type, (Format-GB $p.Size))
        }
    }
    if (-not $partes) { Add-Texto "  (sin particiones - disco vacio o sin inicializar)" }

    $sinAsignar = $d.Size - $usadoParticiones
    if ($sinAsignar -gt 1GB) {
        Add-Texto ""
        Add-Texto ("ESPACIO SIN ASIGNAR: {0}  <- no lo estas usando. Puedes crear una unidad nueva" -f (Format-GB $sinAsignar))
        Add-Texto "                     en 'Administracion de discos' (diskmgmt.msc)."
    }
    Add-Texto ""
}

Add-Texto "=========================== RESUMEN =============================="
$total = ($discos | Measure-Object Size -Sum).Sum
Add-Texto ("Discos fisicos : {0}" -f @($discos).Count)
Add-Texto ("Capacidad total: {0}" -f (Format-GB $total))
if ($problemas -eq 0) {
    Add-Texto "Estado general : TODO BIEN"
} else {
    Add-Texto ("Estado general : REVISAR - {0} aviso(s) arriba" -f $problemas)
}
Add-Texto "=================================================================="

$salida | ForEach-Object { Write-Host $_ }

if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Discos_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $salida | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

if ([Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
