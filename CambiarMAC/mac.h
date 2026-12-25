// =====================================================================
//  mac.h - Leer, cambiar y restaurar la MAC de las tarjetas de red
//
//  Cómo lo hace Windows (igual que "Propiedades > Avanzado > Dirección
//  de red" del administrador de dispositivos):
//   1) El driver lee el valor "NetworkAddress" (12 dígitos hex) de su
//      clave en HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-...}\00XX
//   2) Hay que reiniciar la tarjeta (desactivar/activar) para que lo lea.
//   3) Volver a la original = borrar ese valor y reiniciar otra vez.
//  La MAC de fábrica se lee de MIB_IF_ROW2.PermanentPhysicalAddress.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <iphlpapi.h>
#include <setupapi.h>
#include <thread>
#include <mutex>

static const GUID kGUID_DEVCLASS_NET = { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
static const wchar_t* kNetClassKey = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";

// ---------------------------------------------------------------------
//  Texto de MACs
// ---------------------------------------------------------------------
static std::wstring MacText(const BYTE* b, const wchar_t* sep = L":") {
    std::wstring s;
    for (int i = 0; i < 6; ++i) { if (i && sep) s += sep; s += Fmt(L"%02X", b[i]); }
    return s;
}
// Acepta 0A1B2C3D4E5F, 0A:1B:..., 0A-1B-..., 0a1b.2c3d.4e5f y espacios
static bool ParseMac(const std::wstring& in, BYTE out[6]) {
    std::wstring hex;
    for (wchar_t c : in) {
        if (iswxdigit(c)) hex += c;
        else if (c == L':' || c == L'-' || c == L'.' || c == L' ') continue;
        else return false;
    }
    if (hex.size() != 12) return false;
    for (int i = 0; i < 6; ++i) out[i] = (BYTE)wcstoul(hex.substr(i * 2, 2).c_str(), nullptr, 16);
    return true;
}
static bool MacEq(const BYTE* a, const BYTE* b) { return memcmp(a, b, 6) == 0; }
static bool MacZero(const BYTE* b) { static const BYTE z[6] = {}; return MacEq(b, z); }
static bool IsLocalAdmin(const BYTE* b) { return (b[0] & 2) != 0; }
static bool IsMulticast(const BYTE* b) { return (b[0] & 1) != 0; }

// ---------------------------------------------------------------------
//  Adaptadores
// ---------------------------------------------------------------------
struct Adapter {
    std::wstring guid, name, desc, regKey, regValue, ipv4;
    BYTE cur[6] = {}, perm[6] = {};
    bool hasPerm = false, wifi = false, hardware = false, up = false, driverParam = false;
    ULONG ifType = 0;
    ULONG64 speed = 0;
    bool Changed() const { return !regValue.empty(); }
    bool DiffersFromPerm() const { return hasPerm && !MacEq(cur, perm); }
};

struct RegEntry { std::wstring key, guid, value, desc; bool param = false; };

static std::vector<RegEntry> ReadNetClass() {
    std::vector<RegEntry> r;
    HKEY cls;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNetClassKey, 0, KEY_READ, &cls) != ERROR_SUCCESS) return r;
    for (DWORD i = 0;; ++i) {
        wchar_t name[64];
        DWORD nl = 64;
        LONG e = RegEnumKeyExW(cls, i, name, &nl, nullptr, nullptr, nullptr, nullptr);
        if (e == ERROR_NO_MORE_ITEMS) break;
        if (e != ERROR_SUCCESS || nl != 4 || !iswdigit(name[0])) continue;
        HKEY k;
        if (RegOpenKeyExW(cls, name, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        auto str = [&](const wchar_t* v) {
            wchar_t b[512] = {};
            DWORD sz = sizeof(b) - 2, t = 0;
            return RegQueryValueExW(k, v, nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && (t == REG_SZ || t == REG_EXPAND_SZ) ? std::wstring(b) : std::wstring();
        };
        RegEntry en;
        en.key = name;
        en.guid = str(L"NetCfgInstanceId");
        en.value = TrimSpaces(str(L"NetworkAddress"));
        en.desc = str(L"DriverDesc");
        HKEY p;
        if (RegOpenKeyExW(k, L"Ndi\\params\\NetworkAddress", 0, KEY_READ, &p) == ERROR_SUCCESS) { en.param = true; RegCloseKey(p); }
        RegCloseKey(k);
        if (!en.guid.empty()) r.push_back(en);
    }
    RegCloseKey(cls);
    return r;
}

static std::vector<Adapter> ListAdapters() {
    std::vector<Adapter> out;
    ULONG sz = 64 * 1024;
    std::vector<BYTE> buf;
    ULONG e = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 4 && e == ERROR_BUFFER_OVERFLOW; ++tries) {
        buf.resize(sz);
        e = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &sz);
    }
    if (e != NO_ERROR) return out;
    auto reg = ReadNetClass();
    for (auto* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL || a->PhysicalAddressLength != 6) continue;
        Adapter d;
        d.guid = Utf8ToW(a->AdapterName);
        d.name = a->FriendlyName ? a->FriendlyName : L"";
        d.desc = a->Description ? a->Description : L"";
        memcpy(d.cur, a->PhysicalAddress, 6);
        d.up = a->OperStatus == IfOperStatusUp;
        d.ifType = a->IfType;
        d.wifi = a->IfType == IF_TYPE_IEEE80211;
        if (d.up && a->ReceiveLinkSpeed && a->ReceiveLinkSpeed != (ULONG64)-1) d.speed = a->ReceiveLinkSpeed;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
            if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET) {
                const BYTE* p = (const BYTE*)&((sockaddr_in*)u->Address.lpSockaddr)->sin_addr;
                d.ipv4 = Fmt(L"%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
                break;
            }
        MIB_IF_ROW2 row = {};
        row.InterfaceLuid = a->Luid;
        if (GetIfEntry2(&row) == NO_ERROR) {
            if (row.PhysicalAddressLength == 6) memcpy(d.perm, row.PermanentPhysicalAddress, 6);
            d.hasPerm = !MacZero(d.perm);
            d.hardware = row.InterfaceAndOperStatusFlags.HardwareInterface != 0;
            if ((int)row.PhysicalMediumType == 9 /*NdisPhysicalMediumNative802_11*/) d.wifi = true;
        }
        for (auto& r : reg)
            if (EqualsI(r.guid, d.guid)) { d.regKey = r.key; d.regValue = r.value; d.driverParam = r.param; break; }
        out.push_back(d);
    }
    std::stable_sort(out.begin(), out.end(), [](const Adapter& x, const Adapter& y) {
        if (x.hardware != y.hardware) return x.hardware;
        if (x.up != y.up) return x.up;
        return _wcsicmp(x.name.c_str(), y.name.c_str()) < 0;
    });
    return out;
}

// ---------------------------------------------------------------------
//  Cambiar (hace falta administrador)
// ---------------------------------------------------------------------
static std::wstring WinErr(DWORD e) {
    wchar_t* m = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
    std::wstring s = m ? TrimSpaces(m) : Fmt(L"error %lu", e);
    if (m) LocalFree(m);
    return s;
}

// value vacío = borrar (volver a la original)
static bool SetRegMac(const std::wstring& key, const std::wstring& value, std::wstring& err) {
    HKEY k;
    LONG e = RegOpenKeyExW(HKEY_LOCAL_MACHINE, (std::wstring(kNetClassKey) + L"\\" + key).c_str(), 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &k);
    if (e != ERROR_SUCCESS) { err = e == ERROR_ACCESS_DENIED ? L"hace falta abrir el programa como administrador" : WinErr(e); return false; }
    if (value.empty()) {
        e = RegDeleteValueW(k, L"NetworkAddress");
        if (e == ERROR_FILE_NOT_FOUND) e = ERROR_SUCCESS;
    } else
        e = RegSetValueExW(k, L"NetworkAddress", 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    if (e != ERROR_SUCCESS) { err = WinErr(e); return false; }
    return true;
}

static bool ChangeState(HDEVINFO devs, SP_DEVINFO_DATA* dd, DWORD state) {
    SP_PROPCHANGE_PARAMS p = {};
    p.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    p.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
    p.StateChange = state;
    p.Scope = DICS_FLAG_GLOBAL;
    return SetupDiSetClassInstallParamsW(devs, dd, &p.ClassInstallHeader, sizeof(p)) && SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, devs, dd);
}

// Reinicia el dispositivo cuya clave de driver acaba en regKey ("0007").
// hard = desactivar y activar (más fuerte que DICS_PROPCHANGE)
static bool RestartDevice(const std::wstring& regKey, bool hard, bool& needReboot, std::wstring& err) {
    needReboot = false;
    HDEVINFO devs = SetupDiGetClassDevsW(&kGUID_DEVCLASS_NET, nullptr, nullptr, DIGCF_PRESENT);
    if (devs == INVALID_HANDLE_VALUE) { err = WinErr(GetLastError()); return false; }
    bool found = false, ok = false;
    SP_DEVINFO_DATA dd = {};
    dd.cbSize = sizeof(dd);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &dd); ++i) {
        wchar_t drv[256] = {};
        if (!SetupDiGetDeviceRegistryPropertyW(devs, &dd, SPDRP_DRIVER, nullptr, (BYTE*)drv, sizeof(drv) - 2, nullptr)) continue;
        std::wstring d = drv;
        size_t k = d.rfind(L'\\');
        if (k == std::wstring::npos || !EqualsI(d.substr(k + 1), regKey)) continue;
        found = true;
        if (hard) {
            ok = ChangeState(devs, &dd, DICS_DISABLE);
            if (ok) Sleep(800);
            ok = ChangeState(devs, &dd, DICS_ENABLE) && ok;
        } else
            ok = ChangeState(devs, &dd, DICS_PROPCHANGE);
        if (!ok) err = WinErr(GetLastError());
        SP_DEVINSTALL_PARAMS_W ip = {};
        ip.cbSize = sizeof(ip);
        if (SetupDiGetDeviceInstallParamsW(devs, &dd, &ip) && (ip.Flags & (DI_NEEDREBOOT | DI_NEEDRESTART))) needReboot = true;
        break;
    }
    SetupDiDestroyDeviceInfoList(devs);
    if (!found) err = L"no se encontró el dispositivo (¿está desactivado?)";
    return found && ok;
}

// Espera a que la tarjeta vuelva y devuelve su MAC (si expected, hasta que coincida)
static bool WaitAdapter(const std::wstring& guid, const BYTE* expected, BYTE out[6], int ms) {
    ULONGLONG t0 = GetTickCount64();
    bool seen = false;
    do {
        for (auto& a : ListAdapters())
            if (EqualsI(a.guid, guid)) {
                memcpy(out, a.cur, 6);
                seen = true;
                if (!expected || MacEq(a.cur, expected)) return true;
            }
        Sleep(400);
    } while (GetTickCount64() - t0 < (ULONGLONG)ms);
    return seen && !expected;
}

// ---------------------------------------------------------------------
//  Historial
// ---------------------------------------------------------------------
static std::wstring HistoryPath() {
    std::wstring d = ExpandEnv(L"%LOCALAPPDATA%\\tio.sistemas\\CambiarMAC");
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    return d + L"\\historial.txt";
}
static void HistoryAdd(const std::wstring& line) {
    static std::mutex mx;
    std::lock_guard<std::mutex> lk(mx);
    HANDLE f = CreateFileW(HistoryPath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    if (GetFileSize(f, nullptr) == 0) { DWORD w; WriteFile(f, "\xEF\xBB\xBF", 3, &w, nullptr); }
    std::string u = WToUtf8(NowStamp(L"%04d-%02d-%02d %02d:%02d:%02d") + L"  " + line + L"\r\n");
    DWORD w;
    WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(f);
}

// ---------------------------------------------------------------------
//  Trabajo completo: escribir, reiniciar, comprobar
// ---------------------------------------------------------------------
struct JobResult {
    std::wstring guid, name, msg;
    bool ok = false;
};

// newValue: 12 hex = poner esa MAC · vacío = volver a la original · "*" = solo reiniciar
static JobResult RunChange(const Adapter& a, const std::wstring& newValue) {
    JobResult r;
    r.guid = a.guid;
    r.name = a.name;
    if (a.regKey.empty()) { r.msg = L"No encontré la clave del driver de esta tarjeta en el registro"; return r; }
    bool onlyRestart = newValue == L"*";
    std::wstring err;
    if (!onlyRestart && !SetRegMac(a.regKey, newValue, err)) { r.msg = L"No se pudo guardar: " + err; return r; }
    BYTE want[6] = {}, got[6] = {};
    const BYTE* expected = nullptr;
    if (onlyRestart) expected = nullptr;
    else if (!newValue.empty()) { ParseMac(newValue, want); expected = want; }
    else if (a.hasPerm) { memcpy(want, a.perm, 6); expected = want; }
    bool reboot = false;
    if (!RestartDevice(a.regKey, false, reboot, err)) {
        // a veces DICS_PROPCHANGE falla: probar desactivar/activar
        std::wstring err2;
        if (!RestartDevice(a.regKey, true, reboot, err2)) {
            r.msg = L"Guardado, pero no se pudo reiniciar la tarjeta (" + err + L"). Desactívala y actívala a mano o reinicia el PC.";
            HistoryAdd(a.name + L": " + (newValue.empty() ? L"original" : newValue) + L"  (sin reiniciar: " + err + L")");
            return r;
        }
    }
    Sleep(1000);
    bool match = WaitAdapter(a.guid, expected, got, 12000);
    if (!match && expected) {
        bool rb2 = false;
        std::wstring e2;
        if (RestartDevice(a.regKey, true, rb2, e2)) { reboot = reboot || rb2; Sleep(1000); match = WaitAdapter(a.guid, expected, got, 12000); }
    }
    std::wstring before = MacText(a.cur), after = MacZero(got) ? L"?" : MacText(got);
    if (onlyRestart) {
        r.ok = match;
        r.msg = match ? L"Tarjeta reiniciada · MAC " + after : L"La tarjeta no volvió a aparecer todavía";
    } else if (match) {
        r.ok = true;
        r.msg = newValue.empty() ? L"Vuelta a la original: " + before + L" → " + after : L"Hecho: " + before + L" → " + after;
    } else if (reboot) {
        r.ok = true;
        r.msg = L"Guardado. Windows pide reiniciar el PC para aplicarlo.";
    } else {
        r.msg = newValue.empty() ? L"Se borró el valor, pero la tarjeta sigue con " + after
              : L"El driver no aceptó " + MacText(want) + L" (sigue " + after + L"). " + (a.wifi ? L"En Wi-Fi usa una MAC cuyo 2º dígito sea 2, 6, A o E." : L"Prueba otra MAC.");
        if (!newValue.empty()) SetRegMac(a.regKey, a.regValue, err);   // deja el registro como estaba
    }
    HistoryAdd(a.name + L" [" + a.desc + L"]: " + (onlyRestart ? L"reinicio" : before + L" → " + (newValue.empty() ? L"ORIGINAL " : L"") + after) + (r.ok ? L"" : L"  (FALLÓ: " + r.msg + L")"));
    return r;
}

// Borra NetworkAddress de TODAS las tarjetas (también las desactivadas) y reinicia las presentes
static JobResult RunRestoreAll() {
    JobResult r;
    int done = 0, fail = 0;
    std::wstring err;
    auto present = ListAdapters();
    for (auto& e : ReadNetClass()) {
        if (e.value.empty()) continue;
        if (!SetRegMac(e.key, L"", err)) { ++fail; continue; }
        ++done;
        bool reboot;
        std::wstring e2;
        for (auto& a : present) if (EqualsI(a.guid, e.guid)) { RestartDevice(e.key, false, reboot, e2); break; }
        HistoryAdd(e.desc + L": ORIGINAL (volver todas)");
    }
    Sleep(1500);
    r.ok = fail == 0;
    r.msg = done == 0 && fail == 0 ? L"Ninguna tarjeta tenía la MAC cambiada" : Fmt(L"%d tarjeta(s) vueltas a la original", done) + (fail ? Fmt(L", %d con error: ", fail) + err : L"");
    return r;
}

static std::wstring RandomMac(const Adapter& a, bool keepVendor) {
    BYTE b[6];
    for (int tries = 0; tries < 20; ++tries) {
        BCryptGenRandom(nullptr, b, 6, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (keepVendor && a.hasPerm && !a.wifi) memcpy(b, a.perm, 3);
        else b[0] = (BYTE)((b[0] & 0xFC) | 0x02);   // administrada localmente y unicast (x2, x6, xA, xE)
        if (!MacEq(b, a.cur) && !MacEq(b, a.perm)) break;
    }
    return MacText(b, nullptr);
}
