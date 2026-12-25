# Procesos.ps1
# Muestra que programas consumen mas recursos: CPU, RAM y disco.
# Mide durante unos segundos para dar el consumo REAL de CPU y disco en ese momento.
#
# Uso:
#   .\Procesos.ps1                 -> mide 3 segundos, muestra el top 10
#   .\Procesos.ps1 -Segundos 10    -> mide mas tiempo (mas preciso)
#   .\Procesos.ps1 -Top 20         -> muestra mas programas
#   .\Procesos.ps1 -Guardar        -> ademas guarda el reporte en un .txt

param(
    [int]$Segundos = 3,
    [int]$Top = 10,
    [switch]$Guardar
)

$ahora = Get-Date
$salida = New-Object System.Collections.Generic.List[string]
function Add-Texto([string]$t) { $script:salida.Add($t) }
function Format-MB($bytes) { if ($bytes -ge 1GB) { "{0:N2} GB" -f ($bytes / 1GB) } else { "{0:N0} MB" -f ($bytes / 1MB) } }
function Format-Vel($bps)  { if ($bps -ge 1MB) { "{0:N1} MB/s" -f ($bps / 1MB) } elseif ($bps -ge 1KB) { "{0:N0} KB/s" -f ($bps / 1KB) } else { "0 KB/s" } }
function Get-Barra([double]$pct) {
    $n = [math]::Round($pct / 5); if ($n -lt 0) { $n = 0 } elseif ($n -gt 20) { $n = 20 }
    '[' + ('#' * $n) + ('.' * (20 - $n)) + ']'
}

$nucleos = [Environment]::ProcessorCount
$os = Get-CimInstance Win32_OperatingSystem
$ramTotal = $os.TotalVisibleMemorySize * 1KB

Write-Host "Midiendo consumo durante $Segundos segundos..."

# --- Primera muestra ---
$cpu1 = @{}
Get-Process | ForEach-Object { try { $cpu1[$_.Id] = $_.TotalProcessorTime.TotalMilliseconds } catch {} }
$io1 = @{}
Get-CimInstance Win32_PerfRawData_PerfProc_Process | Where-Object { $_.IDProcess -gt 0 } | ForEach-Object { $io1[[int]$_.IDProcess] = [double]$_.IODataBytesPersec }
$t1 = Get-Date
$cpuTotal = (Get-CimInstance Win32_Processor | Measure-Object LoadPercentage -Average).Average

Start-Sleep -Seconds $Segundos

# --- Segunda muestra ---
$t2 = Get-Date
$dt = ($t2 - $t1).TotalMilliseconds
$io2 = @{}
Get-CimInstance Win32_PerfRawData_PerfProc_Process | Where-Object { $_.IDProcess -gt 0 } | ForEach-Object { $io2[[int]$_.IDProcess] = [double]$_.IODataBytesPersec }
$cpuTotal2 = (Get-CimInstance Win32_Processor | Measure-Object LoadPercentage -Average).Average

$filas = foreach ($p in Get-Process) {
    if ($p.Id -eq 0) { continue }
    $cpuPct = 0
    try {
        if ($cpu1.ContainsKey($p.Id)) {
            $cpuPct = ($p.TotalProcessorTime.TotalMilliseconds - $cpu1[$p.Id]) / $dt / $nucleos * 100
        }
    } catch {}
    $disco = 0
    if ($io1.ContainsKey($p.Id) -and $io2.ContainsKey($p.Id)) { $disco = ($io2[$p.Id] - $io1[$p.Id]) / ($dt / 1000) }
    if ($disco -lt 0) { $disco = 0 }
    [pscustomobject]@{
        Nombre = $p.ProcessName
        PID    = $p.Id
        CPU    = [math]::Max(0, $cpuPct)
        RAM    = $p.WorkingSet64
        Disco  = $disco
        Titulo = $p.MainWindowTitle
    }
}

# Agrupar por programa (ej: chrome abre muchos procesos)
$programas = $filas | Group-Object Nombre | ForEach-Object {
    [pscustomobject]@{
        Programa  = $_.Name
        Procesos  = $_.Count
        CPU       = ($_.Group | Measure-Object CPU -Sum).Sum
        RAM       = ($_.Group | Measure-Object RAM -Sum).Sum
        Disco     = ($_.Group | Measure-Object Disco -Sum).Sum
    }
}

$ramLibre = $os.FreePhysicalMemory * 1KB
$ramUsada = $ramTotal - $ramLibre
$ramPct = [math]::Round($ramUsada / $ramTotal * 100, 1)
$cpuGlobal = [math]::Round((($cpuTotal + $cpuTotal2) / 2), 0)

Add-Texto "=================================================================="
Add-Texto "            PROGRAMAS QUE MAS RECURSOS CONSUMEN"
Add-Texto "=================================================================="
Add-Texto ("Fecha/Hora : {0}   (medido durante {1} s)" -f $ahora.ToString('dd/MM/yyyy HH:mm:ss'), $Segundos)
Add-Texto ("CPU total  : {0} {1}%  ({2} nucleos)" -f (Get-Barra $cpuGlobal), $cpuGlobal, $nucleos)
Add-Texto ("RAM total  : {0} {1}%  ({2} de {3})" -f (Get-Barra $ramPct), $ramPct, (Format-MB $ramUsada), (Format-MB $ramTotal))
Add-Texto ("Procesos   : {0} procesos de {1} programas" -f @($filas).Count, @($programas).Count)
Add-Texto ""

Add-Texto "---------------- TOP CPU (procesador) ----------------"
Add-Texto ("{0,-30} {1,4} {2,8}  {3}" -f 'Programa', 'Proc', 'CPU', '')
$programas | Sort-Object CPU -Descending | Select-Object -First $Top | ForEach-Object {
    Add-Texto ("{0,-30} {1,4} {2,7:N1}%  {3}" -f $_.Programa, $_.Procesos, $_.CPU, (Get-Barra $_.CPU))
}
Add-Texto ""

Add-Texto "---------------- TOP RAM (memoria) ----------------"
Add-Texto ("{0,-30} {1,4} {2,10}  {3}" -f 'Programa', 'Proc', 'RAM', '% del total')
$programas | Sort-Object RAM -Descending | Select-Object -First $Top | ForEach-Object {
    $pct = $_.RAM / $ramTotal * 100
    Add-Texto ("{0,-30} {1,4} {2,10}  {3} {4:N1}%" -f $_.Programa, $_.Procesos, (Format-MB $_.RAM), (Get-Barra $pct), $pct)
}
Add-Texto ""

Add-Texto "---------------- TOP DISCO (lectura + escritura) ----------------"
$topDisco = $programas | Where-Object { $_.Disco -ge 1KB } | Sort-Object Disco -Descending | Select-Object -First $Top
if ($topDisco) {
    Add-Texto ("{0,-30} {1,4} {2,12}" -f 'Programa', 'Proc', 'Velocidad')
    $topDisco | ForEach-Object { Add-Texto ("{0,-30} {1,4} {2,12}" -f $_.Programa, $_.Procesos, (Format-Vel $_.Disco)) }
} else {
    Add-Texto "Ningun programa esta usando el disco de forma notable."
}
Add-Texto ""

# Conclusion
$topCpu = $programas | Where-Object { $_.Programa -ne 'Idle' } | Sort-Object CPU -Descending | Select-Object -First 1
$topRam = $programas | Sort-Object RAM -Descending | Select-Object -First 1
Add-Texto "=========================== CONCLUSION ==========================="
Add-Texto ("Mas CPU : {0} ({1:N1}%)" -f $topCpu.Programa, $topCpu.CPU)
Add-Texto ("Mas RAM : {0} ({1})" -f $topRam.Programa, (Format-MB $topRam.RAM))
if ($cpuGlobal -ge 85) { Add-Texto "Aviso   : el procesador esta casi al maximo; cierra lo que no uses." }
if ($ramPct -ge 85)    { Add-Texto "Aviso   : la RAM esta casi llena; el equipo puede ir lento." }
if ($cpuGlobal -lt 85 -and $ramPct -lt 85) { Add-Texto "Estado  : el equipo tiene recursos de sobra." }
Add-Texto "=================================================================="

$salida | ForEach-Object { Write-Host $_ }

if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Procesos_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $salida | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

if ([Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
