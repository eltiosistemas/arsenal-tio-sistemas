// =====================================================================
//  wfp.h - El motor del firewall: Windows Filtering Platform (WFP)
//
//  - Se abre una sesión DINÁMICA de WFP: todos los filtros que crea EscudoRed
//    desaparecen solos cuando el programa se cierra (o si se cuelga). Así nunca
//    queda un bloqueo "fantasma" escondido en el sistema. Las reglas se guardan
//    en reglas_escudo.txt y se vuelven a aplicar al abrir el programa.
//  - Los filtros van en una subcapa propia, en las capas ALE:
//      ALE_AUTH_CONNECT     -> conexiones SALIENTES (y el primer paquete UDP de salida)
//      ALE_AUTH_RECV_ACCEPT -> conexiones ENTRANTES
//  - Funciona aunque el Firewall de Windows esté apagado: WFP es la base sobre la
//    que trabaja el propio Firewall de Windows (servicio BFE).
//  - FwpmNetEventSubscribe0 avisa de cada paquete/conexión bloqueado.
// =====================================================================
#pragma once
#include "comun.h"

// GUIDs de WFP (los encabezados de MinGW no los traen; valores de fwpmu.h del SDK de Windows)
static const GUID kLayerConnectV4    = { 0xc38d57d1, 0x05a7, 0x4c33, { 0x90, 0x4f, 0x7f, 0xbc, 0xee, 0xe6, 0x0e, 0x82 } };
static const GUID kLayerConnectV6    = { 0x4a72393b, 0x319f, 0x44bc, { 0x84, 0xc3, 0xba, 0x54, 0xdc, 0xb3, 0xb6, 0xb4 } };
static const GUID kLayerRecvAcceptV4 = { 0xe1cd9fe7, 0xf4b5, 0x4273, { 0x96, 0xc0, 0x59, 0x2e, 0x48, 0x7b, 0x86, 0x50 } };
static const GUID kLayerRecvAcceptV6 = { 0xa3b42c97, 0x9f04, 0x4672, { 0xb8, 0x7e, 0xce, 0xe9, 0xc4, 0x83, 0x25, 0x7f } };
static const GUID kCondAppId         = { 0xd78e1e87, 0x8644, 0x4ea5, { 0x94, 0x37, 0xd8, 0x09, 0xec, 0xef, 0xc9, 0x71 } };
static const GUID kCondRemoteAddr    = { 0xb235ae9a, 0x1d64, 0x49b8, { 0xa4, 0x4c, 0x5f, 0xf3, 0xd9, 0x09, 0x50, 0x45 } };
static const GUID kCondLocalPort     = { 0x0c1ba1af, 0x5765, 0x453f, { 0xaf, 0x22, 0xa8, 0xf7, 0x91, 0xac, 0x77, 0x5b } };
static const GUID kCondRemotePort    = { 0xc35a604d, 0xd22b, 0x4e1a, { 0x91, 0xb4, 0x68, 0xf6, 0x74, 0xee, 0x67, 0x4b } };
static const GUID kCondFlags         = { 0x632ce23b, 0x5167, 0x435c, { 0x86, 0xd7, 0xe9, 0x03, 0x68, 0x4a, 0xa8, 0x0c } };
// Subcapa propia de EscudoRed
static const GUID kSubLayer          = { 0x6e3c1a52, 0x4d7b, 0x4f0e, { 0x9a, 0x51, 0x2c, 0x7e, 0x11, 0xd0, 0x5b, 0x3a } };

#ifndef FWPM_SESSION_FLAG_DYNAMIC
#define FWPM_SESSION_FLAG_DYNAMIC 0x00000001
#endif
enum { NE_PROTO = 0x1, NE_LADDR = 0x2, NE_RADDR = 0x4, NE_LPORT = 0x8, NE_RPORT = 0x10, NE_APPID = 0x20 };

// ---------------------------------------------------------------------
//  Reglas
// ---------------------------------------------------------------------
enum { RT_PROG_ALL = 0, RT_PROG_OUT, RT_PROG_IN, RT_IP, RT_PORT_IN, RT_PORT_OUT, RT_PANIC };

struct Rule {
    int id = 0;
    int type = RT_PROG_ALL;
    std::wstring target;        // ruta del .exe, IP o número de puerto
    std::wstring note;
    std::wstring created;       // "dd/mm/aaaa hh:mm"
    std::vector<UINT64> filters;
    std::vector<char> filterIn;   // 1 = el filtro está en la capa de entrada
    int hits = 0;              // intentos bloqueados en esta sesión
    std::wstring error;         // si WFP no aceptó el filtro
};

static std::vector<Rule> g_rules;
static int g_nextRuleId = 1;
static bool g_panic = false;
static int g_panicRule = 0;

static const wchar_t* RuleTypeText(int t) {
    switch (t) {
    case RT_PROG_ALL: return L"Programa (todo)";
    case RT_PROG_OUT: return L"Programa (salida)";
    case RT_PROG_IN:  return L"Programa (entrada)";
    case RT_IP:       return L"IP remota";
    case RT_PORT_IN:  return L"Puerto local (entrante)";
    case RT_PORT_OUT: return L"Puerto remoto (saliente)";
    case RT_PANIC:    return L"MODO P\u00c1NICO";
    }
    return L"?";
}
static const wchar_t* RuleDirText(int t) {
    switch (t) {
    case RT_PROG_OUT: case RT_PORT_OUT: return L"Saliente";
    case RT_PROG_IN: case RT_PORT_IN:   return L"Entrante";
    default: return L"Entrante y saliente";
    }
}
static bool RuleIsProg(int t) { return t == RT_PROG_ALL || t == RT_PROG_OUT || t == RT_PROG_IN; }

// ---------------------------------------------------------------------
//  Rutas: \device\harddiskvolumeN\... (como las da WFP) -> C:\...
// ---------------------------------------------------------------------
static std::vector<std::pair<std::wstring, std::wstring>> g_devMap;   // \device\harddiskvolume3 -> C:

static void BuildDevMap() {
    g_devMap.clear();
    wchar_t drives[512] = {};
    GetLogicalDriveStringsW(511, drives);
    for (wchar_t* d = drives; *d; d += wcslen(d) + 1) {
        std::wstring letter(d, 2);
        wchar_t target[1024] = {};
        if (QueryDosDeviceW(letter.c_str(), target, 1024)) g_devMap.push_back({ Lower(target), letter });
    }
}

static std::wstring DevToDos(const std::wstring& p) {
    std::wstring l = Lower(p);
    for (auto& m : g_devMap)
        if (l.size() > m.first.size() && l.compare(0, m.first.size(), m.first) == 0 && l[m.first.size()] == L'\\')
            return m.second + p.substr(m.first.size());
    return p;
}

// ---------------------------------------------------------------------
//  IPs
// ---------------------------------------------------------------------
static std::wstring Ip4Text(UINT32 netOrder) {
    wchar_t b[64];
    IN_ADDR a;
    a.S_un.S_addr = netOrder;
    InetNtopW(AF_INET, &a, b, 64);
    return b;
}
static std::wstring Ip6Text(const BYTE* b16) {
    wchar_t b[96];
    IN6_ADDR a;
    memcpy(&a, b16, 16);
    InetNtopW(AF_INET6, &a, b, 96);
    return b;
}
static bool ParseIp(const std::wstring& s, int& fam, BYTE out[16]) {
    IN_ADDR a4;
    IN6_ADDR a6;
    if (InetPtonW(AF_INET, s.c_str(), &a4) == 1) { fam = AF_INET; memcpy(out, &a4, 4); return true; }
    if (InetPtonW(AF_INET6, s.c_str(), &a6) == 1) { fam = AF_INET6; memcpy(out, &a6, 16); return true; }
    return false;
}

// ---------------------------------------------------------------------
//  Motor
// ---------------------------------------------------------------------
struct DropEvent {
    FILETIME when;
    int fam = AF_INET, proto = 0;
    std::wstring lip, rip, app;
    USHORT lport = 0, rport = 0;
    UINT64 filterId = 0;
    int layerId = 0;
    bool loopback = false;
};

static HANDLE g_engine = nullptr;
static HANDLE g_eventSub = nullptr;
static std::wstring g_wfpError;
static int g_collect = -1;          // registro de eventos de WFP: 1 sí, 0 no, -1 desconocido
static volatile LONG g_dropPending = 0;

static void CALLBACK NetEventCb(void*, const FWPM_NET_EVENT1* ev) {
    if (!ev || ev->type != FWPM_NET_EVENT_TYPE_CLASSIFY_DROP || !ev->classifyDrop || !g_hWnd) return;
    if (g_dropPending > 500) return;   // la ventana no da abasto: se descartan avisos (no afecta al bloqueo)
    const FWPM_NET_EVENT_HEADER1& h = ev->header;
    auto* d = new DropEvent();
    d->when = h.timeStamp;
    d->fam = h.ipVersion == FWP_IP_VERSION_V6 ? AF_INET6 : AF_INET;
    d->proto = (h.flags & NE_PROTO) ? h.ipProtocol : 0;
    if (h.flags & NE_LADDR) d->lip = d->fam == AF_INET ? Ip4Text(htonl(h.localAddrV4)) : Ip6Text(h.localAddrV6.byteArray16);
    if (h.flags & NE_RADDR) d->rip = d->fam == AF_INET ? Ip4Text(htonl(h.remoteAddrV4)) : Ip6Text(h.remoteAddrV6.byteArray16);
    if (h.flags & NE_LPORT) d->lport = h.localPort;
    if (h.flags & NE_RPORT) d->rport = h.remotePort;
    if ((h.flags & NE_APPID) && h.appId.data && h.appId.size >= 2)
        d->app = DevToDos(std::wstring((const wchar_t*)h.appId.data, wcsnlen((const wchar_t*)h.appId.data, h.appId.size / 2)));
    d->filterId = ev->classifyDrop->filterId;
    d->layerId = ev->classifyDrop->layerId;
    d->loopback = ev->classifyDrop->isLoopback != FALSE;
    InterlockedIncrement(&g_dropPending);
    if (!PostMessageW(g_hWnd, WM_APP_NETEVENT, 0, (LPARAM)d)) { InterlockedDecrement(&g_dropPending); delete d; }
}

static bool WfpOpen() {
    FWPM_SESSION0 s = {};
    s.flags = FWPM_SESSION_FLAG_DYNAMIC;
    s.displayData.name = (wchar_t*)L"EscudoRed";
    s.displayData.description = (wchar_t*)L"Firewall EscudoRed (sesi\u00f3n din\u00e1mica)";
    DWORD e = FwpmEngineOpen0(nullptr, RPC_C_AUTHN_WINNT, nullptr, &s, &g_engine);
    if (e != ERROR_SUCCESS) {
        g_engine = nullptr;
        g_wfpError = e == ERROR_ACCESS_DENIED ? L"WFP: acceso denegado (abre EscudoRed como administrador)"
                                              : Fmt(L"WFP: no se pudo abrir el motor de filtrado (error 0x%08lX). \u00bfEst\u00e1 encendido el servicio BFE?", e);
        return false;
    }
    FWPM_SUBLAYER0 sl = {};
    sl.subLayerKey = kSubLayer;
    sl.displayData.name = (wchar_t*)L"EscudoRed";
    sl.displayData.description = (wchar_t*)L"Reglas de bloqueo de EscudoRed";
    sl.weight = 0xFFFF;
    e = FwpmSubLayerAdd0(g_engine, &sl, nullptr);
    if (e != ERROR_SUCCESS && e != (DWORD)FWP_E_ALREADY_EXISTS) g_wfpError = Fmt(L"WFP: no se pudo crear la subcapa (0x%08lX)", e);

    FWP_VALUE0* v = nullptr;
    if (FwpmEngineGetOption0(g_engine, FWPM_ENGINE_COLLECT_NET_EVENTS, &v) == ERROR_SUCCESS && v) {
        g_collect = v->uint32 ? 1 : 0;
        FwpmFreeMemory0((void**)&v);
    }
    FWPM_NET_EVENT_SUBSCRIPTION0 sub = {};
    FWPM_NET_EVENT_ENUM_TEMPLATE0 tpl = {};
    sub.enumTemplate = &tpl;
    if (FwpmNetEventSubscribe0(g_engine, &sub, NetEventCb, nullptr, &g_eventSub) != ERROR_SUCCESS) g_eventSub = nullptr;
    return true;
}

// Enciende el registro de eventos de red de WFP (opción del sistema, persistente)
// (Windows no deja cambiar opciones del motor desde una sesión dinámica: se abre otra normal solo para esto)
static DWORD WfpEnableNetEvents() {
    if (!g_engine) return ERROR_INVALID_HANDLE;
    HANDLE eng = nullptr;
    DWORD e = FwpmEngineOpen0(nullptr, RPC_C_AUTHN_WINNT, nullptr, nullptr, &eng);
    if (e != ERROR_SUCCESS) return e;
    FWP_VALUE0 v = {};
    v.type = FWP_UINT32;
    v.uint32 = 1;
    e = FwpmEngineSetOption0(eng, FWPM_ENGINE_COLLECT_NET_EVENTS, &v);
    FwpmEngineClose0(eng);
    if (e != ERROR_SUCCESS) return e;
    g_collect = 1;
    if (!g_eventSub) {
        FWPM_NET_EVENT_SUBSCRIPTION0 sub = {};
        FWPM_NET_EVENT_ENUM_TEMPLATE0 tpl = {};
        sub.enumTemplate = &tpl;
        if (FwpmNetEventSubscribe0(g_engine, &sub, NetEventCb, nullptr, &g_eventSub) != ERROR_SUCCESS) g_eventSub = nullptr;
    }
    return ERROR_SUCCESS;
}

static void WfpClose() {
    if (!g_engine) return;
    if (g_eventSub) FwpmNetEventUnsubscribe0(g_engine, g_eventSub);
    g_eventSub = nullptr;
    FwpmEngineClose0(g_engine);   // sesión dinámica: WFP borra la subcapa y todos los filtros
    g_engine = nullptr;
}

static DWORD AddFilter(const GUID& layer, const std::wstring& name, FWPM_FILTER_CONDITION0* conds, UINT32 n, UINT64& id) {
    FWPM_FILTER0 f = {};
    f.layerKey = layer;
    f.subLayerKey = kSubLayer;
    f.displayData.name = (wchar_t*)name.c_str();
    f.displayData.description = (wchar_t*)L"EscudoRed";
    f.action.type = FWP_ACTION_BLOCK;
    f.weight.type = FWP_UINT8;
    f.weight.uint8 = 15;
    f.numFilterConditions = n;
    f.filterCondition = n ? conds : nullptr;
    return FwpmFilterAdd0(g_engine, &f, nullptr, &id);
}

// Crea los filtros WFP de una regla. Devuelve false (y r.error) si algo falló.
static bool ApplyRule(Rule& r) {
    r.filters.clear();
    r.filterIn.clear();
    r.error.clear();
    if (!g_engine) { r.error = L"motor WFP cerrado"; return false; }
    std::wstring name = std::wstring(L"EscudoRed: ") + RuleTypeText(r.type) + L" " + r.target;
    struct L { const GUID* layer; bool v6; bool in; };
    std::vector<L> layers;
    bool out = r.type != RT_PROG_IN && r.type != RT_PORT_IN, in = r.type != RT_PROG_OUT && r.type != RT_PORT_OUT;
    int ipFam = 0;
    BYTE ip[16] = {};
    if (r.type == RT_IP && !ParseIp(r.target, ipFam, ip)) { r.error = L"IP no v\u00e1lida"; return false; }
    for (int v6 = 0; v6 < 2; ++v6) {
        if (r.type == RT_IP && (ipFam == AF_INET6) != (v6 == 1)) continue;
        if (out) layers.push_back({ v6 ? &kLayerConnectV6 : &kLayerConnectV4, v6 == 1, false });
        if (in) layers.push_back({ v6 ? &kLayerRecvAcceptV6 : &kLayerRecvAcceptV4, v6 == 1, true });
    }

    FWP_BYTE_BLOB* appId = nullptr;
    if (RuleIsProg(r.type)) {
        DWORD e = FwpmGetAppIdFromFileName0(r.target.c_str(), &appId);
        if (e != ERROR_SUCCESS || !appId) { r.error = Fmt(L"no se pudo leer el programa (0x%08lX)", e); return false; }
    }
    USHORT port = 0;
    if (r.type == RT_PORT_IN || r.type == RT_PORT_OUT) {
        int p = _wtoi(r.target.c_str());
        if (p <= 0 || p > 65535) { r.error = L"puerto no v\u00e1lido"; return false; }
        port = (USHORT)p;
    }

    DWORD err = FwpmTransactionBegin0(g_engine, 0);
    bool ok = err == ERROR_SUCCESS;
    FWP_BYTE_ARRAY16 ip6 = {};
    memcpy(ip6.byteArray16, ip, 16);
    for (auto& l : layers) {
        if (!ok) break;
        FWPM_FILTER_CONDITION0 c = {};
        UINT32 nc = 1;
        switch (r.type) {
        case RT_PROG_ALL: case RT_PROG_OUT: case RT_PROG_IN:
            c.fieldKey = kCondAppId;
            c.matchType = FWP_MATCH_EQUAL;
            c.conditionValue.type = FWP_BYTE_BLOB_TYPE;
            c.conditionValue.byteBlob = appId;
            break;
        case RT_IP:
            c.fieldKey = kCondRemoteAddr;
            c.matchType = FWP_MATCH_EQUAL;
            if (l.v6) { c.conditionValue.type = FWP_BYTE_ARRAY16_TYPE; c.conditionValue.byteArray16 = &ip6; }
            else { c.conditionValue.type = FWP_UINT32; UINT32 a; memcpy(&a, ip, 4); c.conditionValue.uint32 = ntohl(a); }
            break;
        case RT_PORT_IN: case RT_PORT_OUT:
            c.fieldKey = r.type == RT_PORT_IN ? kCondLocalPort : kCondRemotePort;
            c.matchType = FWP_MATCH_EQUAL;
            c.conditionValue.type = FWP_UINT16;
            c.conditionValue.uint16 = port;
            break;
        case RT_PANIC:   // todo lo que no sea loopback (127.0.0.1 / ::1)
            c.fieldKey = kCondFlags;
            c.matchType = FWP_MATCH_FLAGS_NONE_SET;
            c.conditionValue.type = FWP_UINT32;
            c.conditionValue.uint32 = FWP_CONDITION_FLAG_IS_LOOPBACK;
            break;
        }
        UINT64 id = 0;
        err = AddFilter(*l.layer, name, &c, nc, id);
        if (err == ERROR_SUCCESS) { r.filters.push_back(id); r.filterIn.push_back(l.in ? 1 : 0); }
        else ok = false;
    }
    if (appId) FwpmFreeMemory0((void**)&appId);
    if (ok) err = FwpmTransactionCommit0(g_engine);
    else FwpmTransactionAbort0(g_engine);
    if (!ok || err != ERROR_SUCCESS) {
        r.filters.clear();
        r.filterIn.clear();
        r.error = Fmt(L"WFP rechaz\u00f3 el filtro (0x%08lX)", err);
        return false;
    }
    return true;
}

static void RemoveRuleFilters(Rule& r) {
    if (g_engine) for (UINT64 id : r.filters) FwpmFilterDeleteById0(g_engine, id);
    r.filters.clear();
    r.filterIn.clear();
}

// Regla dueña de un filtro WFP; inbound = si ese filtro es de la capa de entrada
static Rule* RuleByFilter(UINT64 fid, bool* inbound = nullptr) {
    for (auto& r : g_rules)
        for (size_t i = 0; i < r.filters.size(); ++i)
            if (r.filters[i] == fid) {
                if (inbound) *inbound = i < r.filterIn.size() && r.filterIn[i];
                return &r;
            }
    return nullptr;
}

// ---------------------------------------------------------------------
//  Guardar / cargar reglas (reglas_escudo.txt junto al .exe)
// ---------------------------------------------------------------------
static std::wstring RulesFile() { return ExeDir() + L"\\reglas_escudo.txt"; }

static void SaveRules() {
    std::wstring t = L"# EscudoRed - reglas de bloqueo (tipo|objetivo|nota|creada). Se aplican al abrir el programa.\r\n";
    static const wchar_t* names[] = { L"programa", L"programa_salida", L"programa_entrada", L"ip", L"puerto_entrada", L"puerto_salida" };
    for (auto& r : g_rules) {
        if (r.type == RT_PANIC) continue;
        t += std::wstring(names[r.type]) + L"|" + r.target + L"|" + r.note + L"|" + r.created + L"\r\n";
    }
    std::string u = "\xEF\xBB\xBF" + WToUtf8(t);
    HANDLE f = CreateFileW(RulesFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr;
    WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(f);
}

static std::wstring NowText() { return NowStamp(L"%04d-%02d-%02d %02d:%02d"); }

static Rule* AddRule(int type, const std::wstring& target, const std::wstring& note, bool save = true, const std::wstring& created = L"") {
    for (auto& r : g_rules)
        if (r.type == type && EqualsI(r.target, target)) return &r;
    Rule r;
    r.id = g_nextRuleId++;
    r.type = type;
    r.target = target;
    r.note = note;
    r.created = created.empty() ? NowText() : created;
    ApplyRule(r);
    g_rules.push_back(r);
    if (save) SaveRules();
    return &g_rules.back();
}

static void DeleteRule(int id) {
    for (size_t i = 0; i < g_rules.size(); ++i)
        if (g_rules[i].id == id) {
            RemoveRuleFilters(g_rules[i]);
            if (g_rules[i].type == RT_PANIC) { g_panic = false; g_panicRule = 0; }
            g_rules.erase(g_rules.begin() + i);
            SaveRules();
            return;
        }
}

static void LoadRules() {
    std::wstring t = ReadTextFile(RulesFile());
    static const wchar_t* names[] = { L"programa", L"programa_salida", L"programa_entrada", L"ip", L"puerto_entrada", L"puerto_salida" };
    for (auto& line : SplitLines(t)) {
        std::wstring l = TrimSpaces(line);
        if (l.empty() || l[0] == L'#') continue;
        std::vector<std::wstring> p;
        size_t a = 0;
        while (true) {
            size_t b = l.find(L'|', a);
            p.push_back(l.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a));
            if (b == std::wstring::npos) break;
            a = b + 1;
        }
        if (p.size() < 2) continue;
        int type = -1;
        for (int i = 0; i < 6; ++i) if (EqualsI(p[0], names[i])) type = i;
        if (type < 0 || p[1].empty()) continue;
        AddRule(type, p[1], p.size() > 2 ? p[2] : L"", false, p.size() > 3 ? p[3] : L"");
    }
}

static void SetPanic(bool on) {
    if (on == g_panic) return;
    if (on) {
        Rule* r = AddRule(RT_PANIC, L"todo menos 127.0.0.1", L"activado a mano", false);
        g_panicRule = r->id;
        g_panic = r->error.empty();
        if (!g_panic) DeleteRule(r->id);
    } else if (g_panicRule) {
        DeleteRule(g_panicRule);
    }
}
