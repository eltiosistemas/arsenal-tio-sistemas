# Red.ps1
# Muestra que programas consumen mas red / ancho de banda (descarga y subida).
# Mide durante unos segundos el trafico real de cada conexion TCP de cada programa
# (usa las estadisticas internas de Windows, igual que el Monitor de recursos).
#
# NECESITA ADMINISTRADOR: si no lo es, el script pide permiso para reabrirse como admin.
#
# Uso:
#   .\Red.ps1                  -> mide 10 segundos
#   .\Red.ps1 -Segundos 30     -> mide mas tiempo (mas preciso)
#   .\Red.ps1 -Top 15          -> muestra mas programas
#   .\Red.ps1 -Guardar         -> ademas guarda el reporte en un .txt
#
# Nota: mide trafico TCP (web, descargas, streaming RTMP, juegos por TCP, etc.).
# El trafico UDP (algunas llamadas/juegos) aparece como "no atribuido" en el total.

param(
    [int]$Segundos = 10,
    [int]$Top = 10,
    [switch]$Guardar
)

$esAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $esAdmin) {
    Write-Host "Este script necesita permisos de Administrador para medir la red por programa."
    $argsTxt = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Segundos $Segundos -Top $Top"
    if ($Guardar) { $argsTxt += ' -Guardar' }
    try {
        Start-Process powershell.exe -Verb RunAs -ArgumentList $argsTxt -ErrorAction Stop
        Write-Host "Se abrio una ventana nueva como Administrador."
    } catch {
        Write-Host "No se dio permiso. Ejecutalo con clic derecho > 'Ejecutar como administrador'."
        Start-Sleep -Seconds 4
    }
    return
}

if (-not ('MonitorRed.TcpBw' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Net;
using System.Runtime.InteropServices;

namespace MonitorRed {
public class Conn {
    public string Key; public int Pid; public string Remote; public int RemotePort;
    public ulong In; public ulong Out;
}
public static class TcpBw {
    [StructLayout(LayoutKind.Sequential)] struct ROW4P { public uint state, localAddr, localPort, remoteAddr, remotePort, pid; }
    [StructLayout(LayoutKind.Sequential)] struct ROW4  { public uint state, localAddr, localPort, remoteAddr, remotePort; }
    [StructLayout(LayoutKind.Sequential)] struct ROW6P {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] localAddr; public uint localScope, localPort;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] remoteAddr; public uint remoteScope, remotePort, state, pid; }
    [StructLayout(LayoutKind.Sequential)] struct ROW6 { public uint state;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] localAddr; public uint localScope, localPort;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] remoteAddr; public uint remoteScope, remotePort; }
    [StructLayout(LayoutKind.Sequential)] struct ROD {
        public ulong DataBytesOut, DataSegsOut, DataBytesIn, DataSegsIn, SegsOut, SegsIn;
        public uint SoftErrors, SoftErrorReason, SndUna, SndNxt, SndMax; public ulong ThruBytesAcked;
        public uint RcvNxt; public ulong ThruBytesReceived; }

    [DllImport("iphlpapi.dll")] static extern uint GetExtendedTcpTable(IntPtr t, ref int size, bool order, int af, int cls, uint res);
    [DllImport("iphlpapi.dll")] static extern uint SetPerTcpConnectionEStats(ref ROW4 r, int type, IntPtr rw, uint v, uint size, uint off);
    [DllImport("iphlpapi.dll")] static extern uint GetPerTcpConnectionEStats(ref ROW4 r, int type, IntPtr rw, uint rwv, uint rws, IntPtr ros, uint rosv, uint ross, IntPtr rod, uint rodv, uint rods);
    [DllImport("iphlpapi.dll")] static extern uint SetPerTcp6ConnectionEStats(ref ROW6 r, int type, IntPtr rw, uint v, uint size, uint off);
    [DllImport("iphlpapi.dll")] static extern uint GetPerTcp6ConnectionEStats(ref ROW6 r, int type, IntPtr rw, uint rwv, uint rws, IntPtr ros, uint rosv, uint ross, IntPtr rod, uint rodv, uint rods);

    const int ESTATS_DATA = 1; const uint ESTABLISHED = 5;
    static int Port(uint p) { return (int)(((p & 0xFF) << 8) | ((p >> 8) & 0xFF)); }

    static IntPtr Table(int af, out int count) {
        int size = 0; GetExtendedTcpTable(IntPtr.Zero, ref size, false, af, 5, 0);
        IntPtr buf = Marshal.AllocHGlobal(size);
        if (GetExtendedTcpTable(buf, ref size, false, af, 5, 0) != 0) { Marshal.FreeHGlobal(buf); count = 0; return IntPtr.Zero; }
        count = Marshal.ReadInt32(buf); return buf;
    }

    public static List<Conn> Sample() {
        var list = new List<Conn>();
        IntPtr rw = Marshal.AllocHGlobal(1); Marshal.WriteByte(rw, 1);
        int rodSize = Marshal.SizeOf(typeof(ROD)); IntPtr rod = Marshal.AllocHGlobal(rodSize);
        try {
            int n; IntPtr t = Table(2, out n);
            if (t != IntPtr.Zero) {
                int rs = Marshal.SizeOf(typeof(ROW4P));
                for (int i = 0; i < n; i++) {
                    var p = (ROW4P)Marshal.PtrToStructure(new IntPtr(t.ToInt64() + 4 + i * rs), typeof(ROW4P));
                    if (p.state != ESTABLISHED) continue;
                    var r = new ROW4 { state = p.state, localAddr = p.localAddr, localPort = p.localPort, remoteAddr = p.remoteAddr, remotePort = p.remotePort };
                    SetPerTcpConnectionEStats(ref r, ESTATS_DATA, rw, 0, 1, 0);
                    if (GetPerTcpConnectionEStats(ref r, ESTATS_DATA, IntPtr.Zero, 0, 0, IntPtr.Zero, 0, 0, rod, 0, (uint)rodSize) != 0) continue;
                    var d = (ROD)Marshal.PtrToStructure(rod, typeof(ROD));
                    list.Add(new Conn { Key = "4|" + p.localAddr + ":" + p.localPort + "|" + p.remoteAddr + ":" + p.remotePort, Pid = (int)p.pid,
                        Remote = new IPAddress((long)p.remoteAddr).ToString(), RemotePort = Port(p.remotePort), In = d.DataBytesIn, Out = d.DataBytesOut });
                }
                Marshal.FreeHGlobal(t);
            }
            t = Table(23, out n);
            if (t != IntPtr.Zero) {
                int rs = Marshal.SizeOf(typeof(ROW6P));
                for (int i = 0; i < n; i++) {
                    var p = (ROW6P)Marshal.PtrToStructure(new IntPtr(t.ToInt64() + 4 + i * rs), typeof(ROW6P));
                    if (p.state != ESTABLISHED) continue;
                    var r = new ROW6 { state = p.state, localAddr = p.localAddr, localScope = p.localScope, localPort = p.localPort, remoteAddr = p.remoteAddr, remoteScope = p.remoteScope, remotePort = p.remotePort };
                    SetPerTcp6ConnectionEStats(ref r, ESTATS_DATA, rw, 0, 1, 0);
                    if (GetPerTcp6ConnectionEStats(ref r, ESTATS_DATA, IntPtr.Zero, 0, 0, IntPtr.Zero, 0, 0, rod, 0, (uint)rodSize) != 0) continue;
                    var d = (ROD)Marshal.PtrToStructure(rod, typeof(ROD));
                    string remote = new IPAddress(p.remoteAddr).ToString();
                    list.Add(new Conn { Key = "6|" + BitConverter.ToString(p.localAddr) + ":" + p.localPort + "|" + remote + ":" + p.remotePort, Pid = (int)p.pid,
                        Remote = remote, RemotePort = Port(p.remotePort), In = d.DataBytesIn, Out = d.DataBytesOut });
                }
                Marshal.FreeHGlobal(t);
            }
        } finally { Marshal.FreeHGlobal(rw); Marshal.FreeHGlobal(rod); }
        return list;
    }
}
}
'@
}

$ahora = Get-Date
$salida = New-Object System.Collections.Generic.List[string]
function Add-Texto([string]$t) { $script:salida.Add($t) }
function Format-Vel($bps) {
    $mbps = $bps * 8 / 1MB
    if ($bps -ge 1MB) { "{0:N2} MB/s ({1:N1} Mbps)" -f ($bps / 1MB), $mbps }
    elseif ($bps -ge 1KB) { "{0:N0} KB/s ({1:N2} Mbps)" -f ($bps / 1KB), $mbps }
    else { "{0:N0} B/s" -f $bps }
}
function Format-Bytes($b) { if ($b -ge 1GB) { "{0:N2} GB" -f ($b / 1GB) } elseif ($b -ge 1MB) { "{0:N1} MB" -f ($b / 1MB) } else { "{0:N0} KB" -f ($b / 1KB) } }
function Get-Barra([double]$pct) {
    $n = [math]::Round($pct / 5); if ($n -lt 0) { $n = 0 } elseif ($n -gt 20) { $n = 20 }
    '[' + ('#' * $n) + ('.' * (20 - $n)) + ']'
}

# Adaptadores fisicos activos (total real de la tarjeta de red)
$adaptadores = Get-NetAdapter -Physical | Where-Object Status -eq 'Up'
function Get-TotalAdaptadores {
    $r = 0; $s = 0
    foreach ($a in $adaptadores) { $st = Get-NetAdapterStatistics -Name $a.Name; $r += $st.ReceivedBytes; $s += $st.SentBytes }
    return @($r, $s)
}

Write-Host "Midiendo trafico de red durante $Segundos segundos... (usa internet normalmente)"
$m1 = @{}; foreach ($c in [MonitorRed.TcpBw]::Sample()) { $m1[$c.Key] = $c }
$a1 = Get-TotalAdaptadores
$t1 = Get-Date
Start-Sleep -Seconds $Segundos
$m2 = [MonitorRed.TcpBw]::Sample()
$a2 = Get-TotalAdaptadores
$dt = ((Get-Date) - $t1).TotalSeconds

# Deltas por conexion (las conexiones nuevas cuentan desde que se activo la medicion)
$deltas = foreach ($c in $m2) {
    $in = [double]$c.In; $out = [double]$c.Out
    if ($m1.ContainsKey($c.Key)) { $in -= $m1[$c.Key].In; $out -= $m1[$c.Key].Out }
    if ($in -lt 0) { $in = 0 }; if ($out -lt 0) { $out = 0 }
    if ($in + $out -gt 0) {
        [pscustomobject]@{ Pid = $c.Pid; Remote = $c.Remote; Puerto = $c.RemotePort; In = $in; Out = $out }
    }
}

$nombres = @{}; Get-Process | ForEach-Object { $nombres[$_.Id] = $_.ProcessName }
function Get-NombrePid($id) { if ($id -eq 4) { 'System' } elseif ($nombres.ContainsKey([int]$id)) { $nombres[[int]$id] } else { "PID $id" } }

$programas = $deltas | Group-Object { Get-NombrePid $_.Pid } | ForEach-Object {
    $in = ($_.Group | Measure-Object In -Sum).Sum; $out = ($_.Group | Measure-Object Out -Sum).Sum
    $destinos = $_.Group | Group-Object Remote | ForEach-Object {
        [pscustomobject]@{ IP = $_.Name; Bytes = ($_.Group | Measure-Object In -Sum).Sum + ($_.Group | Measure-Object Out -Sum).Sum }
    } | Sort-Object Bytes -Descending | Select-Object -First 3
    [pscustomobject]@{ Programa = $_.Name; In = $in; Out = $out; Total = $in + $out; Conexiones = $_.Count; Destinos = $destinos }
} | Sort-Object Total -Descending

$totIn  = [math]::Max(0, ($a2[0] - $a1[0]))
$totOut = [math]::Max(0, ($a2[1] - $a1[1]))
$tcpIn  = ($programas | Measure-Object In -Sum).Sum
$tcpOut = ($programas | Measure-Object Out -Sum).Sum

Add-Texto "=================================================================="
Add-Texto "          PROGRAMAS QUE MAS RED / ANCHO DE BANDA USAN"
Add-Texto "=================================================================="
Add-Texto ("Fecha/Hora : {0}   (medido durante {1:N0} s)" -f $ahora.ToString('dd/MM/yyyy HH:mm:ss'), $dt)
Add-Texto ("Adaptador  : {0}" -f (($adaptadores | ForEach-Object { "$($_.Name) ($($_.LinkSpeed))" }) -join ', '))
Add-Texto ""
Add-Texto "---------------- TOTAL DEL EQUIPO ----------------"
Add-Texto ("Descarga   : {0}   ({1} en el periodo)" -f (Format-Vel ($totIn / $dt)), (Format-Bytes $totIn))
Add-Texto ("Subida     : {0}   ({1} en el periodo)" -f (Format-Vel ($totOut / $dt)), (Format-Bytes $totOut))
Add-Texto ""

Add-Texto "---------------- TOP PROGRAMAS (descarga + subida) ----------------"
if ($programas) {
    $max = ($programas | Select-Object -First 1).Total
    $i = 0
    foreach ($p in ($programas | Select-Object -First $Top)) {
        $i++
        $pctTot = if (($tcpIn + $tcpOut) -gt 0) { $p.Total / ($tcpIn + $tcpOut) * 100 } else { 0 }
        Add-Texto ("{0,2}. {1,-26} {2} {3,5:N1}% del trafico" -f $i, $p.Programa, (Get-Barra $pctTot), $pctTot)
        Add-Texto ("      Descarga: {0,-24} Subida: {1}" -f (Format-Vel ($p.In / $dt)), (Format-Vel ($p.Out / $dt)))
        Add-Texto ("      Total   : {0} en {1} conexion(es) activas" -f (Format-Bytes $p.Total), $p.Conexiones)
        Add-Texto ("      Hacia   : {0}" -f (($p.Destinos | ForEach-Object { "$($_.IP) ($(Format-Bytes $_.Bytes))" }) -join ', '))
    }
} else {
    Add-Texto "Ningun programa uso la red durante la medicion."
}
Add-Texto ""

$noIn = [math]::Max(0, $totIn - $tcpIn); $noOut = [math]::Max(0, $totOut - $tcpOut)
if (($noIn + $noOut) -gt 100KB) {
    Add-Texto "---------------- TRAFICO NO ATRIBUIDO ----------------"
    Add-Texto ("Descarga {0}, subida {1}  (velocidad: {2} / {3})" -f (Format-Bytes $noIn), (Format-Bytes $noOut), (Format-Vel ($noIn / $dt)), (Format-Vel ($noOut / $dt)))
    Add-Texto "Es trafico UDP (streaming en vivo, llamadas, juegos, QUIC de navegadores) que Windows"
    Add-Texto "no reporta por programa. Programas con puertos UDP abiertos ahora mismo:"
    $udpProg = Get-NetUDPEndpoint | Where-Object { $_.LocalAddress -notmatch '^(127\.|::1$)' -and $_.OwningProcess -gt 4 } |
        ForEach-Object { Get-NombrePid $_.OwningProcess } | Where-Object { $_ -notin 'svchost', 'System', 'lsass' } | Group-Object | Sort-Object Count -Descending
    Add-Texto ("  {0}" -f (($udpProg | ForEach-Object { $_.Name }) -join ', '))
    Add-Texto ""
}

Add-Texto "=========================== CONCLUSION ==========================="
if ($programas) {
    $top1 = $programas | Select-Object -First 1
    Add-Texto ("El que mas red usa: {0}  (bajando {1}, subiendo {2})" -f $top1.Programa, (Format-Vel ($top1.In / $dt)), (Format-Vel ($top1.Out / $dt)))
} else {
    Add-Texto "La red esta tranquila."
}
Add-Texto "=================================================================="

$salida | ForEach-Object { Write-Host $_ }

if ($Guardar) {
    $archivo = Join-Path $PSScriptRoot ("Red_{0}.txt" -f $ahora.ToString('yyyy-MM-dd_HH-mm-ss'))
    $salida | Out-File -FilePath $archivo -Encoding utf8
    Write-Host ""
    Write-Host "Reporte guardado en: $archivo"
}

if ([Environment]::GetCommandLineArgs() -match '-File') {
    Write-Host ""
    Write-Host "Presiona Enter para cerrar..."
    [void][Console]::ReadLine()
}
