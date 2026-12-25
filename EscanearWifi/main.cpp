// =====================================================================
//  EscanearWifi - Monitor de redes WiFi cercanas (Win32, modo oscuro)
//  Created by @tio.sistemas (TikTok)
//
//  Usa la API Native WiFi de Windows (wlanapi.dll):
//    WlanOpenHandle / WlanEnumInterfaces  -> abrir el servicio y el adaptador
//    WlanScan + WlanRegisterNotification  -> pedir un escaneo y saber cuándo termina
//    WlanGetNetworkBssList                -> cada punto de acceso (BSSID) a la vista,
//                                            con su señal, frecuencia y los "Information
//                                            Elements" del beacon (seguridad, WiFi 4/5/6,
//                                            ancho de canal, nombre del router por WPS)
//    WlanQueryInterface                   -> a qué red estás conectado
//  Solo escucha lo que los routers anuncian: no se conecta a nada ni envía paquetes raros.
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_LBLFILTER = 101, IDC_FILTER, IDC_BAND, IDC_AUTO, IDC_GONE, IDC_IFACE, IDC_SCAN, IDC_SAVE,
    IDC_LIST, IDC_STATUS, IDC_INFO,
    IDM_COPYROW = 201, IDM_COPYSSID, IDM_COPYBSSID, IDM_REFRESH, IDM_FOCUSFILTER, IDM_CLEARFILTER, IDM_SAVE,
};
enum { TIMER_SAMPLE = 1, TIMER_SCAN = 2 };
enum { WM_APP_WLAN = WM_APP + 1 };   // wParam = código de notificación de WLAN

static const int kScanEveryMs = 10000;
#ifndef ERROR_NDIS_DOT11_POWER_STATE_INVALID
#define ERROR_NDIS_DOT11_POWER_STATE_INVALID ((DWORD)0x80342002L)   // radio WiFi apagada
#endif

// ---------------------------------------------------------------------
//  Columnas
// ---------------------------------------------------------------------
enum { C_SSID, C_BSSID, C_SIGNAL, C_DBM, C_CH, C_BAND, C_WIDTH, C_SEC, C_STD, C_WPS, C_FIRST, C_STATE, NCOLS };

struct ColDef { const wchar_t* name; int w; int fmt; bool descFirst; };
static const ColDef kCols[NCOLS] = {
    { L"Red (SSID)",              170, LVCFMT_LEFT,  false },
    { L"BSSID (MAC del router)",  140, LVCFMT_LEFT,  false },
    { L"Se\u00f1al",               95, LVCFMT_LEFT,  true  },
    { L"dBm",                      55, LVCFMT_RIGHT, true  },
    { L"Canal",                    55, LVCFMT_RIGHT, false },
    { L"Banda",                    65, LVCFMT_LEFT,  false },
    { L"Ancho",                    65, LVCFMT_RIGHT, true  },
    { L"Seguridad",               195, LVCFMT_LEFT,  true  },
    { L"Est\u00e1ndar",           100, LVCFMT_LEFT,  true  },
    { L"Router (WPS)",            175, LVCFMT_LEFT,  false },
    { L"Primera vez",              80, LVCFMT_LEFT,  false },
    { L"Estado",                  115, LVCFMT_LEFT,  false },
};

// ---------------------------------------------------------------------
//  Datos de cada punto de acceso
// ---------------------------------------------------------------------
struct Bss {
    std::wstring mac, ssid;
    bool hidden = false;
    int rssi = 0, quality = 0, maxQ = 0;
    int freq = 0, channel = 0, band = 0;      // band: 24, 5 o 6 (GHz)
    int width = 20;                           // MHz
    std::wstring sec, stdName, wps;
    int secLevel = 0;                         // 0 abierta, 1 WEP, 2 WPA, 3 WPA2, 4 WPA2/3, 5 WPA3
    int stdLevel = 0;                         // 1 b/g/a, 4 n, 5 ac, 6 ax, 7 be
    bool ent = false;
    ULONGLONG first = 0, last = 0;
    SYSTEMTIME firstTime = {};
    bool present = false, initial = false;
};

static std::map<std::wstring, Bss> g_bss;

struct Iface { GUID guid; std::wstring name; };
static HANDLE g_wlan = nullptr;
static std::vector<Iface> g_ifaces;
static int g_ifIdx = -1;
static std::wstring g_ifState, g_err;
static bool g_connected = false;
static std::wstring g_connMac, g_connSsid;
static ULONG g_connRxKbps = 0;
static ULONGLONG g_startTick = 0, g_scanStart = 0;
static bool g_scanBusy = false, g_haveScanTime = false;
static SYSTEMTIME g_scanTime = {};

// Opciones de la vista
static bool g_autoScan = true, g_showGone = true;
static int g_bandFilter = 0;                  // 0 todas, 24, 5, 6
static std::vector<std::wstring> g_terms;

// Controles
static HWND g_hLblFilter, g_hFilter, g_hBand, g_hAuto, g_hGone, g_hIface, g_hScan, g_hSave, g_hList, g_hStatus, g_hInfo;
static HACCEL g_hAccel;

// ---------------------------------------------------------------------
//  Utilidades de WiFi
// ---------------------------------------------------------------------
static std::wstring MacText(const UCHAR* m) {
    return Fmt(L"%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static std::wstring SsidText(const DOT11_SSID& s, bool& hidden) {
    ULONG n = std::min<ULONG>(s.uSSIDLength, 32);
    bool allZero = true;
    for (ULONG i = 0; i < n; ++i) if (s.ucSSID[i]) { allZero = false; break; }
    hidden = n == 0 || allZero;
    if (hidden) return L"";
    std::wstring w = Utf8ToW(std::string((const char*)s.ucSSID, n));
    for (auto& c : w) if (c < 32) c = L'?';
    return w;
}

static void ChannelOf(int mhz, int& ch, int& band) {
    ch = 0;
    band = 0;
    if (mhz == 2484) { ch = 14; band = 24; }
    else if (mhz >= 2400 && mhz < 2500) { ch = (mhz - 2407) / 5; band = 24; }
    else if (mhz >= 5925 && mhz <= 7125) { ch = (mhz - 5950) / 5; band = 6; }
    else if (mhz >= 4900 && mhz < 5925) { ch = (mhz - 5000) / 5; band = 5; }
}

static std::wstring BandText(int band) {
    return band == 24 ? L"2.4 GHz" : band == 5 ? L"5 GHz" : band == 6 ? L"6 GHz" : L"?";
}

static std::wstring Printable(const BYTE* p, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) if (p[i] >= 32 && p[i] < 127) s += (char)p[i];
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return Utf8ToW(s);
}

// Lee los Information Elements del beacon: seguridad, estándar, ancho y datos WPS
static void ParseIEs(const BYTE* p, ULONG n, Bss& b, bool privacy, int phy) {
    bool rsn = false, wpa1 = false, psk = false, sae = false, owe = false, ent = false, suiteB = false;
    bool ht = false, vht = false, he = false, eht = false;
    bool ccmp = false, tkip = false, gcmp = false;
    int width = 20;
    std::wstring wpsMan, wpsModel, wpsNum, wpsDev;

    auto cipher = [&](const BYTE* s) {
        if (s[3] == 4 || s[3] == 10) ccmp = true;
        else if (s[3] == 2) tkip = true;
        else if (s[3] == 8 || s[3] == 9) gcmp = true;
    };

    ULONG i = 0;
    while (i + 2 <= n) {
        BYTE id = p[i], len = p[i + 1];
        if (i + 2 + len > n) break;
        const BYTE* d = p + i + 2;
        switch (id) {
        case 48: {   // RSN (WPA2 / WPA3)
            rsn = true;
            int o = 2;                                    // versión
            if (o + 4 <= len) { o += 4; }                 // cifrado de grupo
            if (o + 2 <= len) {
                int cnt = d[o] | (d[o + 1] << 8);
                o += 2;
                for (int k = 0; k < cnt && o + 4 <= len; ++k, o += 4) cipher(d + o);
            }
            if (o + 2 <= len) {
                int cnt = d[o] | (d[o + 1] << 8);
                o += 2;
                for (int k = 0; k < cnt && o + 4 <= len; ++k, o += 4) {
                    if (d[o] != 0x00 || d[o + 1] != 0x0F || d[o + 2] != 0xAC) continue;
                    switch (d[o + 3]) {
                    case 1: case 3: case 5: ent = true; break;
                    case 12: case 13: ent = true; suiteB = true; break;
                    case 2: case 4: case 6: psk = true; break;
                    case 8: case 9: case 24: case 25: sae = true; break;
                    case 18: owe = true; break;
                    }
                }
            }
            break;
        }
        case 221:    // específico del fabricante
            if (len >= 4 && d[0] == 0x00 && d[1] == 0x50 && d[2] == 0xF2) {
                if (d[3] == 1) {             // WPA (versión 1)
                    wpa1 = true;
                    // OUI+tipo (4), versión (2), grupo (4), cantidad (2), primer cifrado por pares
                    if (len >= 16) cipher(d + 12);
                } else if (d[3] == 4) {      // WPS: lista TLV con fabricante, modelo y nombre
                    int o = 4;
                    while (o + 4 <= len) {
                        int t = (d[o] << 8) | d[o + 1], l = (d[o + 2] << 8) | d[o + 3];
                        o += 4;
                        if (o + l > len) break;
                        if (t == 0x1021) wpsMan = Printable(d + o, l);
                        else if (t == 0x1023) wpsModel = Printable(d + o, l);
                        else if (t == 0x1024) wpsNum = Printable(d + o, l);
                        else if (t == 0x1011) wpsDev = Printable(d + o, l);
                        o += l;
                    }
                }
            }
            break;
        case 45: ht = true; break;          // HT Capabilities (WiFi 4)
        case 61:                            // HT Operation
            if (len >= 2 && (d[1] & 0x04) && (d[1] & 0x03)) width = std::max(width, 40);
            break;
        case 191: vht = true; break;        // VHT Capabilities (WiFi 5)
        case 192:                           // VHT Operation
            if (len >= 3) {
                if (d[0] == 1) width = std::max(width, d[2] ? 160 : 80);
                else if (d[0] == 2 || d[0] == 3) width = std::max(width, 160);
            }
            break;
        case 255:                           // extensión
            if (len >= 1) {
                if (d[0] == 35) he = true;            // HE Capabilities (WiFi 6)
                else if (d[0] == 108) eht = true;     // EHT Capabilities (WiFi 7)
                else if (d[0] == 36 && len >= 7) {    // HE Operation: info de 6 GHz
                    unsigned params = d[1] | (d[2] << 8) | (d[3] << 16);
                    int o = 7;
                    if (params & (1u << 14)) o += 3;
                    if (params & (1u << 15)) o += 1;
                    if ((params & (1u << 17)) && o + 2 <= len) {
                        static const int w6[] = { 20, 40, 80, 160 };
                        width = std::max(width, w6[d[o + 1] & 3]);
                    }
                }
            }
            break;
        }
        i += 2 + len;
    }

    // Seguridad
    std::wstring s;
    int lvl;
    if (rsn && sae && psk) { s = L"WPA2/WPA3-Personal"; lvl = 4; }
    else if (rsn && sae) { s = L"WPA3-Personal"; lvl = 5; }
    else if (rsn && ent) { s = suiteB ? L"WPA3-Enterprise" : L"WPA2-Enterprise"; lvl = suiteB ? 5 : 4; }
    else if (rsn && owe) { s = L"OWE (abierta cifrada)"; lvl = 3; }
    else if (rsn) { s = wpa1 ? L"WPA/WPA2-Personal" : L"WPA2-Personal"; lvl = 3; }
    else if (wpa1) { s = L"WPA (vieja)"; lvl = 2; }
    else if (privacy) { s = L"WEP (insegura)"; lvl = 1; }
    else { s = L"Abierta (sin clave)"; lvl = 0; }
    if (rsn || wpa1) {
        std::wstring c;
        if (ccmp) c = L"AES";
        if (gcmp) c += c.empty() ? L"GCMP" : L"+GCMP";
        if (tkip) c += c.empty() ? L"TKIP" : L"+TKIP";
        if (!c.empty()) s += L"  \u00b7  " + c;
    }
    b.sec = s;
    b.secLevel = lvl;
    b.ent = ent;

    // Estándar (si el beacon no trae las capacidades, se usa el tipo de PHY que da Windows)
    if (!ht && !vht && !he && !eht) {
        if (phy == 10) he = true;
        else if (phy == 8) vht = true;
        else if (phy == 7) ht = true;
    }
    if (eht) { b.stdName = L"WiFi 7 (be)"; b.stdLevel = 7; }
    else if (he) { b.stdName = b.band == 6 ? L"WiFi 6E (ax)" : L"WiFi 6 (ax)"; b.stdLevel = 6; }
    else if (vht) { b.stdName = L"WiFi 5 (ac)"; b.stdLevel = 5; }
    else if (ht) { b.stdName = L"WiFi 4 (n)"; b.stdLevel = 4; }
    else { b.stdName = b.band == 24 ? L"802.11b/g" : L"802.11a"; b.stdLevel = 1; }
    b.width = width;

    // Router según WPS
    std::wstring w;
    if (!wpsMan.empty()) w = wpsMan;
    std::wstring model = wpsModel;
    if (!wpsNum.empty() && wpsNum != wpsModel) model += model.empty() ? wpsNum : L" " + wpsNum;
    if (!model.empty() && model != wpsMan) w += w.empty() ? model : L"  \u00b7  " + model;
    if (w.empty() && !wpsDev.empty()) w = wpsDev;
    b.wps = w;
}

// ---------------------------------------------------------------------
//  Servicio WLAN
// ---------------------------------------------------------------------
static void WINAPI WlanCallback(PWLAN_NOTIFICATION_DATA d, PVOID) {
    if (!d || d->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM || !g_hWnd) return;
    PostMessageW(g_hWnd, WM_APP_WLAN, d->NotificationCode, 0);
}

static void EnumIfaces() {
    GUID prev = {};
    bool hadPrev = g_ifIdx >= 0 && g_ifIdx < (int)g_ifaces.size();
    if (hadPrev) prev = g_ifaces[g_ifIdx].guid;
    g_ifaces.clear();
    g_ifIdx = -1;
    if (!g_wlan) return;
    PWLAN_INTERFACE_INFO_LIST il = nullptr;
    if (WlanEnumInterfaces(g_wlan, nullptr, &il) != ERROR_SUCCESS || !il) return;
    int conn = -1;
    for (DWORD i = 0; i < il->dwNumberOfItems; ++i) {
        const WLAN_INTERFACE_INFO& f = il->InterfaceInfo[i];
        g_ifaces.push_back({ f.InterfaceGuid, f.strInterfaceDescription });
        if (hadPrev && IsEqualGUID(f.InterfaceGuid, prev)) g_ifIdx = (int)i;
        if (conn < 0 && f.isState == wlan_interface_state_connected) conn = (int)i;
    }
    WlanFreeMemory(il);
    if (g_ifIdx < 0) g_ifIdx = conn >= 0 ? conn : (g_ifaces.empty() ? -1 : 0);

    SendMessageW(g_hIface, CB_RESETCONTENT, 0, 0);
    for (auto& f : g_ifaces) SendMessageW(g_hIface, CB_ADDSTRING, 0, (LPARAM)f.name.c_str());
    SendMessageW(g_hIface, CB_SETCURSEL, g_ifIdx, 0);
}

static const GUID* CurIf() {
    return (g_ifIdx >= 0 && g_ifIdx < (int)g_ifaces.size()) ? &g_ifaces[g_ifIdx].guid : nullptr;
}

static void QueryConnection() {
    g_connected = false;
    g_connMac.clear();
    g_connSsid.clear();
    g_connRxKbps = 0;
    const GUID* g = CurIf();
    if (!g) return;
    DWORD sz = 0;
    WLAN_INTERFACE_STATE* st = nullptr;
    if (WlanQueryInterface(g_wlan, g, wlan_intf_opcode_interface_state, nullptr, &sz, (PVOID*)&st, nullptr) == ERROR_SUCCESS && st) {
        switch (*st) {
        case wlan_interface_state_connected:     g_ifState = L"Conectado"; break;
        case wlan_interface_state_disconnected:  g_ifState = L"Desconectado"; break;
        case wlan_interface_state_associating:   g_ifState = L"Asociando..."; break;
        case wlan_interface_state_discovering:   g_ifState = L"Buscando..."; break;
        case wlan_interface_state_authenticating:g_ifState = L"Autenticando..."; break;
        case wlan_interface_state_disconnecting: g_ifState = L"Desconectando..."; break;
        case wlan_interface_state_not_ready:     g_ifState = L"No listo (\u00bfWiFi apagado?)"; break;
        case wlan_interface_state_ad_hoc_network_formed: g_ifState = L"Red ad hoc"; break;
        default: g_ifState = L"?"; break;
        }
        WlanFreeMemory(st);
    }
    WLAN_CONNECTION_ATTRIBUTES* ca = nullptr;
    sz = 0;
    if (WlanQueryInterface(g_wlan, g, wlan_intf_opcode_current_connection, nullptr, &sz, (PVOID*)&ca, nullptr) == ERROR_SUCCESS && ca) {
        if (ca->isState == wlan_interface_state_connected) {
            g_connected = true;
            g_connMac = MacText(ca->wlanAssociationAttributes.dot11Bssid);
            bool h;
            g_connSsid = SsidText(ca->wlanAssociationAttributes.dot11Ssid, h);
            g_connRxKbps = ca->wlanAssociationAttributes.ulRxRate;
        }
        WlanFreeMemory(ca);
    }
}

static void Sample() {
    const GUID* g = CurIf();
    if (!g_wlan || !g) return;
    QueryConnection();
    PWLAN_BSS_LIST list = nullptr;
    DWORD e = WlanGetNetworkBssList(g_wlan, g, nullptr, dot11_BSS_type_any, FALSE, nullptr, &list);
    if (e != ERROR_SUCCESS || !list) {
        g_err = e == ERROR_NDIS_DOT11_POWER_STATE_INVALID ? L"El WiFi est\u00e1 apagado: enci\u00e9ndelo para ver las redes."
              : e == ERROR_ACCESS_DENIED ? L"Windows no deja leer las redes: activa Configuraci\u00f3n > Privacidad > Ubicaci\u00f3n para las apps de escritorio."
                                         : Fmt(L"No se pudo leer la lista de redes (error %lu).", e);
        for (auto& kv : g_bss) kv.second.present = false;
        return;
    }
    g_err.clear();
    ULONGLONG now = GetTickCount64();
    SYSTEMTIME st;
    GetLocalTime(&st);
    for (auto& kv : g_bss) kv.second.present = false;
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        const WLAN_BSS_ENTRY& en = list->wlanBssEntries[i];
        std::wstring mac = MacText(en.dot11Bssid);
        bool isNew = g_bss.find(mac) == g_bss.end();
        Bss& b = g_bss[mac];
        if (isNew) {
            b.mac = mac;
            b.first = now;
            b.firstTime = st;
            b.initial = now - g_startTick < 8000;
        }
        b.present = true;
        b.last = now;
        b.ssid = SsidText(en.dot11Ssid, b.hidden);
        b.rssi = en.lRssi;
        b.quality = (int)en.uLinkQuality;
        b.maxQ = std::max(b.maxQ, b.quality);
        b.freq = (int)(en.ulChCenterFrequency / 1000);
        ChannelOf(b.freq, b.channel, b.band);
        const BYTE* ie = (const BYTE*)&en + en.ulIeOffset;
        ParseIEs(ie, en.ulIeSize, b, (en.usCapabilityInformation & 0x10) != 0, (int)en.dot11BssPhyType);
    }
    WlanFreeMemory(list);
}

static void StartScan() {
    const GUID* g = CurIf();
    if (!g_wlan || !g) return;
    if (WlanScan(g_wlan, g, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        g_scanBusy = true;
        g_scanStart = GetTickCount64();
        SetWindowTextW(g_hScan, L"Escaneando...");
    }
}

static void ScanFinished() {
    g_scanBusy = false;
    g_haveScanTime = true;
    GetLocalTime(&g_scanTime);
    SetWindowTextW(g_hScan, L"Escanear ahora");
}

// ---------------------------------------------------------------------
//  Tabla (lista virtual: el texto se pide fila por fila)
// ---------------------------------------------------------------------
struct Row {
    std::wstring t[NCOLS];
    double n[NCOLS];
    COLORREF fg[NCOLS];
    float bar = -1;
    COLORREF barCol = 0;
    COLORREF bk = CLR_NONE;
    bool bold = false;
    std::wstring key, ssid, hay;
};

static std::vector<Row> g_view;
static int g_sortCol = C_SIGNAL;
static bool g_sortAsc = false;

static COLORREF QualColor(int q) {
    return q >= 70 ? K_GREEN : q >= 45 ? K_YELLOW : q >= 25 ? K_ORANGE : K_RED;
}

static COLORREF SecColor(const Bss& b) {
    if (b.secLevel <= 1) return K_RED;
    if (b.secLevel == 2) return K_ORANGE;
    if (b.ent) return K_BLUE;
    if (b.secLevel >= 4) return K_AQUA;
    return K_GREEN;
}

static std::wstring Ago(ULONGLONG ms) {
    ULONGLONG s = ms / 1000;
    if (s < 60) return Fmt(L"hace %llu s", s);
    if (s < 3600) return Fmt(L"hace %llu min", s / 60);
    return Fmt(L"hace %llu h", s / 3600);
}

static void UpdateSortArrow() {
    HWND hdr = ListView_GetHeader(g_hList);
    for (int i = 0; i < NCOLS; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == g_sortCol) hi.fmt |= g_sortAsc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}

static const Row* SelectedRow() {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    return (i >= 0 && i < (int)g_view.size()) ? &g_view[i] : nullptr;
}

static Row MakeRow(const Bss& b, ULONGLONG now) {
    Row r;
    for (int c = 0; c < NCOLS; ++c) { r.n[c] = NAN; r.fg[c] = CLR_DEF; }
    bool conn = g_connected && b.present && b.mac == g_connMac;
    bool fresh = b.present && !b.initial && now - b.first < 20000;

    r.t[C_SSID] = b.hidden ? L"(red oculta)" : b.ssid;
    r.fg[C_SSID] = b.hidden ? K_DIM : (conn ? K_AQUA : K_TEXT);
    r.t[C_BSSID] = b.mac;
    r.fg[C_BSSID] = K_CYAN;
    r.t[C_SIGNAL] = Fmt(L"%d %%", b.quality);
    r.n[C_SIGNAL] = b.quality;
    r.fg[C_SIGNAL] = QualColor(b.quality);
    r.bar = b.quality / 100.0f;
    r.barCol = QualColor(b.quality);
    r.t[C_DBM] = Fmt(L"%d", b.rssi);
    r.n[C_DBM] = b.rssi;
    r.fg[C_DBM] = QualColor(b.quality);
    r.t[C_CH] = b.channel ? Fmt(L"%d", b.channel) : L"?";
    r.n[C_CH] = b.band * 1000 + b.channel;
    r.fg[C_CH] = K_YELLOW;
    r.t[C_BAND] = BandText(b.band);
    r.n[C_BAND] = b.band == 24 ? 2.4 : b.band;
    r.fg[C_BAND] = b.band == 24 ? K_TEXT2 : b.band == 5 ? K_BLUE : K_MAGENTA;
    r.t[C_WIDTH] = Fmt(L"%d MHz", b.width);
    r.n[C_WIDTH] = b.width;
    r.fg[C_WIDTH] = K_TEXT2;
    r.t[C_SEC] = b.sec;
    r.n[C_SEC] = b.secLevel;
    r.fg[C_SEC] = SecColor(b);
    r.t[C_STD] = b.stdName;
    r.n[C_STD] = b.stdLevel * 10 + (b.band == 6 ? 1 : 0);
    r.fg[C_STD] = b.stdLevel >= 6 ? K_MAGENTA : b.stdLevel == 5 ? K_BLUE : K_TEXT2;
    r.t[C_WPS] = b.wps.empty() ? L"\u2014" : b.wps;
    r.fg[C_WPS] = b.wps.empty() ? K_DIM : K_ACCENT;
    r.t[C_FIRST] = Fmt(L"%02d:%02d:%02d", b.firstTime.wHour, b.firstTime.wMinute, b.firstTime.wSecond);
    r.n[C_FIRST] = (double)b.first;
    r.fg[C_FIRST] = K_TEXT2;

    if (conn) {
        r.t[C_STATE] = L"\u25cf Conectado";
        r.fg[C_STATE] = K_GREEN;
        r.n[C_STATE] = 0;
        r.bold = true;
        r.bk = RGB(22, 38, 70);
    } else if (!b.present) {
        r.t[C_STATE] = L"se fue " + Ago(now - b.last);
        r.fg[C_STATE] = K_RED;
        r.n[C_STATE] = 3 + (double)(now - b.last) / 1e9;
        r.bk = K_ROWGONE;
        for (int c = 0; c < NCOLS; ++c) if (c != C_STATE) r.fg[c] = K_DIM;
        r.barCol = K_DIM;
    } else if (fresh) {
        r.t[C_STATE] = L"\u2605 NUEVA";
        r.fg[C_STATE] = K_GREEN;
        r.n[C_STATE] = 1;
        r.bk = K_ROWNEW;
    } else {
        r.t[C_STATE] = L"a la vista";
        r.fg[C_STATE] = K_TEXT2;
        r.n[C_STATE] = 2;
    }

    r.key = b.mac;
    r.ssid = b.ssid;
    std::wstring h;
    for (auto& s : r.t) { h += s; h += L'|'; }
    r.hay = Lower(h);
    return r;
}

static bool Matches(const Row& r) {
    for (const auto& term : g_terms) {
        if (term.size() > 1 && term[0] == L'-') {
            if (r.hay.find(term.substr(1)) != std::wstring::npos) return false;
        } else if (r.hay.find(term) == std::wstring::npos) return false;
    }
    return true;
}

static void UpdateInfo();
static void UpdateStatus();

static void Rebuild() {
    std::wstring sel;
    if (const Row* r = SelectedRow()) sel = r->key;
    ULONGLONG now = GetTickCount64();
    g_view.clear();
    for (auto& kv : g_bss) {
        const Bss& b = kv.second;
        if (!b.present && !g_showGone) continue;
        if (g_bandFilter && b.band != g_bandFilter) continue;
        Row r = MakeRow(b, now);
        if (Matches(r)) g_view.push_back(std::move(r));
    }
    const int c = g_sortCol;
    const bool asc = g_sortAsc;
    std::stable_sort(g_view.begin(), g_view.end(), [c, asc](const Row& a, const Row& b) {
        // las que ya se fueron siempre al final
        bool ga = a.bk == K_ROWGONE, gb = b.bk == K_ROWGONE;
        if (ga != gb) return gb;
        int r = 0;
        double x = a.n[c], y = b.n[c];
        if (!std::isnan(x) && !std::isnan(y)) r = x < y ? -1 : (x > y ? 1 : 0);
        else r = lstrcmpiW(a.t[c].c_str(), b.t[c].c_str());
        if (r == 0) {
            if (a.n[C_SIGNAL] != b.n[C_SIGNAL]) return a.n[C_SIGNAL] > b.n[C_SIGNAL];
            return a.key < b.key;
        }
        return asc ? r < 0 : r > 0;
    });
    ListView_SetItemCountEx(g_hList, (int)g_view.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    int want = -1;
    if (!sel.empty())
        for (int i = 0; i < (int)g_view.size(); ++i)
            if (g_view[i].key == sel) { want = i; break; }
    int cur = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    if (want != cur) {
        ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (want >= 0) ListView_SetItemState(g_hList, want, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    InvalidateRect(g_hList, nullptr, FALSE);
    UpdateInfo();
    UpdateStatus();
}

static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW;
    }
    int i = (int)cd->nmcd.dwItemSpec;
    if (i < 0 || i >= (int)g_view.size()) return CDRF_DODEFAULT;
    const Row& r = g_view[i];
    COLORREF bk = r.bk != CLR_NONE ? r.bk : (g_logoBg ? CLR_NONE : K_PANEL);
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = bk;
        if (r.bold) SelectObject(cd->nmcd.hdc, g_hFontBold);
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT | CDRF_NOTIFYPOSTPAINT;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int c = cd->iSubItem;
        COLORREF fg = (c >= 0 && c < NCOLS) ? r.fg[c] : CLR_DEF;
        cd->clrText = fg == CLR_DEF ? K_TEXT : fg;
        cd->clrTextBk = bk;
        SelectObject(cd->nmcd.hdc, r.bold ? g_hFontBold : g_hFont);
        return CDRF_NEWFONT;
    }
    if (stage == CDDS_ITEMPOSTPAINT && r.bar >= 0) {   // barra de señal bajo la celda
        RECT rc;
        if (ListView_GetSubItemRect(g_hList, i, C_SIGNAL, LVIR_BOUNDS, &rc)) {
            int full = (rc.right - rc.left) - S(12);
            if (full >= 4) {
                RECT track = { rc.left + S(6), rc.bottom - S(5), rc.left + S(6) + full, rc.bottom - S(2) };
                HBRUSH tb = CreateSolidBrush(RGB(38, 44, 56));
                FillRect(cd->nmcd.hdc, &track, tb);
                DeleteObject(tb);
                int w = (int)(full * r.bar);
                if (r.bar > 0 && w < S(2)) w = S(2);
                if (w > 0) {
                    RECT fill = track;
                    fill.right = fill.left + w;
                    HBRUSH fb = CreateSolidBrush(r.barCol);
                    FillRect(cd->nmcd.hdc, &fill, fb);
                    DeleteObject(fb);
                }
            }
        }
    }
    return CDRF_DODEFAULT;
}

static std::wstring RowText(const Row& r) {
    std::wstring s;
    for (int i = 0; i < NCOLS; ++i) {
        if (i) s += L"\t";
        s += r.t[i];
    }
    return s;
}

static std::wstring TableText() {
    size_t w[NCOLS];
    for (int c = 0; c < NCOLS; ++c) w[c] = wcslen(kCols[c].name);
    for (auto& r : g_view)
        for (int c = 0; c < NCOLS; ++c) w[c] = std::max(w[c], std::min<size_t>(60, r.t[c].size()));
    auto line = [&](const std::wstring* cells) {
        std::wstring s;
        for (int c = 0; c < NCOLS; ++c) {
            std::wstring v = cells[c];
            if (v.size() > 60) v = v.substr(0, 57) + L"...";
            std::wstring pad(w[c] > v.size() ? w[c] - v.size() : 0, L' ');
            s += kCols[c].fmt == LVCFMT_RIGHT ? pad + v : v + pad;
            if (c + 1 < NCOLS) s += L"  ";
        }
        while (!s.empty() && s.back() == L' ') s.pop_back();
        return s + L"\r\n";
    };
    std::wstring hdr[NCOLS];
    for (int c = 0; c < NCOLS; ++c) hdr[c] = kCols[c].name;
    std::wstring out = line(hdr);
    size_t total = 0;
    for (auto x : w) total += x + 2;
    out += std::wstring(std::min<size_t>(total, 220), L'-') + L"\r\n";
    for (auto& r : g_view) out += line(r.t);
    return out;
}

// ---------------------------------------------------------------------
//  Línea de información (segmentos de colores)
// ---------------------------------------------------------------------
struct Seg { std::wstring s; COLORREF c; bool bold; };
static std::vector<std::vector<Seg>> g_info;

static LRESULT CALLBACK InfoProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max(1, (int)rc.right), std::max(1, (int)rc.bottom));
        HGDIOBJ ob = SelectObject(dc, bmp);
        FillRect(dc, &rc, g_kBg);
        SetBkMode(dc, TRANSPARENT);
        TEXTMETRICW tm;
        SelectObject(dc, g_hFont);
        GetTextMetricsW(dc, &tm);
        int lh = tm.tmHeight + S(4), y = 0;
        for (auto& line : g_info) {
            int x = S(2);
            for (auto& sg : line) {
                SelectObject(dc, sg.bold ? g_hFontBold : g_hFont);
                SetTextColor(dc, sg.c);
                SIZE sz;
                GetTextExtentPoint32W(dc, sg.s.c_str(), (int)sg.s.size(), &sz);
                RECT tr = { x, y, rc.right, y + lh };
                DrawTextW(dc, sg.s.c_str(), (int)sg.s.size(), &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                x += sz.cx;
                if (x >= rc.right) break;
            }
            y += lh;
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void UpdateInfo() {
    std::vector<std::vector<Seg>> info(2);
    auto& l1 = info[0];
    auto& l2 = info[1];
    const std::wstring dot = L"   \u00b7   ";

    if (!g_err.empty()) {
        l1.push_back({ g_err, K_RED, true });
    } else if (g_connected) {
        const Bss* cb = nullptr;
        auto it = g_bss.find(g_connMac);
        if (it != g_bss.end()) cb = &it->second;
        l1.push_back({ L"Conectado a  ", K_TEXT2, false });
        l1.push_back({ g_connSsid.empty() ? L"(red oculta)" : g_connSsid, K_AQUA, true });
        l1.push_back({ L"   " + g_connMac, K_CYAN, false });
        if (cb) {
            l1.push_back({ dot + L"canal ", K_TEXT2, false });
            l1.push_back({ Fmt(L"%d", cb->channel), K_YELLOW, true });
            l1.push_back({ L"  (" + BandText(cb->band) + Fmt(L", %d MHz)", cb->width), K_TEXT2, false });
            l1.push_back({ dot + L"se\u00f1al ", K_TEXT2, false });
            l1.push_back({ Fmt(L"%d %%", cb->quality), QualColor(cb->quality), true });
            l1.push_back({ Fmt(L"  (%d dBm)", cb->rssi), K_TEXT2, false });
            l1.push_back({ dot, K_TEXT2, false });
            l1.push_back({ cb->sec, SecColor(*cb), false });
        }
        if (g_connRxKbps) l1.push_back({ dot + Fmt(L"enlace %lu Mbps", g_connRxKbps / 1000), K_TEXT2, false });
    } else if (CurIf()) {
        l1.push_back({ L"Sin conexi\u00f3n WiFi  (" + g_ifState + L")", K_DIM, false });
    } else {
        l1.push_back({ L"No se encontr\u00f3 ning\u00fan adaptador WiFi.", K_RED, true });
    }

    int n = 0, n24 = 0, n5 = 0, n6 = 0, weak = 0;
    for (auto& kv : g_bss) {
        const Bss& b = kv.second;
        if (!b.present) continue;
        ++n;
        if (b.band == 24) ++n24; else if (b.band == 5) ++n5; else if (b.band == 6) ++n6;
        if (b.secLevel <= 1) ++weak;
    }
    l2.push_back({ Fmt(L"%d", n), K_TEXT, true });
    l2.push_back({ L" puntos de acceso a la vista", K_TEXT2, false });
    l2.push_back({ dot + Fmt(L"2.4 GHz: %d   5 GHz: %d", n24, n5), K_TEXT2, false });
    if (n6) l2.push_back({ Fmt(L"   6 GHz: %d", n6), K_MAGENTA, false });
    if (weak) {
        l2.push_back({ dot, K_TEXT2, false });
        l2.push_back({ Fmt(L"%d abiertas o con WEP", weak), K_RED, true });
    }
    if (n24) {   // canal de 2.4 GHz con menos interferencia (entre 1, 6 y 11)
        int best = 1;
        double bestScore = 1e18;
        int bestNear = 0;
        for (int c : { 1, 6, 11 }) {
            double score = 0;
            int cnt = 0;
            for (auto& kv : g_bss) {
                const Bss& b = kv.second;
                if (!b.present || b.band != 24) continue;
                int d = std::abs(b.channel - c);
                if (d < 5) { score += (5 - d) * (b.quality + 10); ++cnt; }
            }
            if (score < bestScore) { bestScore = score; best = c; bestNear = cnt; }
        }
        l2.push_back({ dot + L"canal 2.4 GHz m\u00e1s libre: ", K_TEXT2, false });
        l2.push_back({ Fmt(L"%d", best), K_GREEN, true });
        l2.push_back({ Fmt(L"  (%d redes cerca)", bestNear), K_TEXT2, false });
    }
    if (g_scanBusy) l2.push_back({ dot + L"escaneando...", K_ACCENT, true });
    else if (g_haveScanTime)
        l2.push_back({ dot + Fmt(L"\u00faltimo escaneo %02d:%02d:%02d", g_scanTime.wHour, g_scanTime.wMinute, g_scanTime.wSecond), K_DIM, false });

    bool same = info.size() == g_info.size();
    if (same)
        for (size_t i = 0; i < info.size() && same; ++i) {
            if (info[i].size() != g_info[i].size()) { same = false; break; }
            for (size_t k = 0; k < info[i].size(); ++k)
                if (info[i][k].s != g_info[i][k].s || info[i][k].c != g_info[i][k].c) { same = false; break; }
        }
    if (same) return;
    g_info.swap(info);
    InvalidateRect(g_hInfo, nullptr, FALSE);
}

static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, CurIf() ? g_ifaces[g_ifIdx].name : L"Sin adaptador WiFi");
    set(1, g_ifState);
    set(2, Fmt(L"%d en la lista", (int)g_view.size()));
    set(3, g_autoScan ? Fmt(L"Escaneo autom\u00e1tico cada %d s", kScanEveryMs / 1000) : L"Escaneo manual (F5)");
    set(4, kCredit);
}

// ---------------------------------------------------------------------
//  Controles y distribución
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd,
                             (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"nombre, MAC, canal, WPA2...  (-texto excluye)");
    g_hBand = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_BAND);
    for (const wchar_t* s : { L"Todas las bandas", L"Solo 2.4 GHz", L"Solo 5 GHz", L"Solo 6 GHz" })
        SendMessageW(g_hBand, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hBand, CB_SETCURSEL, 0, 0);
    g_hAuto = MakeChild(L"BUTTON", L"Escanear cada 10 s", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_AUTO);
    SendMessageW(g_hAuto, BM_SETCHECK, BST_CHECKED, 0);
    g_hGone = MakeChild(L"BUTTON", L"Mostrar las que se fueron", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_GONE);
    SendMessageW(g_hGone, BM_SETCHECK, BST_CHECKED, 0);
    g_hIface = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_IFACE);
    g_hScan = MakeChild(L"BUTTON", L"Escanear ahora", BS_PUSHBUTTON | WS_TABSTOP, IDC_SCAN);
    g_hSave = MakeChild(L"BUTTON", L"Guardar lista...", BS_PUSHBUTTON | WS_TABSTOP, IDC_SAVE);

    g_hInfo = CreateWindowExW(0, L"EscanearWifiInfo", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd,
                              (HMENU)(INT_PTR)IDC_INFO, g_hInst, nullptr);

    g_hList = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST);
    SetWindowTheme(g_hList, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(g_hList, K_PANEL, 0, 0);
    for (int i = 0; i < NCOLS; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)kCols[i].name;
        lc.cx = S(kCols[i].w);
        lc.fmt = kCols[i].fmt;
        ListView_InsertColumn(g_hList, i, &lc);
    }
    UpdateSortArrow();

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(10), ch = S(26), y = pad, x = pad;

    MoveWindow(g_hLblFilter, x, y + S(4), S(52), S(20), TRUE);
    x += S(54);
    MoveWindow(g_hFilter, x, y, S(250), ch, TRUE);
    x += S(260);
    MoveWindow(g_hBand, x, y, S(150), S(200), TRUE);
    x += S(162);
    MoveWindow(g_hAuto, x, y + S(2), S(160), S(22), TRUE);
    x += S(166);
    MoveWindow(g_hGone, x, y + S(2), S(200), S(22), TRUE);

    int rx = W - pad;
    MoveWindow(g_hSave, rx - S(140), y, S(140), ch, TRUE);
    rx -= S(150);
    MoveWindow(g_hScan, rx - S(140), y, S(140), ch, TRUE);
    rx -= S(150);
    bool many = g_ifaces.size() > 1;
    ShowWindow(g_hIface, many ? SW_SHOW : SW_HIDE);
    if (many) MoveWindow(g_hIface, rx - S(260), y, S(260), S(200), TRUE);

    y += ch + S(8);
    HDC dc = GetDC(g_hWnd);
    HGDIOBJ of = SelectObject(dc, g_hFont);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(g_hWnd, dc);
    int infoH = (tm.tmHeight + S(4)) * 2;
    MoveWindow(g_hInfo, pad, y, W - 2 * pad, infoH, TRUE);
    y += infoH + S(6);

    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top;
    MoveWindow(g_hList, pad, y, W - 2 * pad, std::max(S(60), H - sh - pad - y), TRUE);

    int parts[5];
    parts[0] = S(300);
    parts[1] = parts[0] + S(200);
    parts[2] = parts[1] + S(120);
    parts[3] = std::max(parts[2] + S(60), W - S(250));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    g_terms.clear();
    std::wstring cur;
    for (wchar_t c : Lower(t) + L" ") {
        if (c == L' ' || c == L'\t') { if (!cur.empty() && cur != L"-") g_terms.push_back(cur); cur.clear(); }
        else cur += c;
    }
    Rebuild();
}

static void SaveList() {
    wchar_t file[MAX_PATH] = {};
    lstrcpynW(file, (L"Wifis_" + NowStamp() + L".txt").c_str(), MAX_PATH);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Texto (*.txt)\0*.txt\0Todos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = L"txt";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&of)) return;
    std::wstring txt = L"EscanearWifi - Redes WiFi cercanas   (" + NowStamp(L"%04d-%02d-%02d %02d:%02d:%02d") + L")\r\n";
    txt += std::wstring(kCredit) + L"\r\n";
    if (CurIf()) txt += L"Adaptador: " + g_ifaces[g_ifIdx].name + L"  (" + g_ifState + L")\r\n";
    if (g_connected) txt += L"Conectado a: " + g_connSsid + L"  " + g_connMac + L"\r\n";
    txt += L"\r\n" + TableText();
    std::string u = "\xEF\xBB\xBF" + WToUtf8(txt);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr) && wr == u.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) MessageBoxW(g_hWnd, L"No se pudo guardar el archivo.", L"EscanearWifi", MB_ICONERROR);
}

static void ShowContextMenu() {
    const Row* r = SelectedRow();
    if (!r) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_COPYSSID, L"Copiar nombre (SSID)");
    AppendMenuW(m, MF_STRING, IDM_COPYBSSID, L"Copiar BSSID (MAC)");
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar fila\tCtrl+C");
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_FILTER:
        if (code == EN_CHANGE) ApplyFilterText();
        break;
    case IDC_BAND:
        if (code == CBN_SELCHANGE) {
            static const int bands[] = { 0, 24, 5, 6 };
            int s = (int)SendMessageW(g_hBand, CB_GETCURSEL, 0, 0);
            g_bandFilter = (s >= 0 && s < 4) ? bands[s] : 0;
            Rebuild();
        }
        break;
    case IDC_AUTO:
        g_autoScan = SendMessageW(g_hAuto, BM_GETCHECK, 0, 0) == BST_CHECKED;
        UpdateStatus();
        break;
    case IDC_GONE:
        g_showGone = SendMessageW(g_hGone, BM_GETCHECK, 0, 0) == BST_CHECKED;
        Rebuild();
        break;
    case IDC_IFACE:
        if (code == CBN_SELCHANGE) {
            int s = (int)SendMessageW(g_hIface, CB_GETCURSEL, 0, 0);
            if (s >= 0 && s < (int)g_ifaces.size() && s != g_ifIdx) {
                g_ifIdx = s;
                g_bss.clear();
                g_startTick = GetTickCount64();
                Sample();
                Rebuild();
                StartScan();
            }
        }
        break;
    case IDC_SCAN:
    case IDM_REFRESH:
        StartScan();
        UpdateInfo();
        break;
    case IDC_SAVE:
    case IDM_SAVE:
        SaveList();
        break;
    case IDM_FOCUSFILTER:
        SetFocus(g_hFilter);
        SendMessageW(g_hFilter, EM_SETSEL, 0, -1);
        break;
    case IDM_CLEARFILTER:
        SetWindowTextW(g_hFilter, L"");
        break;
    case IDM_COPYROW:
        if (GetFocus() == g_hFilter) SendMessageW(g_hFilter, WM_COPY, 0, 0);
        else if (const Row* r = SelectedRow()) CopyToClipboard(RowText(*r));
        break;
    case IDM_COPYSSID:
        if (const Row* r = SelectedRow()) CopyToClipboard(r->ssid);
        break;
    case IDM_COPYBSSID:
        if (const Row* r = SelectedRow()) CopyToClipboard(r->key);
        break;
    }
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->idFrom != IDC_LIST) return 0;
    switch (nh->code) {
    case LVN_GETDISPINFOW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem, c = di->item.iSubItem;
        if ((di->item.mask & LVIF_TEXT) && i >= 0 && i < (int)g_view.size() && c >= 0 && c < NCOLS)
            lstrcpynW(di->item.pszText, g_view[i].t[c].c_str(), di->item.cchTextMax);
        return 0;
    }
    case NM_CUSTOMDRAW:
        return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
    case LVN_COLUMNCLICK: {
        int c = ((NMLISTVIEW*)nh)->iSubItem;
        if (c == g_sortCol) g_sortAsc = !g_sortAsc;
        else { g_sortCol = c; g_sortAsc = !kCols[c].descFirst; }
        UpdateSortArrow();
        Rebuild();
        return 0;
    }
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    }
    return 0;
}

static void OpenWlan() {
    DWORD ver = 0;
    DWORD e = WlanOpenHandle(2, nullptr, &ver, &g_wlan);
    if (e != ERROR_SUCCESS) {
        g_wlan = nullptr;
        g_err = e == ERROR_SERVICE_NOT_ACTIVE
                    ? L"El servicio \"Configuraci\u00f3n autom\u00e1tica de WLAN\" (WlanSvc) est\u00e1 detenido. In\u00edcialo o activa el WiFi."
                    : Fmt(L"No se pudo abrir el servicio WiFi de Windows (error %lu).", e);
        g_ifState = L"Sin servicio WLAN";
        return;
    }
    WlanRegisterNotification(g_wlan, WLAN_NOTIFICATION_SOURCE_ACM, TRUE, WlanCallback, nullptr, nullptr, nullptr);
    EnumIfaces();
    if (!CurIf()) g_ifState = L"Sin adaptador WiFi";
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        g_startTick = GetTickCount64();
        OpenWlan();
        Sample();
        Rebuild();
        StartScan();
        SetTimer(h, TIMER_SAMPLE, 2000, nullptr);
        SetTimer(h, TIMER_SCAN, kScanEveryMs, nullptr);
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1000);
        mm->ptMinTrackSize.y = S(500);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_SAMPLE) {
            if (g_scanBusy && GetTickCount64() - g_scanStart > 10000) ScanFinished();   // por si no llega el aviso
            Sample();
            Rebuild();
        } else if (wp == TIMER_SCAN && g_autoScan && !g_scanBusy) {
            StartScan();
        }
        return 0;
    case WM_APP_WLAN:
        switch (wp) {
        case wlan_notification_acm_scan_complete:
        case wlan_notification_acm_scan_fail:
            ScanFinished();
            Sample();
            Rebuild();
            break;
        case wlan_notification_acm_interface_arrival:
        case wlan_notification_acm_interface_removal:
            EnumIfaces();
            Layout();
            Sample();
            Rebuild();
            break;
        case wlan_notification_acm_connection_complete:
        case wlan_notification_acm_disconnected:
            Sample();
            Rebuild();
            break;
        }
        return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY:
        return OnNotify((NMHDR*)lp);
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_SAMPLE);
        KillTimer(h, TIMER_SCAN);
        if (g_wlan) {
            WlanRegisterNotification(g_wlan, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
            WlanCloseHandle(g_wlan, nullptr);
            g_wlan = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HICON LoadAppIcon(int size) {
    return (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.88);
    g_hFontSmall = CreateFontIndirectW(&lf);

    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"EscanearWifiMain";
    wc.hIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    wc.hIconSm = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));
    RegisterClassExW(&wc);

    WNDCLASSEXW ic = {};
    ic.cbSize = sizeof(ic);
    ic.lpfnWndProc = InfoProc;
    ic.hInstance = hInst;
    ic.hCursor = LoadCursor(nullptr, IDC_ARROW);
    ic.lpszClassName = L"EscanearWifiInfo";
    RegisterClassExW(&ic);

    std::wstring title = std::wstring(L"EscanearWifi \u2014 Redes WiFi cercanas   \u00b7   ") + kCredit;
    int w = S(1400), ht = S(760);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left));
    ht = std::min(ht, (int)(wa.bottom - wa.top));
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - ht) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ACCEL acc[] = {
        { FVIRTKEY, VK_F5, IDM_REFRESH },
        { FVIRTKEY | FCONTROL, 'F', IDM_FOCUSFILTER },
        { FVIRTKEY | FCONTROL, 'C', IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'S', IDM_SAVE },
        { FVIRTKEY, VK_ESCAPE, IDM_CLEARFILTER },
    };
    g_hAccel = CreateAcceleratorTableW(acc, (int)(sizeof(acc) / sizeof(acc[0])));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwnd, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DestroyAcceleratorTable(g_hAccel);
    return (int)msg.wParam;
}
