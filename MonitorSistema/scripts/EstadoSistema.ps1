# EstadoSistema.ps1
# Muestra la hora, el estado de la RAM y el estado de los discos duros.
# Uso: clic derecho > "Ejecutar con PowerShell", o desde PowerShell: .\EstadoSistema.ps1
# Opcional: .\EstadoSistema.ps1 -Guardar   (guarda el reporte en un .txt en esta carpeta)

param(
    [switch]$Guardar
)

$lineas = New-Object System.Collections.Generic.List[string]
function Add-Linea([string]$texto) { $script:lineas.Add($texto) }

$os = Get-CimInstance Win32_OperatingSystem

# --- Hora ---
$ahora = Get-Date
$uptime = $ahora - $os.LastBootUpTime
Add-Linea "=========================================="
Add-Linea "        ESTADO DEL SISTEMA"
Add-Linea "=========================================="
Add-Linea ("Equipo      : {0}" -f $env:COMPUTERNAME)
Add-Linea ("Fecha/Hora  : {0}" -f $ahora.ToString('dddd dd/MM/yyyy HH:mm:ss'))
Add-Linea ("Encendido   : {0} dias, {1} horas, {2} min" -f $uptime.Days, $uptime.Hours, $uptime.Minutes)
Add-Linea ""

# --- RAM ---
$ramTotalGB = [math]::Round($os.TotalVisibleMemorySize / 1MB, 2)
$ramLibreGB = [math]::Round($os.FreePhysicalMemory / 1MB, 2)
$ramUsadaGB = [math]::Round($ramTotalGB - $ramLibreGB, 2)
$ramPct     = [math]::Round(($ramUsadaGB / $ramTotalGB) * 100, 1)
if ($ramPct -ge 90) { $ramEstado = 'CRITICO' } elseif ($ramPct -ge 75) { $ramEstado = 'ALTO' } else { $ramEstado = 'OK' }

Add-Linea "---------------- MEMORIA RAM -------------"
Add-Linea ("Total       : {0} GB" -f $ramTotalGB)
Add-Linea ("En uso      : {0} GB ({1}%)" -f $ramUsadaGB, $ramPct)
Add-Linea ("Libre       : {0} GB" -f $ramLibreGB)
Add-Linea ("Estado      : {0}" -f $ramEstado)
Add-Linea ""

# --- Discos ---
Add-Linea "---------------- DISCOS ------------------"
$volumenes = Get-CimInstance Win32_LogicalDisk -Filter "DriveType=3"
foreach ($v in $volumenes) {
    $totalGB = [math]::Round($v.Size / 1GB, 2)
    $libreGB = [math]::Round($v.FreeSpace / 1GB, 2)
    $usadoGB = [math]::Round($totalGB - $libreGB, 2)
    $pct = if ($totalGB -gt 0) { [math]::Round(($usadoGB / $totalGB) * 100, 1) } else { 0 }
    if ($pct -ge 90) { $est = 'CRITICO' } elseif ($pct -ge 80) { $est = 'ALTO' } else { $est = 'OK' }
    Add-Linea ("Unidad {0}  : {1} GB usados de {2} GB ({3}%) - Libre {4} GB - {5}" -f $v.DeviceID, $usadoGB, $totalGB, $pct, $libreGB, $est)
}
Add-Linea ""

# Salud fisica de los discos (si Windows la reporta)
try {
    $fisicos = Get-PhysicalDisk -ErrorAction Stop
    Add-Linea "------------ SALUD DE LOS DISCOS ---------"
    foreach ($d in $fisicos) {
        Add-Linea ("{0} ({1}, {2} GB) : Salud = {3}, Estado = {4}" -f $d.FriendlyName, $d.MediaType, [math]::Round($d.Size / 1GB, 0), $d.HealthStatus, $d.OperationalStatus)
    }
} catch {
    Add-Linea "Salud de discos: no disponible en este equipo."
}
Add-Linea "=========================================="

# Mostrar en pantalla
$lineas | ForEach-Object { Write-Host $_ }

# Guardar si se pidio
if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Reporte_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $lineas | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

# Si se abrio con doble clic / "Ejecutar con PowerShell", esperar antes de cerrar
if ($Host.Name -eq 'ConsoleHost' -and -not $psISE -and [Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
