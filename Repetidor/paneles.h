// =====================================================================
//  paneles.h - Pestañas "Proxy" y "Mapa del sitio" de la ventana
//  (se incluye dentro de main.cpp: usa sus utilidades y globales)
// =====================================================================
#pragma once
#include <gdiplus.h>

enum {
    IDC_PXRUN = 600, IDC_PXLBLPORT, IDC_PXPORT, IDC_PXINTER, IDC_PXMITM, IDC_PXBROWSER, IDC_PXOPEN, IDC_PXCA, IDC_PXINFO,
    IDC_ICLBL, IDC_ICEDIT, IDC_ICFWD, IDC_ICDROP, IDC_ICALL,
    IDC_PXFILTER, IDC_PXHIDE, IDC_PXCLEAR, IDC_PXTOREP, IDC_PXSPIDER, IDC_PXLIST, IDC_PXREQ, IDC_PXRESP,
    IDC_SPLBL, IDC_SPURL, IDC_SPGO, IDC_SPSTOP, IDC_SPLBLD, IDC_SPDEPTH, IDC_SPLBLP, IDC_SPMAX, IDC_SPLBLT, IDC_SPTHR, IDC_SPLBLW, IDC_SPDELAY,
    IDC_SPSUBS, IDC_SPROBOTS, IDC_SPJS, IDC_SPCOOKIE, IDC_SPCLEAR, IDC_SPEXPORT, IDC_SPPROG,
    IDC_MAPTREE, IDC_MAPTABS, IDC_GRRADIAL, IDC_GRTREE, IDC_GRFIT, IDC_GRAPH, IDC_MAPINFO, IDC_MAPREQ, IDC_MAPRESP, IDC_MAPTOREP
};
enum {
    IDM_PX_TOREP = 700, IDM_PX_SPIDER, IDM_PX_CURL, IDM_PX_URL, IDM_CA_EXPORT, IDM_CA_INSTALL, IDM_CA_REMOVE, IDM_CA_REGEN, IDM_CA_FOLDER,
    IDM_MAP_TOREP, IDM_MAP_SPIDER, IDM_MAP_URL, IDM_MAP_TOGGLE, IDM_MAP_EXPANDALL, IDM_MAP_COLLAPSEALL, IDM_MAP_OPEN
};

static void ShowMode(int m);
static HWND g_hPxRun, g_hPxLblPort, g_hPxPort, g_hPxInter, g_hPxMitm, g_hPxBrowser, g_hPxOpen, g_hPxCA, g_hPxInfo;
static HWND g_hIcLbl, g_hIcEdit, g_hIcFwd, g_hIcDrop, g_hIcAll;
static HWND g_hPxFilter, g_hPxHide, g_hPxClear, g_hPxToRep, g_hPxSpider, g_hPxList, g_hPxReq, g_hPxResp;
static HWND g_hSpLbl, g_hSpUrl, g_hSpGo, g_hSpStop, g_hSpLblD, g_hSpDepth, g_hSpLblP, g_hSpMax, g_hSpLblT, g_hSpThr, g_hSpLblW, g_hSpDelay;
static HWND g_hSpSubs, g_hSpRobots, g_hSpJs, g_hSpCookie, g_hSpClear, g_hSpExport, g_hSpProg;
static HWND g_hMapTree, g_hMapTabs, g_hGrRadial, g_hGrTree, g_hGrFit, g_hGraph, g_hMapInfo, g_hMapReq, g_hMapResp, g_hMapToRep;
static std::vector<HWND> g_grp[4];
static std::vector<Browser> g_browsers;

static std::vector<std::shared_ptr<HistItem>> g_pxView;
static std::shared_ptr<HistItem> g_pxSel;
static int g_pxLastId = 0;
static bool g_pxRebuild = true;
static std::shared_ptr<IcSlot> g_icShown;
static std::string g_icShownText;

static int g_mapTab = 0, g_treeCount = 0, g_treeGen = -1, g_treeVer = -1, g_mapSel = -1;
static bool g_spWasRunning = false;

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static HWND PMake(int mode, const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    g_grp[mode].push_back(h);
    return h;
}
static HWND PRich(int mode, int id) {
    HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                             0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, EM_SETBKGNDCOLOR, 0, K_INPUT);
    SendMessageW(h, EM_EXLIMITTEXT, 0, 64 << 20);
    SendMessageW(h, EM_SETTARGETDEVICE, 0, 1);
    if (g_kBuild >= 17763) SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
    g_grp[mode].push_back(h);
    return h;
}
static std::wstring ReqText(const std::string& req) {
    std::string r = req.size() > 300000 ? req.substr(0, 300000) : req;
    return CRLF(BytesToText(r, ""));
}
static void SendToRepeater(const std::string& req, const std::wstring& host, int port, bool https) {
    SaveCurTab();
    AddTab(ReqText(req), host, port, https);
    RefreshTabTitles();
    TabCtrl_SetCurSel(g_hModeTabs, 0);
    ShowMode(0);
    g_msg = L"Petición enviada al Repetidor: cámbiala y pulsa Ctrl+Enter";
    UpdateStatus();
}
static std::string GetReqFor(const std::wstring& url) {
    Url u = ParseUrl(url);
    return "GET " + u.path + " HTTP/1.1\r\nHost: " + WToUtf8(HostHeader(u)) + "\r\nUser-Agent: " + kUA +
           "\r\nAccept: */*\r\nAccept-Encoding: gzip, deflate\r\nAccept-Language: es-ES,es;q=0.9\r\nConnection: close\r\n\r\n";
}
static void StartSpiderAt(const std::wstring& url) {
    SetWindowTextW(g_hSpUrl, url.c_str());
    TabCtrl_SetCurSel(g_hModeTabs, 2);
    ShowMode(2);
    PostMessageW(g_hWnd, WM_COMMAND, IDC_SPGO, 0);
}
static void SaveTextFile(const std::wstring& path, const std::wstring& text) {
    std::string u = "\xEF\xBB\xBF" + WToUtf8(text);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}

// ---------------------------------------------------------------------
//  PROXY: historial
// ---------------------------------------------------------------------
static bool PxMatches(const HistItem& h) {
    if (Checked(g_hPxHide) && (IsStaticPath(h.path) || h.tunnel)) {
        if (!h.tunnel) return false;
        if (h.note.find(L"Túnel") != std::wstring::npos && g_mitm) return false;
    }
    std::wstring f = TrimSpaces(GetText(g_hPxFilter));
    if (f.empty()) return true;
    std::wstring hay = Utf8ToW(h.method) + L" " + h.Url() + L" " + (h.res ? std::to_wstring(h.res->status) : L"") + L" " + h.note +
                       (h.res ? L" " + Utf8ToW(h.res->Header("Content-Type")) : L"");
    return ContainsI(hay, f);
}
static int PxIndexOf(const std::shared_ptr<HistItem>& it) {
    for (int i = (int)g_pxView.size() - 1; i >= 0; --i) if (g_pxView[i] == it) return i;
    return -1;
}
static void PxShowSelected() {
    auto it = g_pxSel;
    if (!it) {
        SetWindowTextW(g_hPxReq, L"");
        RenderResultTo(g_hPxResp, nullptr, L"Elige una petición de la lista.\n\nConfigura el navegador con el proxy (o usa «Abrir navegador») y navega: todo lo que pase sale aquí.");
        return;
    }
    SetWindowTextW(g_hPxReq, it->req.empty() ? (Utf8ToW(it->method) + L" " + it->host + Fmt(L":%d", it->port)).c_str() : ReqText(it->req).c_str());
    std::wstring note = it->note;
    if (it->edited) note = L"Petición EDITADA en la interceptación. " + note;
    RenderResultTo(g_hPxResp, it->tunnel ? nullptr : it->res, it->tunnel ? L"Túnel HTTPS sin descifrar: el proxy solo ve el destino.\n\nActiva «Descifrar HTTPS» y haz que el navegador confíe en la CA del Repetidor para ver el contenido." : L"(sin respuesta)", note);
}
static void PxRefresh() {
    std::vector<std::shared_ptr<HistItem>> add;
    bool rebuild = g_pxRebuild;
    {
        std::lock_guard<std::mutex> lk(g_histMx);
        if (rebuild) { g_pxView.clear(); for (auto& h : g_hist) if (PxMatches(*h)) g_pxView.push_back(h); }
        else {
            size_t i = g_hist.size();
            while (i > 0 && g_hist[i - 1]->id > g_pxLastId) --i;
            for (; i < g_hist.size(); ++i) if (PxMatches(*g_hist[i])) add.push_back(g_hist[i]);
        }
        g_pxLastId = g_hist.empty() ? g_pxLastId : std::max(g_pxLastId, g_hist.back()->id);
    }
    g_pxRebuild = false;
    int oldCount = ListView_GetItemCount(g_hPxList);
    int top = ListView_GetTopIndex(g_hPxList), per = ListView_GetCountPerPage(g_hPxList);
    bool atBottom = oldCount == 0 || top + per >= oldCount - 1;
    for (auto& a : add) g_pxView.push_back(a);
    if (rebuild || !add.empty()) {
        ListView_SetItemCountEx(g_hPxList, (int)g_pxView.size(), LVSICF_NOSCROLL | (rebuild ? 0 : LVSICF_NOINVALIDATEALL));
        if (rebuild) {
            int si = g_pxSel ? PxIndexOf(g_pxSel) : -1;
            ListView_SetItemState(g_hPxList, -1, 0, LVIS_SELECTED);
            if (si >= 0) { ListView_SetItemState(g_hPxList, si, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); ListView_EnsureVisible(g_hPxList, si, FALSE); }
        } else if (atBottom && !g_pxView.empty()) ListView_EnsureVisible(g_hPxList, (int)g_pxView.size() - 1, FALSE);
    }
    InvalidateRect(g_hPxList, nullptr, FALSE);
}
static void PxListDisp(NMLVDISPINFOW* di) {
    if (!(di->item.mask & LVIF_TEXT) || di->item.iItem < 0 || di->item.iItem >= (int)g_pxView.size()) return;
    static std::wstring s;
    const HistItem& h = *g_pxView[di->item.iItem];
    switch (di->item.iSubItem) {
    case 0: s = std::to_wstring(h.id); break;
    case 1: s = Fmt(L"%02d:%02d:%02d", h.time.wHour, h.time.wMinute, h.time.wSecond); break;
    case 2: s = h.tunnel ? L"TÚNEL" : h.ws ? L"WS" : Utf8ToW(h.method); break;
    case 3: s = std::wstring(h.https ? L"https://" : L"http://") + h.host + (((h.https && h.port == 443) || (!h.https && h.port == 80)) ? L"" : Fmt(L":%d", h.port)); break;
    case 4: s = Utf8ToW(h.path.size() > 400 ? h.path.substr(0, 400) : h.path); break;
    case 5: s = h.dropped ? L"descart." : !h.res ? L"" : h.res->ok ? std::to_wstring(h.res->status) : L"error"; break;
    case 6: s = h.res && h.res->ok ? FormatBytes((double)h.res->body.size()) : L""; break;
    case 7: { std::string ct = h.res ? h.res->Header("Content-Type") : ""; s = Utf8ToW(ct.substr(0, ct.find(';'))); break; }
    case 8: s = h.res && h.res->t.total > 0 ? Fmt(L"%.0f", h.res->t.total) : L""; break;
    case 9: s = (h.edited ? L"\u270E editada  " : L"") + h.note; break;
    }
    di->item.pszText = (LPWSTR)s.c_str();
}
static LRESULT PxListDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT: DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: DrawRowBg(cd->nmcd); return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int i = (int)cd->nmcd.dwItemSpec;
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        cd->clrText = K_TEXT;
        if (i < 0 || i >= (int)g_pxView.size()) return CDRF_DODEFAULT;
        const HistItem& h = *g_pxView[i];
        int st = h.res && h.res->ok ? h.res->status : 0;
        switch (cd->iSubItem) {
        case 0: case 1: cd->clrText = K_DIM; break;
        case 2: cd->clrText = h.tunnel ? K_DIM : h.method == "GET" ? K_BLUE : h.method == "POST" ? K_MAGENTA : K_YELLOW; break;
        case 3: cd->clrText = h.https ? K_CYAN : K_ORANGE; break;
        case 4: cd->clrText = h.edited ? K_YELLOW : K_TEXT; break;
        case 5: cd->clrText = h.dropped ? K_RED : !h.res ? K_DIM : !h.res->ok ? K_RED : StatusColor(st); break;
        case 9: cd->clrText = h.edited ? K_YELLOW : K_TEXT2; break;
        default: cd->clrText = K_TEXT2;
        }
        if (h.tunnel) cd->clrText = cd->iSubItem == 9 ? K_TEXT2 : K_DIM;
        return CDRF_NEWFONT;
    }
    }
    return CDRF_DODEFAULT;
}

// ---------------------------------------------------------------------
//  PROXY: interceptación
// ---------------------------------------------------------------------
static void IcUpdate() {
    std::shared_ptr<IcSlot> front;
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lk(g_icMx);
        for (auto& s : g_icQueue) if (s->decision == 0) { if (!front) front = s; n++; }
    }
    if (front != g_icShown) {
        g_icShown = front;
        g_icShownText = front ? front->text : "";
        SetWindowTextW(g_hIcEdit, front ? ReqText(front->text).c_str() : L"");
        if (front) {
            if (GetForegroundWindow() != g_hWnd) FlashWindow(g_hWnd, TRUE);
            SetFocus(g_hIcEdit);
        }
    }
    std::wstring lbl = front ? Fmt(L"INTERCEPTADA  (%d en espera)   ", (int)n) + front->item->Url() + L"   \u2014  edítala y pulsa Reenviar"
                             : L"INTERCEPTAR activado: esperando la próxima petición del navegador...  (imágenes, CSS, JS y fuentes pasan solas)";
    SetWindowTextW(g_hIcLbl, lbl.c_str());
    EnableWindow(g_hIcFwd, front != nullptr);
    EnableWindow(g_hIcDrop, front != nullptr);
    EnableWindow(g_hIcEdit, front != nullptr);
}
static void IcDecide(int d) {
    auto s = g_icShown;
    if (!s) return;
    std::wstring now = GetText(g_hIcEdit);
    {
        std::lock_guard<std::mutex> lk(g_icMx);
        if (d == 1 && now != ReqText(g_icShownText)) { std::string m, hh; s->text = PrepareRequest(now, true, m, hh); }
        s->decision = d;
    }
    g_icCv.notify_all();
    g_icShown = nullptr;
    IcUpdate();
}
static void Layout();
static void SetIntercept(bool on) {
    g_intercept = on;
    Check(g_hPxInter, on);
    if (!on) { g_icCv.notify_all(); g_icShown = nullptr; }
    Layout();
    ShowMode(g_mode);
    IcUpdate();
}

// ---------------------------------------------------------------------
//  PROXY: estado, CA y navegadores
// ---------------------------------------------------------------------
static void PxUpdateInfo() {
    bool inst = CaInstalled();
    std::wstring s;
    if (g_px.running) s = Fmt(L"\u25CF Proxy escuchando en 127.0.0.1:%d", g_px.port);
    else s = L"\u25CB Proxy detenido";
    s += g_mitm ? (g_ca.ok ? L"   \u00b7   HTTPS: se descifra" : L"   \u00b7   HTTPS: CA no disponible (" + g_ca.err + L")") : L"   \u00b7   HTTPS: túnel sin descifrar";
    s += inst ? L"   \u00b7   CA instalada en Windows" : L"   \u00b7   CA no instalada en Windows (no hace falta con «Abrir navegador»)";
    s += L"   \u00b7   en cualquier navegador: proxy 127.0.0.1:" + std::to_wstring(g_px.running ? g_px.port : _wtoi(GetText(g_hPxPort).c_str())) + L" y http://repetidor/";
    SetWindowTextW(g_hPxInfo, s.c_str());
    SetWindowTextW(g_hPxRun, g_px.running ? L"\u25A0  Detener proxy" : L"\u25B6  Iniciar proxy");
    EnableWindow(g_hPxPort, !g_px.running);
}
static void PxToggle() {
    if (g_px.running) { ProxyStop(); g_msg = L"Proxy detenido"; }
    else {
        int port = _wtoi(GetText(g_hPxPort).c_str());
        if (port <= 0 || port > 65535) port = 8080;
        std::wstring err;
        if (ProxyStart(port, err)) { RegSet(L"PuertoProxy", (DWORD)port); g_msg = Fmt(L"Proxy en 127.0.0.1:%d", port); }
        else { g_msg = err; MessageBoxW(g_hWnd, err.c_str(), L"Repetidor \u2014 proxy", MB_ICONWARNING); }
    }
    PxUpdateInfo();
    UpdateStatus();
}
static void PxOpenBrowser() {
    int i = (int)SendMessageW(g_hPxBrowser, CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g_browsers.size()) { MessageBoxW(g_hWnd, L"No encontré navegadores instalados.\nConfigura el tuyo a mano: proxy HTTP y HTTPS 127.0.0.1 y el puerto del Repetidor.", L"Repetidor", MB_ICONINFORMATION); return; }
    if (!g_px.running) PxToggle();
    if (!g_px.running) return;
    std::wstring err;
    if (!OpenBrowser(g_browsers[i], g_px.port, err)) { MessageBoxW(g_hWnd, err.c_str(), L"Repetidor", MB_ICONWARNING); return; }
    RegSet(L"Navegador", (DWORD)i);
    g_msg = g_browsers[i].name + (g_browsers[i].firefox ? L" abierto con el proxy: en la página que sale, descarga el certificado y marca «Confiar para identificar sitios web»"
                                                         : L" abierto con el proxy (perfil aparte, ya confía en la CA del Repetidor)");
    UpdateStatus();
}
static void PxCaMenu() {
    RECT r;
    GetWindowRect(g_hPxCA, &r);
    bool inst = CaInstalled();
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_CA_EXPORT, L"Guardar el certificado de la CA (.crt)...");
    AppendMenuW(m, MF_STRING | (inst ? MF_GRAYED : 0), IDM_CA_INSTALL, L"Instalar en Windows (Chrome, Edge y demás programas)");
    AppendMenuW(m, MF_STRING, IDM_CA_REMOVE, L"Quitar de Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_CA_REGEN, L"Crear una CA nueva (invalida la anterior)");
    AppendMenuW(m, MF_STRING, IDM_CA_FOLDER, L"Abrir la carpeta de la CA");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, (L"Huella SHA-1: " + g_ca.caSha1.substr(0, 29) + L"...").c_str());
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    std::wstring err;
    switch (cmd) {
    case IDM_CA_EXPORT: {
        wchar_t file[MAX_PATH] = L"Repetidor-CA.crt";
        OPENFILENAMEW of = { sizeof(of) };
        of.hwndOwner = g_hWnd;
        of.lpstrFilter = L"Certificado (*.crt)\0*.crt\0Todos\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.lpstrDefExt = L"crt";
        of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
        if (GetSaveFileNameW(&of)) {
            HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD w;
            if (f != INVALID_HANDLE_VALUE) { WriteFile(f, g_ca.caDer.data(), (DWORD)g_ca.caDer.size(), &w, nullptr); CloseHandle(f); g_msg = L"Certificado guardado: " + FileNameOf(file); }
        }
        break;
    }
    case IDM_CA_INSTALL:
        if (MessageBoxW(g_hWnd, L"Se añadirá la CA del Repetidor a «Entidades de certificación raíz de confianza» de TU usuario.\n\n"
                                 L"Así Chrome, Edge y otros programas aceptarán el HTTPS descifrado por el proxy.\n"
                                 L"Windows te mostrará un aviso de seguridad: pulsa «Sí» si estás de acuerdo.\n\n"
                                 L"La clave privada de esta CA solo existe en tu PC. Quítala cuando termines (Certificado CA \u2192 Quitar de Windows).",
                        L"Instalar la CA", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) break;
        g_msg = CaInstall(true, err) ? L"CA instalada en Windows" : L"No se instaló: " + err;
        break;
    case IDM_CA_REMOVE: g_msg = CaInstall(false, err) ? L"CA quitada de Windows" : L"No se quitó: " + err; break;
    case IDM_CA_REGEN:
        if (MessageBoxW(g_hWnd, L"Se crea una CA nueva. Tendrás que volver a confiar en ella en los navegadores (los perfiles de «Abrir navegador» se actualizan solos).\n\n¿Seguir?",
                        L"Nueva CA", MB_YESNO | MB_ICONQUESTION) != IDYES) break;
        CaInit(true);
        g_msg = g_ca.ok ? L"CA nueva creada" : L"Error: " + g_ca.err;
        break;
    case IDM_CA_FOLDER: OpenInExplorer(CaDir() + L"\\ca.cer"); break;
    }
    PxUpdateInfo();
    UpdateStatus();
}
static void PxContextMenu(POINT pt) {
    if (!g_pxSel) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (g_pxSel->tunnel ? MF_GRAYED : 0), IDM_PX_TOREP, L"Enviar al Repetidor\tCtrl+R");
    AppendMenuW(m, MF_STRING, IDM_PX_SPIDER, L"Spider desde aquí (dibujar la web)");
    AppendMenuW(m, MF_STRING, IDM_PX_URL, L"Copiar URL");
    AppendMenuW(m, MF_STRING | (g_pxSel->tunnel ? MF_GRAYED : 0), IDM_PX_CURL, L"Copiar como curl");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    auto it = g_pxSel;
    if (cmd == IDM_PX_TOREP) SendToRepeater(it->req, it->host, it->port, it->https);
    else if (cmd == IDM_PX_SPIDER) StartSpiderAt(it->Url());
    else if (cmd == IDM_PX_URL) { CopyToClipboard(it->Url()); g_msg = L"URL copiada"; }
    else if (cmd == IDM_PX_CURL) { CopyToClipboard(CRLF(ToCurl(it->req, it->host, it->port, it->https, true))); g_msg = L"curl copiado"; }
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  MAPA: árbol (TreeView)
// ---------------------------------------------------------------------
static COLORREF NodeColor(const MapNode& n) {
    if (n.parent < 0) return K_ACCENT;
    if (n.status < 0) return K_RED;
    if (n.status > 0) return StatusColor(n.status);
    if (n.flags & MAP_FORM) return K_MAGENTA;
    if (n.flags & MAP_STATIC) return RGB(95, 120, 160);
    if (!n.kids.empty()) return K_TEXT2;
    return K_DIM;
}
static void MapTreeSync() {
    int ver = g_mapVer;
    if (ver == g_treeVer) return;
    g_treeVer = ver;
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    if (g_treeGen != g_mapGen) {
        g_treeGen = g_mapGen;
        TreeView_DeleteAllItems(g_hMapTree);
        g_treeCount = 0;
        g_mapSel = -1;
    }
    if (g_treeCount < (int)g_map.size()) {
        SendMessageW(g_hMapTree, WM_SETREDRAW, FALSE, 0);
        for (int i = g_treeCount; i < (int)g_map.size(); ++i) {
            MapNode& n = g_map[i];
            TVINSERTSTRUCTW ins = {};
            ins.hParent = n.parent < 0 ? TVI_ROOT : g_map[n.parent].ti;
            ins.hInsertAfter = TVI_SORT;
            ins.item.mask = TVIF_TEXT | TVIF_PARAM;
            ins.item.pszText = (LPWSTR)n.name.c_str();
            ins.item.lParam = i;
            n.ti = TreeView_InsertItem(g_hMapTree, &ins);
            if (n.parent >= 0 && g_map[n.parent].parent < 0 && g_map[n.parent].kids.size() < 300) TreeView_Expand(g_hMapTree, g_map[n.parent].ti, TVE_EXPAND);
        }
        g_treeCount = (int)g_map.size();
        SendMessageW(g_hMapTree, WM_SETREDRAW, TRUE, 0);
    }
    InvalidateRect(g_hMapTree, nullptr, FALSE);
}
static LRESULT MapTreeDraw(NMTVCUSTOMDRAW* cd) {
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
        int i = (int)cd->nmcd.lItemlParam;
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        if (i >= 0 && i < (int)g_map.size()) cd->clrText = NodeColor(g_map[i]);
        if (cd->nmcd.uItemState & CDIS_SELECTED) { cd->clrTextBk = RGB(60, 40, 90); cd->clrText = K_TEXT; }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

// ---------------------------------------------------------------------
//  MAPA: detalle de un nodo
// ---------------------------------------------------------------------
static void MapShowDetail() {
    std::shared_ptr<MapEx> ex;
    std::wstring url, info;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        if (g_mapSel < 0 || g_mapSel >= (int)g_map.size()) {
            SetRtf(g_hMapInfo, Rtf().Done());
            SetWindowTextW(g_hMapReq, L"");
            RenderResultTo(g_hMapResp, nullptr, L"Elige una página en el árbol o en el dibujo.");
            return;
        }
        const MapNode& n = g_map[g_mapSel];
        url = n.url;
        ex = n.ex;
        Rtf r;
        r.Put(C_CYAN, n.url + L"\n");
        r.Put(C_DIM, L"Estado: ");
        r.Put(n.status > 0 ? (n.status >= 400 ? C_ORANGE : C_GREEN) : n.status < 0 ? C_RED : C_DIM, n.status > 0 ? std::to_wstring(n.status) : n.status < 0 ? L"error" : L"sin descargar");
        if (!n.mime.empty()) { r.Put(C_DIM, L"    Tipo: "); r.Put(C_TEXT, n.mime); }
        if (n.size) { r.Put(C_DIM, L"    Tamaño: "); r.Put(C_TEXT, FormatBytes((double)n.size)); }
        if (!n.methods.empty()) { r.Put(C_DIM, L"    Métodos: "); std::wstring m; for (auto& x : n.methods) m += x + L" "; r.Put(C_MAGENTA, m); }
        r.Put(C_TEXT, L"\n");
        if (!n.params.empty()) { r.Put(C_DIM, L"Parámetros: "); std::wstring p; for (auto& x : n.params) p += x + L"  "; r.Put(C_YELLOW, p + L"\n"); }
        std::wstring src;
        if (n.flags & MAP_PROXY) src += L"navegando · ";
        if (n.flags & MAP_SPIDER) src += L"spider · ";
        if (n.flags & MAP_ROBOTS) src += L"robots.txt · ";
        if (n.flags & MAP_SITEMAPX) src += L"sitemap.xml · ";
        if (n.flags & MAP_JS) src += L"ruta en JavaScript · ";
        if (n.flags & MAP_FORM) src += L"destino de formulario · ";
        if (n.flags & MAP_STATIC) src += L"archivo estático (no se descarga) · ";
        if (!src.empty()) { r.Put(C_DIM, L"Encontrado por: "); r.Put(C_TEXT2, src.substr(0, src.size() - 3) + L"\n"); }
        if (!n.kids.empty()) { r.Put(C_DIM, L"Contiene: "); r.Put(C_TEXT2, Fmt(L"%d elementos\n", (int)n.kids.size())); }
        if (!n.note.empty()) r.Put(C_ORANGE, n.note + L"\n");
        SetRtf(g_hMapInfo, r.Done());
    }
    if (ex) { SetWindowTextW(g_hMapReq, ReqText(ex->req).c_str()); RenderResultTo(g_hMapResp, ex->res, L"(sin respuesta)"); }
    else {
        SetWindowTextW(g_hMapReq, ReqText(GetReqFor(url)).c_str());
        RenderResultTo(g_hMapResp, nullptr, L"Esta ruta se conoce (enlace, robots.txt, JavaScript...) pero no se ha descargado.\n\n«Enviar al Repetidor» para pedirla a mano.");
    }
}
static void MapSendSelected() {
    std::shared_ptr<MapEx> ex;
    std::wstring url;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        if (g_mapSel < 0 || g_mapSel >= (int)g_map.size()) return;
        ex = g_map[g_mapSel].ex;
        url = g_map[g_mapSel].url;
    }
    if (ex) SendToRepeater(ex->req, ex->host, ex->port, ex->https);
    else { Url u = ParseUrl(url); SendToRepeater(GetReqFor(url), u.host, u.port, u.https); }
}

// ---------------------------------------------------------------------
//  MAPA: dibujo de la estructura (GDI+)
// ---------------------------------------------------------------------
static bool g_grRadial = true, g_grUserMoved = false, g_grDrag = false;
static float g_grScale = 1, g_grOffX = 0, g_grOffY = 0;
static int g_grLayoutVer = -1, g_grHover = -1;
static POINT g_grDragPt;
static std::set<int> g_grUserToggled;
static std::vector<int> g_grVis;
static int g_grLeavesTotal = 0;
static ULONG_PTR g_gdipTok = 0;
static const float kColW = 250, kRowH = 26, kPillH = 20;

static float PillW(const MapNode& n) { return std::min(n.parent < 0 ? 300.f : 220.f, 18.f + 7.2f * (float)n.name.size()); }

static int GrLeaves(int i) {
    MapNode& n = g_map[i];
    if (!g_grUserToggled.count(i)) n.collapsed = n.parent >= 0 && n.kids.size() > 40;
    if (n.collapsed || n.kids.empty()) return n.leaves = 1;
    int s = 0;
    for (int k : n.kids) s += GrLeaves(k);
    return n.leaves = s;
}
static void GrPlaceTree(int i, float& row) {
    MapNode& n = g_map[i];
    n.vis = true;
    g_grVis.push_back(i);
    n.x = n.depth * kColW;
    if (n.collapsed || n.kids.empty()) { n.y = row++ * kRowH; return; }
    for (int k : n.kids) GrPlaceTree(k, row);
    n.y = (g_map[n.kids.front()].y + g_map[n.kids.back()].y) / 2;
}
static void GrPlaceRadial(int i, float a0, float a1, float ring, int depthOff) {
    MapNode& n = g_map[i];
    n.vis = true;
    g_grVis.push_back(i);
    n.a0 = a0;
    n.a1 = a1;
    float a = (a0 + a1) / 2, r = (n.depth + depthOff) * ring;
    n.x = r * cosf(a);
    n.y = r * sinf(a);
    if (n.collapsed || n.kids.empty()) return;
    float cur = a0;
    for (int k : n.kids) {
        float span = (a1 - a0) * g_map[k].leaves / std::max(1, n.leaves);
        GrPlaceRadial(k, cur, cur + span, ring, depthOff);
        cur += span;
    }
}
static void GrFit();
static void GrLayout(bool force = false) {
    int ver = g_mapVer;
    if (!force && ver == g_grLayoutVer) return;
    g_grLayoutVer = ver;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        for (auto& n : g_map) n.vis = false;
        g_grVis.clear();
        g_grLeavesTotal = 0;
        int maxDepth = 1;
        for (int r : g_mapRoots) g_grLeavesTotal += GrLeaves(r);
        if (g_grRadial) {
            for (auto& n : g_map) if (n.depth > maxDepth) maxDepth = n.depth;
            bool multi = g_mapRoots.size() > 1;
            int off = multi ? 1 : 0;
            float ring = std::max(140.f, g_grLeavesTotal * 16.f / (2 * 3.14159f * std::max(1, std::min(maxDepth + off, 4))));
            ring = std::min(ring, 900.f);
            float cur = -3.14159f / 2;
            for (int r : g_mapRoots) {
                float span = 2 * 3.14159f * g_map[r].leaves / std::max(1, g_grLeavesTotal);
                GrPlaceRadial(r, cur, cur + span, ring, off);
                cur += span;
            }
        } else {
            float row = 0;
            for (int r : g_mapRoots) { GrPlaceTree(r, row); row += 1; }
        }
    }
    if (!g_grUserMoved) GrFit();
    InvalidateRect(g_hGraph, nullptr, FALSE);
}
static void GrFit() {
    RECT rc;
    GetClientRect(g_hGraph, &rc);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        for (int i : g_grVis) {
            if (i >= (int)g_map.size()) continue;
            const MapNode& n = g_map[i];
            float w = g_grRadial ? 120.f : PillW(n);
            x0 = std::min(x0, n.x - (g_grRadial ? w : 0)); x1 = std::max(x1, n.x + w);
            y0 = std::min(y0, n.y - 20); y1 = std::max(y1, n.y + 20);
        }
    }
    if (x0 > x1) { g_grScale = 1; g_grOffX = (float)rc.right / 2; g_grOffY = (float)rc.bottom / 2; return; }
    float w = std::max(1.f, x1 - x0), h = std::max(1.f, y1 - y0);
    float pad = (float)S(30);
    g_grScale = std::min(((float)rc.right - 2 * pad) / w, ((float)rc.bottom - 2 * pad - S(40)) / h);
    g_grScale = std::max(0.04f, std::min(g_grScale, 1.6f));
    g_grOffX = (float)rc.right / 2 - (x0 + x1) / 2 * g_grScale;
    g_grOffY = ((float)rc.bottom + S(20)) / 2 - (y0 + y1) / 2 * g_grScale;
}
static int GrHit(int mx, int my) {
    float wx = (mx - g_grOffX) / g_grScale, wy = (my - g_grOffY) / g_grScale;
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    int best = -1;
    float bestD = 1e9f;
    for (int i : g_grVis) {
        if (i >= (int)g_map.size()) continue;
        const MapNode& n = g_map[i];
        if (g_grRadial) {
            float dx = (n.x - wx) * g_grScale, dy = (n.y - wy) * g_grScale, d = dx * dx + dy * dy;
            float rr = (float)S(9) + (n.parent < 0 ? 10 * g_grScale : 0);
            if (d < rr * rr && d < bestD) { bestD = d; best = i; }
        } else if (wx >= n.x && wx <= n.x + PillW(n) && fabsf(wy - n.y) <= kPillH / 2) return i;
    }
    return best;
}

static Gdiplus::Color GC(COLORREF c, BYTE a = 255) { return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

static void GrPaint(HDC dc, int W, int H) {
    using namespace Gdiplus;
    // fondo: wallpaper difuminado + capa oscura
    if (HBITMAP wb = WallFor(dc, W, H)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wb);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        FillAlpha(dc, { 0, 0, W, H }, RGB(8, 10, 14), 200);
    } else FillSolid(dc, { 0, 0, W, H }, K_PANEL);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    FontFamily ff(L"Segoe UI");
    float sc = g_grScale;
    auto SX = [&](float x) { return x * sc + g_grOffX; };
    auto SY = [&](float y) { return y * sc + g_grOffY; };
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    if (g_map.empty()) {
        Font f(&ff, (REAL)S(15), FontStyleRegular, UnitPixel);
        SolidBrush b(GC(K_TEXT2));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"Aquí se dibuja la estructura de la web.\n\nEscribe una URL arriba y pulsa «Spider»,\no navega con el proxy activado.", -1, &f, RectF(0, 0, (REAL)W, (REAL)H), &sf, &b);
        return;
    }
    bool labels = g_grRadial ? sc > 0.45f : sc > 0.32f;
    float fpx = std::max(7.f, std::min(15.f, 11.5f * sc * (g_grRadial ? 1.f : 1.1f)));
    Font font(&ff, fpx, FontStyleRegular, UnitPixel), fontB(&ff, fpx + 1, FontStyleBold, UnitPixel), small(&ff, (REAL)S(11), FontStyleRegular, UnitPixel);
    RectF view(-300, -60, (REAL)W + 600, (REAL)H + 120);
    // con varios sitios en modo radial: un centro que los une
    bool hub = g_grRadial && g_mapRoots.size() > 1;
    if (hub) {
        PointF c(SX(0), SY(0));
        for (int r : g_mapRoots) {
            if (r >= (int)g_map.size() || !g_map[r].vis) continue;
            Pen pen(GC(K_ACCENT, 110), 1.6f);
            g.DrawLine(&pen, c, PointF(SX(g_map[r].x), SY(g_map[r].y)));
        }
        SolidBrush hb(GC(K_ACCENT));
        g.FillEllipse(&hb, c.X - 7, c.Y - 7, 14.f, 14.f);
        StringFormat sfc;
        sfc.SetAlignment(StringAlignmentCenter);
        std::wstring t = Fmt(L"%d sitios", (int)g_mapRoots.size());
        SolidBrush tb(GC(K_TEXT));
        g.DrawString(t.c_str(), -1, &fontB, RectF(c.X - 100, c.Y + 9, 200, fpx * 1.8f), &sfc, &tb);
    }
    // aristas
    for (int i : g_grVis) {
        if (i >= (int)g_map.size()) continue;
        const MapNode& n = g_map[i];
        if (n.parent < 0 || !g_map[n.parent].vis) continue;
        const MapNode& p = g_map[n.parent];
        PointF a, b;
        if (g_grRadial) { a = PointF(SX(p.x), SY(p.y)); b = PointF(SX(n.x), SY(n.y)); }
        else { a = PointF(SX(p.x + PillW(p)), SY(p.y)); b = PointF(SX(n.x), SY(n.y)); }
        if (!view.Contains(a) && !view.Contains(b)) continue;
        Pen pen(GC(NodeColor(n), n.status > 0 ? 120 : 60), std::max(0.8f, 1.3f * std::min(1.f, sc)));
        if (g_grRadial) g.DrawLine(&pen, a, b);
        else { float mx = (a.X + b.X) / 2; g.DrawBezier(&pen, a, PointF(mx, a.Y), PointF(mx, b.Y), b); }
    }
    // nodos
    SolidBrush fill(Color(225, 14, 16, 23)), txt(GC(K_TEXT)), txt2(GC(K_TEXT2)), dim(GC(K_DIM));
    StringFormat sfL;
    sfL.SetLineAlignment(StringAlignmentCenter);
    sfL.SetTrimming(StringTrimmingEllipsisCharacter);
    sfL.SetFormatFlags(StringFormatFlagsNoWrap);
    StringFormat sfR(sfL.GetFormatFlags());
    sfR.SetLineAlignment(StringAlignmentCenter);
    sfR.SetAlignment(StringAlignmentFar);
    sfR.SetTrimming(StringTrimmingEllipsisCharacter);
    for (int i : g_grVis) {
        if (i >= (int)g_map.size()) continue;
        const MapNode& n = g_map[i];
        COLORREF col = NodeColor(n);
        bool sel = i == g_mapSel, hov = i == g_grHover;
        float x = SX(n.x), y = SY(n.y);
        if (g_grRadial) {
            if (x < -200 || y < -40 || x > W + 200 || y > H + 40) continue;
            float r = (n.parent < 0 ? 10.f : n.kids.empty() ? 4.5f : 6.5f) * std::max(0.6f, std::min(1.6f, sc * 1.2f));
            if (sel || hov) { SolidBrush glow(GC(K_ACCENT, 90)); g.FillEllipse(&glow, x - r - 5, y - r - 5, 2 * r + 10, 2 * r + 10); }
            SolidBrush nb(GC(col, n.status != 0 || n.parent < 0 ? 255 : 150));
            g.FillEllipse(&nb, x - r, y - r, 2 * r, 2 * r);
            if (n.collapsed && !n.kids.empty()) { Pen pr(GC(K_YELLOW), 1.5f); g.DrawEllipse(&pr, x - r - 2, y - r - 2, 2 * r + 4, 2 * r + 4); }
            if (labels || n.depth <= 1 || (n.depth <= 2 && !n.kids.empty()) || sel || hov) {
                std::wstring lab = n.name + (n.collapsed && !n.kids.empty() ? Fmt(L"  +%d", (int)n.kids.size()) : L"");
                float a = (n.a0 + n.a1) / 2;
                bool left = cosf(a) < -0.01f && n.parent >= 0;
                Font& f = n.parent < 0 || n.depth == 0 ? fontB : font;
                if (n.parent < 0) {
                    StringFormat sfc;
                    sfc.SetAlignment(StringAlignmentCenter);
                    g.DrawString(lab.c_str(), -1, &f, RectF(x - 200, y + r + 2, 400, fpx * 1.8f), &sfc, &txt);
                }
                else if (left) g.DrawString(lab.c_str(), -1, &f, RectF(x - r - 4 - 220, y - fpx, 220, fpx * 2), &sfR, n.status > 0 ? &txt : &txt2);
                else g.DrawString(lab.c_str(), -1, &f, RectF(x + r + 4, y - fpx, 220, fpx * 2), &sfL, n.status > 0 ? &txt : &txt2);
            }
        } else {
            float w = PillW(n) * sc, h = kPillH * sc;
            if (x > W || x + w < 0 || y < -h || y > H + h) continue;
            if (!labels) { SolidBrush nb(GC(col)); g.FillRectangle(&nb, x, y - std::max(1.5f, h / 4), std::max(3.f, w), std::max(3.f, h / 2)); continue; }
            GraphicsPath path;
            float rr = h / 2;
            path.AddArc(x, y - h / 2, h, h, 90, 180);
            path.AddArc(x + w - h, y - h / 2, h, h, 270, 180);
            path.CloseFigure();
            g.FillPath(&fill, &path);
            Pen border(GC(sel ? K_ACCENT : col, sel || hov ? 255 : 170), sel ? 2.f : 1.f);
            g.DrawPath(&border, &path);
            SolidBrush dot(GC(col));
            g.FillEllipse(&dot, x + rr * 0.55f, y - rr * 0.35f, rr * 0.7f, rr * 0.7f);
            std::wstring lab = n.name;
            if (n.collapsed && !n.kids.empty()) lab += Fmt(L"  +%d", (int)n.kids.size());
            g.DrawString(lab.c_str(), -1, n.parent < 0 ? &fontB : &font, RectF(x + rr * 1.5f, y - h / 2, w - rr * 1.9f, h), &sfL, n.status > 0 || n.parent < 0 ? &txt : &txt2);
        }
    }
    // leyenda
    struct L { COLORREF c; const wchar_t* t; } leg[] = { { K_GREEN, L"2xx" }, { K_CYAN, L"3xx" }, { K_ORANGE, L"4xx" }, { K_RED, L"5xx/error" }, { K_MAGENTA, L"formulario" }, { K_DIM, L"sin visitar" }, { RGB(95, 120, 160), L"estático" } };
    float lx = (float)S(10), ly = (float)S(10);
    SolidBrush legBg(Color(170, 10, 12, 18));
    g.FillRectangle(&legBg, lx - S(6), ly - S(5), (REAL)S(560), (REAL)S(24));
    for (auto& e : leg) {
        SolidBrush b(GC(e.c));
        g.FillEllipse(&b, lx, ly + S(4), (REAL)S(8), (REAL)S(8));
        g.DrawString(e.t, -1, &small, PointF(lx + S(11), ly - S(1)), &txt2);
        RectF bb;
        g.MeasureString(e.t, -1, &small, PointF(0, 0), &bb);
        lx += S(11) + bb.Width + S(12);
    }
    std::wstring cnt = Fmt(L"%d nodos  \u00b7  rueda = zoom  \u00b7  arrastrar = mover  \u00b7  doble clic = plegar/desplegar", (int)g_map.size());
    g.DrawString(cnt.c_str(), -1, &small, PointF((REAL)S(10), (REAL)S(36)), &dim);
    // info del nodo bajo el ratón
    int hi = g_grHover >= 0 ? g_grHover : g_mapSel;
    if (hi >= 0 && hi < (int)g_map.size()) {
        const MapNode& n = g_map[hi];
        std::wstring s = n.url + L"   " + (n.status > 0 ? Fmt(L"[%d]", n.status) : n.status < 0 ? L"[error]" : L"[sin descargar]");
        if (!n.mime.empty()) s += L"  " + n.mime.substr(0, n.mime.find(L';'));
        if (!n.params.empty()) { s += L"   ?"; int k = 0; for (auto& p : n.params) { if (k++) s += L"&"; s += p; if (k > 12) break; } }
        if (!n.note.empty()) s += L"   \u2014 " + n.note;
        RectF box(0, (REAL)H - S(28), (REAL)W, (REAL)S(28));
        SolidBrush bb(Color(210, 10, 12, 18));
        g.FillRectangle(&bb, box);
        SolidBrush cb(GC(NodeColor(n)));
        StringFormat sf;
        sf.SetLineAlignment(StringAlignmentCenter);
        sf.SetTrimming(StringTrimmingEllipsisCharacter);
        sf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(s.c_str(), -1, &small, RectF((REAL)S(10), box.Y, (REAL)W - S(20), box.Height), &sf, &cb);
    }
}

static void GrSelect(int i, bool syncTree) {
    g_mapSel = i;
    if (syncTree && i >= 0) {
        HTREEITEM ti = nullptr;
        { std::lock_guard<std::recursive_mutex> lk(g_mapMx); if (i < (int)g_map.size()) ti = g_map[i].ti; }
        if (ti) { TreeView_SelectItem(g_hMapTree, ti); TreeView_EnsureVisible(g_hMapTree, ti); }
    }
    MapShowDetail();
    InvalidateRect(g_hGraph, nullptr, FALSE);
}
static void GrToggle(int i) {
    if (i < 0) return;
    { std::lock_guard<std::recursive_mutex> lk(g_mapMx); if (i >= (int)g_map.size() || g_map[i].kids.empty()) return; g_map[i].collapsed = !g_map[i].collapsed; }
    g_grUserToggled.insert(i);
    GrLayout(true);
}
static void GrSetAll(bool collapse) {
    {
        std::lock_guard<std::recursive_mutex> lk(g_mapMx);
        for (int i = 0; i < (int)g_map.size(); ++i) if (!g_map[i].kids.empty() && g_map[i].parent >= 0) { g_map[i].collapsed = collapse && g_map[i].depth >= 1; g_grUserToggled.insert(i); }
    }
    g_grUserMoved = false;
    GrLayout(true);
}
static void MapNodeMenu(int i, POINT pt) {
    if (i < 0) return;
    std::wstring url;
    bool hasKids = false, col = false;
    { std::lock_guard<std::recursive_mutex> lk(g_mapMx); if (i >= (int)g_map.size()) return; url = g_map[i].url; hasKids = !g_map[i].kids.empty(); col = g_map[i].collapsed; }
    GrSelect(i, true);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_MAP_TOREP, L"Enviar al Repetidor\tCtrl+R");
    AppendMenuW(m, MF_STRING, IDM_MAP_SPIDER, L"Spider desde aquí");
    AppendMenuW(m, MF_STRING, IDM_MAP_URL, L"Copiar URL");
    AppendMenuW(m, MF_STRING, IDM_MAP_OPEN, L"Abrir en el navegador");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (hasKids ? 0 : MF_GRAYED), IDM_MAP_TOGGLE, col ? L"Desplegar esta rama" : L"Plegar esta rama");
    AppendMenuW(m, MF_STRING, IDM_MAP_EXPANDALL, L"Desplegar todo");
    AppendMenuW(m, MF_STRING, IDM_MAP_COLLAPSEALL, L"Plegar todo (solo primer nivel)");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_MAP_TOREP: MapSendSelected(); break;
    case IDM_MAP_SPIDER: StartSpiderAt(url); break;
    case IDM_MAP_URL: CopyToClipboard(url); g_msg = L"URL copiada"; break;
    case IDM_MAP_OPEN: ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case IDM_MAP_TOGGLE: GrToggle(i); break;
    case IDM_MAP_EXPANDALL: GrSetAll(false); break;
    case IDM_MAP_COLLAPSEALL: GrSetAll(true); break;
    }
    UpdateStatus();
}

static LRESULT CALLBACK GraphProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            GrPaint(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE: if (!g_grUserMoved) GrFit(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &p);
        float f = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.18f : 1 / 1.18f;
        float ns = std::max(0.02f, std::min(6.f, g_grScale * f));
        f = ns / g_grScale;
        g_grOffX = p.x - (p.x - g_grOffX) * f;
        g_grOffY = p.y - (p.y - g_grOffY) * f;
        g_grScale = ns;
        g_grUserMoved = true;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int i = GrHit(x, y);
        if (i >= 0) GrSelect(i, true);
        g_grDrag = true;
        g_grDragPt = { x, y };
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: g_grDrag = false; ReleaseCapture(); return 0;
    case WM_LBUTTONDBLCLK: GrToggle(GrHit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))); return 0;
    case WM_RBUTTONUP: {
        int i = GrHit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(h, &p);
        MapNodeMenu(i, p);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (g_grDrag && (wp & MK_LBUTTON)) {
            g_grOffX += (float)(x - g_grDragPt.x);
            g_grOffY += (float)(y - g_grDragPt.y);
            if (abs(x - g_grDragPt.x) + abs(y - g_grDragPt.y) > 0) g_grUserMoved = true;
            g_grDragPt = { x, y };
            InvalidateRect(h, nullptr, FALSE);
        } else {
            int i = GrHit(x, y);
            if (i != g_grHover) { g_grHover = i; InvalidateRect(h, nullptr, FALSE); }
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE: if (g_grHover >= 0) { g_grHover = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(nullptr, g_grHover >= 0 ? IDC_HAND : IDC_SIZEALL)); return TRUE; } break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  MAPA: spider
// ---------------------------------------------------------------------
static void SpUpdateProgress() {
    std::wstring s;
    int nodes;
    { std::lock_guard<std::recursive_mutex> lk(g_mapMx); nodes = (int)g_map.size(); }
    if (g_sp.running) {
        double secs = (NowMs() - g_sp.t0) / 1000;
        s = Fmt(L"\u25CF Spider en marcha:  %d descargadas  \u00b7  %d en cola  \u00b7  %d errores  \u00b7  %.1f pág/s  \u00b7  %d nodos en el mapa  \u00b7  %d enlaces externos (no se siguen)",
                (int)g_sp.done, std::max(0, (int)g_sp.queued), (int)g_sp.errors, secs > 0 ? g_sp.done / secs : 0.0, nodes, (int)g_sp.external);
    } else if (g_sp.t1 > 0) {
        s = Fmt(L"\u2714 Spider terminado en %.1f s:  %d descargadas  \u00b7  %d errores  \u00b7  %d nodos en el mapa  \u00b7  %d enlaces externos",
                (g_sp.t1 - g_sp.t0) / 1000, (int)g_sp.done, (int)g_sp.errors, nodes, (int)g_sp.external);
        if (g_spCancel) s += L"  (parado a mano)";
    } else s = Fmt(L"Escribe la URL y pulsa «Spider». Solo hace peticiones GET y nunca envía formularios.  \u00b7  %d nodos en el mapa", nodes);
    SetWindowTextW(g_hSpProg, s.c_str());
    EnableWindow(g_hSpGo, !g_sp.running);
    EnableWindow(g_hSpStop, g_sp.running);
    EnableWindow(g_hSpClear, !g_sp.running);
}
static void SpStart() {
    SpiderOpts o;
    std::wstring url = TrimSpaces(GetText(g_hSpUrl));
    if (!url.empty() && !StartsWithI(url, L"http")) url = L"https://" + url;
    o.start = url;
    o.maxDepth = std::max(1, std::min(50, _wtoi(GetText(g_hSpDepth).c_str())));
    o.maxPages = std::max(1, std::min(100000, _wtoi(GetText(g_hSpMax).c_str())));
    o.threads = std::max(1, std::min(12, _wtoi(GetText(g_hSpThr).c_str())));
    o.delayMs = std::max(0, std::min(60000, _wtoi(GetText(g_hSpDelay).c_str())));
    o.subdomains = Checked(g_hSpSubs);
    o.robots = Checked(g_hSpRobots);
    o.jsPaths = Checked(g_hSpJs);
    std::wstring ck = TrimSpaces(GetText(g_hSpCookie));
    if (StartsWithI(ck, L"cookie:")) ck = TrimSpaces(ck.substr(7));
    o.cookie = WToUtf8(ck);
    std::wstring err;
    if (!SpiderStart(o, err)) { MessageBoxW(g_hWnd, err.c_str(), L"Spider", MB_ICONWARNING); return; }
    SetWindowTextW(g_hSpUrl, url.c_str());
    RegSet(L"SpProf", o.maxDepth); RegSet(L"SpPag", o.maxPages); RegSet(L"SpHilos", o.threads); RegSet(L"SpPausa", o.delayMs);
    RegSet(L"SpSub", o.subdomains); RegSet(L"SpRobots", o.robots); RegSet(L"SpJs", o.jsPaths);
    g_grUserMoved = false;
    g_spWasRunning = true;
    g_msg = L"Spider lanzado: el mapa se dibuja mientras descubre páginas";
    SpUpdateProgress();
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Creación, distribución y mensajes
// ---------------------------------------------------------------------
static void PanelsCreate() {
    // ---- Proxy (modo 1)
    g_hPxRun = PMake(1, L"BUTTON", L"", BS_PUSHBUTTON, IDC_PXRUN);
    g_hPxLblPort = PMake(1, L"STATIC", L"Puerto:", SS_RIGHT, IDC_PXLBLPORT);
    g_hPxPort = PMake(1, L"EDIT", std::to_wstring(RegGet(L"PuertoProxy", 8080)).c_str(), ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, IDC_PXPORT, WS_EX_CLIENTEDGE);
    g_hPxMitm = PMake(1, L"BUTTON", L"Descifrar HTTPS", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PXMITM);
    g_hPxInter = PMake(1, L"BUTTON", L"Interceptar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PXINTER);
    g_hPxBrowser = PMake(1, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_PXBROWSER);
    g_hPxOpen = PMake(1, L"BUTTON", L"\U0001F310  Abrir navegador", BS_PUSHBUTTON, IDC_PXOPEN);
    g_hPxCA = PMake(1, L"BUTTON", L"Certificado CA  \u25BE", BS_PUSHBUTTON, IDC_PXCA);
    g_hPxInfo = PMake(1, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, IDC_PXINFO);
    g_hIcLbl = PMake(1, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, IDC_ICLBL);
    g_hIcEdit = PMake(1, L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP, IDC_ICEDIT, WS_EX_CLIENTEDGE);
    SendMessageW(g_hIcEdit, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    SendMessageW(g_hIcEdit, EM_SETLIMITTEXT, 32 << 20, 0);
    g_hIcFwd = PMake(1, L"BUTTON", L"\u25B6  Reenviar", BS_PUSHBUTTON, IDC_ICFWD);
    g_hIcDrop = PMake(1, L"BUTTON", L"\u2715  Descartar", BS_PUSHBUTTON, IDC_ICDROP);
    g_hIcAll = PMake(1, L"BUTTON", L"Soltar todo y apagar", BS_PUSHBUTTON, IDC_ICALL);
    g_hPxFilter = PMake(1, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_PXFILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hPxFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"filtrar: host, ruta, método, estado, tipo...");
    g_hPxHide = PMake(1, L"BUTTON", L"Ocultar imágenes, CSS, JS y túneles", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PXHIDE);
    g_hPxSpider = PMake(1, L"BUTTON", L"Spider desde aquí", BS_PUSHBUTTON, IDC_PXSPIDER);
    g_hPxToRep = PMake(1, L"BUTTON", L"Enviar al Repetidor  (Ctrl+R)", BS_PUSHBUTTON, IDC_PXTOREP);
    g_hPxClear = PMake(1, L"BUTTON", L"Limpiar", BS_PUSHBUTTON, IDC_PXCLEAR);
    g_hPxList = PMake(1, WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, IDC_PXLIST, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(g_hPxList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    const wchar_t* cols[] = { L"#", L"Hora", L"Método", L"Host", L"Ruta", L"Estado", L"Tamaño", L"Tipo", L"ms", L"Nota" };
    int cw[] = { 50, 70, 70, 230, 380, 60, 75, 150, 55, 260 };
    for (int i = 0; i < 10; ++i) {
        LVCOLUMNW c = {};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.fmt = (i == 0 || i == 5 || i == 6 || i == 8) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        c.cx = S(cw[i]);
        c.pszText = (LPWSTR)cols[i];
        ListView_InsertColumn(g_hPxList, i, &c);
    }
    SetListLogo(g_hPxList, K_PANEL, 0, 0);
    g_hPxReq = PMake(1, L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY | WS_VSCROLL | WS_HSCROLL, IDC_PXREQ, WS_EX_CLIENTEDGE);
    SendMessageW(g_hPxReq, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    SendMessageW(g_hPxReq, EM_SETLIMITTEXT, 32 << 20, 0);
    g_hPxResp = PRich(1, IDC_PXRESP);
    Check(g_hPxMitm, RegGet(L"Descifrar", 1) != 0);
    g_mitm = Checked(g_hPxMitm);
    Check(g_hPxHide, RegGet(L"OcultarEstaticos", 1) != 0);
    g_browsers = DetectBrowsers();
    for (auto& b : g_browsers) SendMessageW(g_hPxBrowser, CB_ADDSTRING, 0, (LPARAM)b.name.c_str());
    if (g_browsers.empty()) SendMessageW(g_hPxBrowser, CB_ADDSTRING, 0, (LPARAM)L"(no encontré navegadores)");
    int bsel = (int)RegGet(L"Navegador", 0);
    SendMessageW(g_hPxBrowser, CB_SETCURSEL, bsel < (int)g_browsers.size() ? bsel : 0, 0);

    // ---- Mapa (modo 2)
    g_hSpLbl = PMake(2, L"STATIC", L"URL:", SS_RIGHT, IDC_SPLBL);
    g_hSpUrl = PMake(2, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_SPURL, WS_EX_CLIENTEDGE);
    SendMessageW(g_hSpUrl, EM_SETCUEBANNER, TRUE, (LPARAM)L"https://sitio-de-pruebas.com/   (solo webs tuyas o con permiso)");
    g_hSpGo = PMake(2, L"BUTTON", L"\u25B6  Spider", BS_PUSHBUTTON, IDC_SPGO);
    g_hSpStop = PMake(2, L"BUTTON", L"\u25A0  Parar", BS_PUSHBUTTON, IDC_SPSTOP);
    g_hSpLblD = PMake(2, L"STATIC", L"Profundidad", SS_RIGHT, IDC_SPLBLD);
    g_hSpDepth = PMake(2, L"EDIT", std::to_wstring(RegGet(L"SpProf", 5)).c_str(), ES_NUMBER | WS_TABSTOP, IDC_SPDEPTH, WS_EX_CLIENTEDGE);
    g_hSpLblP = PMake(2, L"STATIC", L"Páginas", SS_RIGHT, IDC_SPLBLP);
    g_hSpMax = PMake(2, L"EDIT", std::to_wstring(RegGet(L"SpPag", 300)).c_str(), ES_NUMBER | WS_TABSTOP, IDC_SPMAX, WS_EX_CLIENTEDGE);
    g_hSpLblT = PMake(2, L"STATIC", L"Hilos", SS_RIGHT, IDC_SPLBLT);
    g_hSpThr = PMake(2, L"EDIT", std::to_wstring(RegGet(L"SpHilos", 4)).c_str(), ES_NUMBER | WS_TABSTOP, IDC_SPTHR, WS_EX_CLIENTEDGE);
    g_hSpLblW = PMake(2, L"STATIC", L"Pausa ms", SS_RIGHT, IDC_SPLBLW);
    g_hSpDelay = PMake(2, L"EDIT", std::to_wstring(RegGet(L"SpPausa", 0)).c_str(), ES_NUMBER | WS_TABSTOP, IDC_SPDELAY, WS_EX_CLIENTEDGE);
    g_hSpSubs = PMake(2, L"BUTTON", L"Incluir subdominios", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SPSUBS);
    g_hSpRobots = PMake(2, L"BUTTON", L"Respetar robots.txt", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SPROBOTS);
    g_hSpJs = PMake(2, L"BUTTON", L"Buscar rutas en JavaScript", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SPJS);
    Check(g_hSpSubs, RegGet(L"SpSub", 0) != 0);
    Check(g_hSpRobots, RegGet(L"SpRobots", 1) != 0);
    Check(g_hSpJs, RegGet(L"SpJs", 1) != 0);
    g_hSpCookie = PMake(2, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_SPCOOKIE, WS_EX_CLIENTEDGE);
    SendMessageW(g_hSpCookie, EM_SETCUEBANNER, TRUE, (LPARAM)L"Cookie (opcional, para zonas con sesión iniciada)");
    g_hSpClear = PMake(2, L"BUTTON", L"Limpiar mapa", BS_PUSHBUTTON, IDC_SPCLEAR);
    g_hSpExport = PMake(2, L"BUTTON", L"Exportar...", BS_PUSHBUTTON, IDC_SPEXPORT);
    g_hSpProg = PMake(2, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, IDC_SPPROG);
    g_hMapTree = PMake(2, WC_TREEVIEWW, L"", TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS | WS_TABSTOP, IDC_MAPTREE, WS_EX_CLIENTEDGE);
    TreeView_SetBkColor(g_hMapTree, K_PANEL);
    TreeView_SetTextColor(g_hMapTree, K_TEXT);
    TreeView_SetLineColor(g_hMapTree, K_BORDER);
    if (g_kBuild >= 17763) SetWindowTheme(g_hMapTree, L"DarkMode_Explorer", nullptr);
    TreeView_SetExtendedStyle(g_hMapTree, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    g_hMapTabs = PMake(2, WC_TABCONTROLW, L"", 0, IDC_MAPTABS);
    AddTabItem(g_hMapTabs, 0, L"  Estructura (dibujo)  ");
    AddTabItem(g_hMapTabs, 1, L"  Detalle  ");
    g_hGrRadial = PMake(2, L"BUTTON", L"Radial", BS_PUSHBUTTON, IDC_GRRADIAL);
    g_hGrTree = PMake(2, L"BUTTON", L"Árbol", BS_PUSHBUTTON, IDC_GRTREE);
    g_hGrFit = PMake(2, L"BUTTON", L"Ajustar", BS_PUSHBUTTON, IDC_GRFIT);
    g_hMapToRep = PMake(2, L"BUTTON", L"Enviar al Repetidor", BS_PUSHBUTTON, IDC_MAPTOREP);
    g_hGraph = CreateWindowExW(0, L"RPGraph", L"", WS_CHILD, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_GRAPH, g_hInst, nullptr);
    g_grp[2].push_back(g_hGraph);
    g_hMapInfo = PRich(2, IDC_MAPINFO);
    SendMessageW(g_hMapInfo, EM_SETTARGETDEVICE, 0, 0);
    g_hMapReq = PMake(2, L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY | WS_VSCROLL | WS_HSCROLL, IDC_MAPREQ, WS_EX_CLIENTEDGE);
    SendMessageW(g_hMapReq, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    g_hMapResp = PRich(2, IDC_MAPRESP);
    g_grRadial = RegGet(L"Radial", 1) != 0;
}

static bool PanelVisible(HWND h) {
    if (g_mode == 1 && (h == g_hIcLbl || h == g_hIcEdit || h == g_hIcFwd || h == g_hIcDrop || h == g_hIcAll)) return g_intercept;
    if (g_mode == 2) {
        if (h == g_hGraph || h == g_hGrRadial || h == g_hGrTree || h == g_hGrFit) return g_mapTab == 0;
        if (h == g_hMapInfo || h == g_hMapReq || h == g_hMapResp) return g_mapTab == 1;
    }
    return true;
}
static void PanelsShow(int m) {
    for (int k = 1; k <= 2; ++k)
        for (HWND h : g_grp[k]) ShowWindow(h, (k == m && PanelVisible(h)) ? SW_SHOW : SW_HIDE);
    if (m == 1) { PxUpdateInfo(); IcUpdate(); SetFocus(g_hPxList); }
    if (m == 2) { MapTreeSync(); GrLayout(); SpUpdateProgress(); }
}

static void PanelsLayout(int W, int top, int bottom) {
    int pad = S(10), bh = S(30), gap = S(6);
    // ---- Proxy
    int y = top, x = pad;
    auto put = [&](HWND h, int w, int hh = 0, int dy = 0) { MoveWindow(h, x, y + dy, w, hh ? hh : bh, TRUE); x += w + gap; };
    put(g_hPxRun, S(150));
    put(g_hPxLblPort, S(50), S(22), S(6));
    put(g_hPxPort, S(64));
    put(g_hPxMitm, S(140), S(26), S(2));
    put(g_hPxInter, S(110), S(26), S(2));
    int rx = W - pad - S(150);
    MoveWindow(g_hPxCA, rx, y, S(150), bh, TRUE);
    rx -= gap + S(160);
    MoveWindow(g_hPxOpen, rx, y, S(160), bh, TRUE);
    rx -= gap + S(160);
    MoveWindow(g_hPxBrowser, rx, y + S(3), S(160), S(300), TRUE);
    y += bh + S(6);
    MoveWindow(g_hPxInfo, pad, y, W - 2 * pad, S(20), TRUE);
    y += S(26);
    if (g_intercept) {
        int ih = std::max(S(140), (bottom - y) * 36 / 100);
        int bx = W - pad - S(170);
        MoveWindow(g_hIcAll, bx, y, S(170), bh, TRUE);
        bx -= gap + S(120);
        MoveWindow(g_hIcDrop, bx, y, S(120), bh, TRUE);
        bx -= gap + S(120);
        MoveWindow(g_hIcFwd, bx, y, S(120), bh, TRUE);
        MoveWindow(g_hIcLbl, pad, y + S(6), bx - pad - gap, S(20), TRUE);
        MoveWindow(g_hIcEdit, pad, y + bh + S(4), W - 2 * pad, ih - bh - S(4), TRUE);
        y += ih + gap;
    }
    MoveWindow(g_hPxFilter, pad, y, S(330), S(28), TRUE);
    MoveWindow(g_hPxHide, pad + S(340), y + S(1), S(270), S(26), TRUE);
    int fx = W - pad - S(90);
    MoveWindow(g_hPxClear, fx, y - S(1), S(90), bh, TRUE);
    fx -= gap + S(210);
    MoveWindow(g_hPxToRep, fx, y - S(1), S(210), bh, TRUE);
    fx -= gap + S(150);
    MoveWindow(g_hPxSpider, fx, y - S(1), S(150), bh, TRUE);
    y += bh + S(4);
    int listH = std::max(S(120), (bottom - y) * 48 / 100);
    MoveWindow(g_hPxList, pad, y, W - 2 * pad, listH, TRUE);
    y += listH + gap;
    int lw = (W - 2 * pad - gap) * 40 / 100;
    MoveWindow(g_hPxReq, pad, y, lw, bottom - y, TRUE);
    MoveWindow(g_hPxResp, pad + lw + gap, y, W - 2 * pad - lw - gap, bottom - y, TRUE);

    // ---- Mapa
    y = top;
    x = pad;
    put(g_hSpLbl, S(34), S(22), S(6));
    int fixedRight = S(110) + S(90) + S(84) + S(44) + S(60) + S(64) + S(44) + S(44) + S(64) + S(64) + 10 * gap;
    put(g_hSpUrl, std::max(S(220), W - pad - x - fixedRight), S(30));
    put(g_hSpGo, S(110));
    put(g_hSpStop, S(90));
    put(g_hSpLblD, S(84), S(22), S(6));
    put(g_hSpDepth, S(44), S(30));
    put(g_hSpLblP, S(60), S(22), S(6));
    put(g_hSpMax, S(64), S(30));
    put(g_hSpLblT, S(44), S(22), S(6));
    put(g_hSpThr, S(44), S(30));
    put(g_hSpLblW, S(64), S(22), S(6));
    put(g_hSpDelay, S(64), S(30));
    y += bh + S(6);
    x = pad;
    put(g_hSpSubs, S(170), S(26), S(2));
    put(g_hSpRobots, S(170), S(26), S(2));
    put(g_hSpJs, S(210), S(26), S(2));
    int ex = W - pad - S(110);
    MoveWindow(g_hSpExport, ex, y, S(110), bh, TRUE);
    ex -= gap + S(120);
    MoveWindow(g_hSpClear, ex, y, S(120), bh, TRUE);
    MoveWindow(g_hSpCookie, x, y, std::max(S(120), ex - gap - x), S(30), TRUE);
    y += bh + S(6);
    MoveWindow(g_hSpProg, pad, y, W - 2 * pad, S(20), TRUE);
    y += S(26);
    int tw = (W - 2 * pad - gap) * 26 / 100, gx = pad + tw + gap, gw = W - pad - gx;
    MoveWindow(g_hMapTree, pad, y, tw, bottom - y, TRUE);
    int bx = gx + gw;
    bx -= S(170); MoveWindow(g_hMapToRep, bx, y, S(170), bh, TRUE);
    bx -= gap + S(80); MoveWindow(g_hGrFit, bx, y, S(80), bh, TRUE);
    bx -= gap + S(70); MoveWindow(g_hGrTree, bx, y, S(70), bh, TRUE);
    bx -= gap + S(70); MoveWindow(g_hGrRadial, bx, y, S(70), bh, TRUE);
    MoveWindow(g_hMapTabs, gx, y, bx - gap - gx, S(30), TRUE);
    int cy = y + S(34);
    MoveWindow(g_hGraph, gx, cy, gw, bottom - cy, TRUE);
    int ih = S(110);
    MoveWindow(g_hMapInfo, gx, cy, gw, ih, TRUE);
    int dy = cy + ih + gap, half = (gw - gap) * 42 / 100;
    MoveWindow(g_hMapReq, gx, dy, half, bottom - dy, TRUE);
    MoveWindow(g_hMapResp, gx + half + gap, dy, gw - half - gap, bottom - dy, TRUE);
}

static void PanelsTimer() {
    if (g_mode == 1 || g_pxRebuild) PxRefresh();
    if (g_mode == 2) {
        MapTreeSync();
        static ULONGLONG lastLayout = 0;
        if (GetTickCount64() - lastLayout > 400) { GrLayout(); lastLayout = GetTickCount64(); }
        SpUpdateProgress();
        if (g_spWasRunning && !g_sp.running) { g_spWasRunning = false; g_msg = L"Spider terminado"; UpdateStatus(); MessageBeep(MB_OK); }
    }
}

static bool PanelsCommand(int id, int code) {
    switch (id) {
    case IDC_PXRUN: PxToggle(); return true;
    case IDC_PXMITM: g_mitm = Checked(g_hPxMitm); RegSet(L"Descifrar", g_mitm); PxUpdateInfo(); return true;
    case IDC_PXINTER: SetIntercept(Checked(g_hPxInter)); return true;
    case IDC_PXOPEN: PxOpenBrowser(); return true;
    case IDC_PXCA: PxCaMenu(); return true;
    case IDC_ICFWD: IcDecide(1); return true;
    case IDC_ICDROP: IcDecide(2); return true;
    case IDC_ICALL: SetIntercept(false); return true;
    case IDC_PXFILTER: if (code == EN_CHANGE) { g_pxRebuild = true; PxRefresh(); } return true;
    case IDC_PXHIDE: RegSet(L"OcultarEstaticos", Checked(g_hPxHide)); g_pxRebuild = true; PxRefresh(); return true;
    case IDC_PXCLEAR: {
        { std::lock_guard<std::mutex> lk(g_histMx); g_hist.clear(); }
        g_pxView.clear();
        g_pxSel = nullptr;
        ListView_SetItemCountEx(g_hPxList, 0, 0);
        PxShowSelected();
        return true;
    }
    case IDC_PXTOREP: if (g_pxSel && !g_pxSel->tunnel) SendToRepeater(g_pxSel->req, g_pxSel->host, g_pxSel->port, g_pxSel->https); return true;
    case IDC_PXSPIDER: if (g_pxSel) StartSpiderAt(g_pxSel->Url()); else { TabCtrl_SetCurSel(g_hModeTabs, 2); ShowMode(2); } return true;
    case IDC_SPGO: SpStart(); return true;
    case IDC_SPSTOP: SpiderStop(); g_msg = L"Parando el spider..."; UpdateStatus(); return true;
    case IDC_SPCLEAR:
        if (!g_sp.running) { MapClear(); g_grUserToggled.clear(); g_mapSel = -1; g_grUserMoved = false; MapTreeSync(); GrLayout(true); MapShowDetail(); }
        return true;
    case IDC_SPEXPORT: {
        wchar_t file[MAX_PATH] = L"mapa-del-sitio.txt";
        OPENFILENAMEW of = { sizeof(of) };
        of.hwndOwner = g_hWnd;
        of.lpstrFilter = L"Texto (*.txt)\0*.txt\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.lpstrDefExt = L"txt";
        of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
        if (GetSaveFileNameW(&of)) { int n = 0; SaveTextFile(file, MapExportText(n)); g_msg = Fmt(L"Mapa exportado: %d nodos", n); UpdateStatus(); }
        return true;
    }
    case IDC_GRRADIAL: case IDC_GRTREE:
        g_grRadial = id == IDC_GRRADIAL;
        RegSet(L"Radial", g_grRadial);
        g_grUserMoved = false;
        GrLayout(true);
        return true;
    case IDC_GRFIT: g_grUserMoved = false; GrFit(); InvalidateRect(g_hGraph, nullptr, FALSE); return true;
    case IDC_MAPTOREP: MapSendSelected(); return true;
    }
    return false;
}

static bool PanelsNotify(NMHDR* nh, LRESULT& res) {
    if (nh->hwndFrom == g_hPxList) {
        switch (nh->code) {
        case LVN_GETDISPINFOW: PxListDisp((NMLVDISPINFOW*)nh); return true;
        case NM_CUSTOMDRAW: res = PxListDraw((NMLVCUSTOMDRAW*)nh); return true;
        case LVN_ITEMCHANGED: {
            auto* lv = (NMLISTVIEW*)nh;
            if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && lv->iItem >= 0 && lv->iItem < (int)g_pxView.size()) {
                if (g_pxSel != g_pxView[lv->iItem]) { g_pxSel = g_pxView[lv->iItem]; PxShowSelected(); }
            }
            return true;
        }
        case NM_DBLCLK: PanelsCommand(IDC_PXTOREP, 0); return true;
        case NM_RCLICK: { POINT pt; GetCursorPos(&pt); PxContextMenu(pt); return true; }
        }
    }
    if (nh->hwndFrom == g_hMapTree) {
        switch (nh->code) {
        case NM_CUSTOMDRAW: res = MapTreeDraw((NMTVCUSTOMDRAW*)nh); return true;
        case TVN_SELCHANGEDW: {
            auto* tv = (NMTREEVIEWW*)nh;
            if (tv->itemNew.hItem) GrSelect((int)tv->itemNew.lParam, false);
            return true;
        }
        case NM_RCLICK: {
            POINT pt, cp;
            GetCursorPos(&pt);
            cp = pt;
            ScreenToClient(g_hMapTree, &cp);
            TVHITTESTINFO ht = { cp };
            HTREEITEM it = TreeView_HitTest(g_hMapTree, &ht);
            if (it) {
                TreeView_SelectItem(g_hMapTree, it);
                TVITEMW ti = {};
                ti.mask = TVIF_PARAM;
                ti.hItem = it;
                TreeView_GetItem(g_hMapTree, &ti);
                MapNodeMenu((int)ti.lParam, pt);
            }
            res = 1;
            return true;
        }
        case NM_DBLCLK: if (g_mapSel >= 0) { g_mapTab = 1; TabCtrl_SetCurSel(g_hMapTabs, 1); PanelsShow(2); } return true;
        }
    }
    if (nh->hwndFrom == g_hMapTabs && nh->code == TCN_SELCHANGE) { g_mapTab = TabCtrl_GetCurSel(g_hMapTabs); PanelsShow(2); return true; }
    return false;
}

static bool PanelsKey(MSG& m) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    if (g_mode == 1) {
        if (ctrl && m.wParam == 'R') { PanelsCommand(IDC_PXTOREP, 0); return true; }
        if (ctrl && m.wParam == 'F') { SetFocus(g_hPxFilter); SendMessageW(g_hPxFilter, EM_SETSEL, 0, -1); return true; }
        if (g_intercept && g_icShown && ctrl && m.wParam == VK_RETURN) { IcDecide(1); return true; }
    }
    if (g_mode == 2) {
        if (ctrl && m.wParam == 'R') { MapSendSelected(); return true; }
        if (m.wParam == VK_RETURN && m.hwnd == g_hSpUrl) { if (!g_sp.running) SpStart(); return true; }
    }
    return false;
}

static void PanelsStartup() {
    Gdiplus::GdiplusStartupInput si;
    Gdiplus::GdiplusStartup(&g_gdipTok, &si, nullptr);
    WNDCLASSEXW c = {};
    c.cbSize = sizeof(c);
    c.style = CS_DBLCLKS;
    c.hInstance = g_hInst;
    c.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c.lpfnWndProc = GraphProc;
    c.lpszClassName = L"RPGraph";
    RegisterClassExW(&c);
    CaInit();
}
static void PanelsAfterCreate() {
    // El proxy arranca solo (como en Burp). Si el puerto está ocupado, se avisa en la pestaña.
    std::wstring err;
    int port = _wtoi(GetText(g_hPxPort).c_str());
    if (!ProxyStart(port > 0 ? port : 8080, err)) SetWindowTextW(g_hPxInfo, err.c_str());
    PxUpdateInfo();
    PxShowSelected();
    MapShowDetail();
}
static void PanelsShutdown() {
    SpiderStop();
    g_intercept = false;
    ProxyStop();
    if (g_sp.sup.joinable()) { for (int i = 0; i < 40 && g_sp.running; ++i) Sleep(50); if (!g_sp.running) g_sp.sup.join(); else g_sp.sup.detach(); }
}
