// =====================================================================
//  Sniffer - Captura y análisis de tráfico (un Wireshark ligero)
//  Sin drivers: sockets raw de Windows. Dice qué programa genera cada
//  paquete, decodifica DNS/TLS/HTTP/QUIC/DHCP..., sigue conversaciones
//  y guarda/abre .pcap (compatibles con Wireshark).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "tabla.h"
#include "captura.h"
#include <windowsx.h>

enum {
    IDC_IFACE = 100, IDC_START, IDC_CLEAR, IDC_OPEN, IDC_SAVE, IDC_HELPBTN, IDC_FILTER, IDC_AUTOSCROLL,
    IDC_DASH, IDC_TAB, IDC_LIST, IDC_CONVLIST, IDC_DNSLIST, IDC_DETAIL, IDC_HEX, IDC_STATUS
};
enum {
    IDM_FOLLOW = 300, IDM_F_CONV, IDM_F_PROC, IDM_F_IP, IDM_F_PROTO, IDM_F_HOST, IDM_F_CLEAR,
    IDM_COPYROW, IDM_COPYHEX, IDM_COPYDETAIL, IDM_COPYIP, IDM_COPYDOMAIN, IDM_OPENPROC, IDM_VIEWPKTS
};
enum { TIMER_DRAIN = 1, TIMER_UI, TIMER_FILTER };
enum { PC_NO, PC_TIME, PC_PROC, PC_SRC, PC_DST, PC_PROTO, PC_LEN, PC_INFO, PC_COUNT };

static HWND g_hIface, g_hStart, g_hClear, g_hOpen, g_hSave, g_hHelp, g_hFilter, g_hAuto;
static HWND g_hDash, g_hTab, g_hList, g_hDetail, g_hHex, g_hStatus;
static HFONT g_hFontBig, g_hFontMono;
static int g_tab = 0;

static const size_t kMaxPackets = 300000, kDropPackets = 60000;
static std::vector<Packet*> g_packets, g_view;   // todos / los que pasan el filtro
static Packet* g_selPkt = nullptr;
static std::wstring g_msg, g_filterErr, g_fileName, g_filterText;
static int g_nSocks = 0;
static std::deque<double> g_histIn(60, 0.0), g_histOut(60, 0.0);
static uint64_t g_lastIn = 0, g_lastOut = 0, g_lastPk = 0;
static double g_pps = 0, g_rateIn = 0, g_rateOut = 0;

// Filtro de visualización (ver ParseFilter)
enum { FK_TEXT, FK_PROTO, FK_AP, FK_VER, FK_DIR, FK_FLAG, FK_IP, FK_PORT, FK_PROC, FK_HOST, FK_LEN };
struct FAlt { int kind = FK_TEXT; std::wstring s; uint32_t num = 0, num2 = 0; int cmp = 0; };
struct FTerm { bool neg = false; std::vector<FAlt> alts; };
static std::vector<FTerm> g_filter;

static std::wstring NumShortOf(uint64_t n) {
    if (n < 100000) return std::to_wstring(n);
    if (n < 1000000) return Fmt(L"%.0f mil", n / 1000.0);
    return Fmt(L"%.2f M", n / 1000000.0);
}

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static std::wstring Num(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, L".");
    return s;
}
static std::wstring TimeText(uint64_t ft, bool ms = true) {
    FILETIME f = { (DWORD)ft, (DWORD)(ft >> 32) }, lf;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&f, &lf);
    FileTimeToSystemTime(&lf, &st);
    return ms ? Fmt(L"%02d:%02d:%02d.%03d", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds) : Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

static std::wstring ProtoText(const Packet& p) {
    if (p.ap == AP_ICMP && p.proto == 58) return L"ICMPv6";
    if (p.ap == AP_OTHER) return p.frag ? L"IP frag" : ProtoName(p.proto);
    return kApName[p.ap];
}
static COLORREF ApColor(int ap) {
    switch (ap) {
    case AP_DNS: case AP_MDNS: case AP_LLMNR: case AP_NBNS: return K_CYAN;
    case AP_TLS: return K_GREEN;
    case AP_HTTP: return K_YELLOW;
    case AP_QUIC: return K_BLUE;
    case AP_ICMP: return K_MAGENTA;
    case AP_DHCP: case AP_SSDP: case AP_NTP: case AP_IGMP: return K_ORANGE;
    }
    return K_TEXT2;
}
static COLORREF PacketColor(const Packet& p) {
    if (p.proto == 6 && (p.tcpFlags & TF_RST)) return K_RED;
    COLORREF c = ApColor(p.ap);
    if (c == K_TEXT2 && p.proto == 6 && (p.tcpFlags & (TF_SYN | TF_FIN))) return K_TEXT;
    return c;
}
static const uint8_t* RemoteAddr(const Packet& p) { return p.dir == DIR_OUT ? p.dst : p.src; }
static std::wstring RemoteNameLocked(const Packet& p) {
    auto it = g_ipName.find(AddrKey(p.ipver, RemoteAddr(p)));
    return it == g_ipName.end() ? L"" : it->second;
}

// ---------------------------------------------------------------------
//  Dibujo (igual que en las otras herramientas)
// ---------------------------------------------------------------------
static void FillAlpha(HDC dc, const RECT& r, COLORREF c, BYTE a) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 1;
    bi.bmiHeader.biHeight = 1;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!b) return;
    *(DWORD*)bits = ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, b);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, a, 0 };
    AlphaBlend(dc, r.left, r.top, w, h, m, 0, 0, 1, 1, bf);
    SelectObject(m, o);
    DeleteDC(m);
    DeleteObject(b);
}
static void FillSolid(HDC dc, const RECT& r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
static void Frame(HDC dc, const RECT& r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FrameRect(dc, &r, b); DeleteObject(b); }
static int TextAt(HDC dc, int x, int y, const std::wstring& s, COLORREF col, HFONT f) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}
static int FontH(HDC dc, HFONT f) { SelectObject(dc, f); TEXTMETRICW tm = {}; GetTextMetricsW(dc, &tm); return tm.tmHeight; }
static void TextIn(HDC dc, RECT r, const std::wstring& s, COLORREF col, HFONT f, UINT fmt = DT_LEFT) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s.c_str(), -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}
static void Series(HDC dc, RECT r, const std::deque<double>& a, double maxV, COLORREF ca, COLORREF fill) {
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2);
    for (int i = 0; i < n; ++i)
        pa[i] = { r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1)),
                  r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    if (fill != CLR_NONE) {
        HBRUSH fb = CreateSolidBrush(fill);
        HGDIOBJ ob = SelectObject(dc, fb);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, pa.data(), n + 2);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(fb);
    }
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    HGDIOBJ op = SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    SelectObject(dc, op);
    DeleteObject(pA);
}
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol) {
    FillAlpha(dc, r, RGB(10, 12, 18), 210);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, tcol);
    TextAt(dc, r.left + S(12), r.top + S(7), title, tcol, g_hFontBold);
    return { r.left + S(12), r.top + S(7) + FontH(dc, g_hFontBold) + S(2), r.right - S(10), r.bottom - S(6) };
}
static LRESULT BufferedProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, void (*paint)(HDC, int, int)) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            HGDIOBJ of = SelectObject(dc, g_hFont);
            SetBkMode(dc, TRANSPARENT);
            paint(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, of);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Lista de barras (top protocolos / programas)
static void DrawBars(HDC dc, RECT a, const std::vector<std::pair<std::wstring, double>>& items, double total, COLORREF col, bool bytes) {
    int rows = 4;
    int rh = (a.bottom - a.top) / rows;
    double mx = 1;
    for (auto& it : items) mx = std::max(mx, it.second);
    for (int i = 0; i < rows && i < (int)items.size(); ++i) {
        RECT r = { a.left, a.top + i * rh, a.right, a.top + (i + 1) * rh - S(2) };
        RECT bar = r;
        bar.right = r.left + (int)((r.right - r.left) * items[i].second / mx);
        FillAlpha(dc, bar, col, 70);
        std::wstring v = bytes ? FormatBytes(items[i].second) : Num((uint64_t)items[i].second);
        if (total > 0) v += Fmt(L"  %2.0f%%", 100.0 * items[i].second / total);
        RECT tr = { r.left + S(4), r.top, r.right - S(4), r.bottom };
        TextIn(dc, tr, v, K_TEXT2, g_hFontSmall, DT_RIGHT);
        tr.right -= S(80);
        TextIn(dc, tr, items[i].first, K_TEXT, g_hFontSmall);
    }
    if (items.empty()) TextIn(dc, a, L"(sin datos todav\u00eda)", K_DIM, g_hFontSmall);
}

static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    int gap = S(8), cw = (W - 3 * gap) / 4;
    RECT rc[4];
    for (int i = 0; i < 4; ++i) rc[i] = { i * (cw + gap), 0, i == 3 ? W : i * (cw + gap) + cw, H };

    // 1) Captura
    RECT in = Card(dc, rc[0], L"CAPTURA", K_CYAN);
    int x = in.left, y = in.top;
    int w = TextAt(dc, x, y - S(2), NumShortOf(g_pktTotal.load()), K_CYAN, g_hFontBig);
    TextAt(dc, x + w + S(8), y + S(10), L"paquetes", K_TEXT2, g_hFontSmall);
    y += FontH(dc, g_hFontBig) - S(2);
    std::wstring st;
    COLORREF sc = K_DIM;
    if (g_capturing) { st = Fmt(L"\u25CF capturando  \u00b7  %d sockets  \u00b7  %.0f paq/s", g_nSocks, g_pps); sc = K_GREEN; }
    else if (!g_fileName.empty()) { st = L"\U0001F4C2 " + FileNameOf(g_fileName); sc = K_YELLOW; }
    else st = L"\u25A0 detenido";
    TextIn(dc, { x, y, in.right, y + S(16) }, st, sc, g_hFontSmall);
    y += S(16);
    TextIn(dc, { x, y, in.right, y + S(16) },
           g_filter.empty() ? Fmt(L"%s en memoria", Num(g_packets.size()).c_str()) : Fmt(L"filtro: %s de %s", Num(g_view.size()).c_str(), Num(g_packets.size()).c_str()),
           g_filter.empty() ? K_DIM : K_ACCENT, g_hFontSmall);

    // 2) Tráfico
    in = Card(dc, rc[1], L"TR\u00c1FICO", K_GREEN);
    std::wstring rates = L"\u25BC " + FormatRate(g_rateIn) + L"     \u25B2 " + FormatRate(g_rateOut);
    TextIn(dc, { in.left + S(80), rc[1].top + S(4), in.right, rc[1].top + S(24) }, rates, K_TEXT, g_hFontSmall, DT_RIGHT);
    RECT g = { in.left, in.top + S(2), in.right, in.bottom };
    if (g.right - g.left > 20 && g.bottom - g.top > 12) {
        FillAlpha(dc, g, RGB(6, 8, 12), 170);
        double mx = 1024;
        for (double v : g_histIn) mx = std::max(mx, v);
        for (double v : g_histOut) mx = std::max(mx, v);
        Series(dc, g, g_histIn, mx * 1.1, K_GREEN, RGB(22, 70, 46));
        Series(dc, g, g_histOut, mx * 1.1, K_ACCENT, CLR_NONE);
        Frame(dc, g, RGB(44, 52, 66));
    }

    // 3) Protocolos y 4) Programas
    std::vector<std::pair<std::wstring, double>> protos, procs;
    double totP = 0, totB = 0;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        for (int i = 0; i < AP_COUNT; ++i) if (g_apCount[i]) { protos.push_back({ kApName[i], (double)g_apCount[i] }); totP += (double)g_apCount[i]; }
        for (auto& kv : g_procBytes) { procs.push_back({ kv.first, (double)kv.second }); totB += (double)kv.second; }
    }
    auto bySize = [](const std::pair<std::wstring, double>& a, const std::pair<std::wstring, double>& b) { return a.second > b.second; };
    std::sort(protos.begin(), protos.end(), bySize);
    std::sort(procs.begin(), procs.end(), bySize);
    in = Card(dc, rc[2], L"PROTOCOLOS", K_YELLOW);
    DrawBars(dc, in, protos, totP, K_YELLOW, false);
    in = Card(dc, rc[3], L"PROGRAMAS (bytes)", K_ACCENT);
    DrawBars(dc, in, procs, totB, K_ACCENT, true);
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintDash); }

// ---------------------------------------------------------------------
//  Filtro de visualización
//    dns  tls  http  quic  tcp  udp  icmp  dhcp  mdns  ssdp ...   protocolo
//    ip:8.8.8.8   ip:192.168.0     IP de origen o destino (o red)
//    port:443   proc:chrome   host:google   len:>1000   entrada / salida
//    syn  rst  fin   ipv4  ipv6    texto libre    !negar    a|b  (o)
// ---------------------------------------------------------------------
struct FWord { const wchar_t* w; int kind; uint32_t v; };
static const FWord kWords[] = {
    { L"tcp", FK_PROTO, 6 }, { L"udp", FK_PROTO, 17 }, { L"icmp", FK_AP, AP_ICMP }, { L"icmpv6", FK_PROTO, 58 },
    { L"dns", FK_AP, AP_DNS }, { L"mdns", FK_AP, AP_MDNS }, { L"llmnr", FK_AP, AP_LLMNR }, { L"nbns", FK_AP, AP_NBNS },
    { L"netbios", FK_AP, AP_NBNS }, { L"tls", FK_AP, AP_TLS }, { L"ssl", FK_AP, AP_TLS }, { L"https", FK_AP, AP_TLS },
    { L"http", FK_AP, AP_HTTP }, { L"quic", FK_AP, AP_QUIC }, { L"dhcp", FK_AP, AP_DHCP }, { L"ssdp", FK_AP, AP_SSDP },
    { L"ntp", FK_AP, AP_NTP }, { L"igmp", FK_AP, AP_IGMP }, { L"ipv4", FK_VER, 4 }, { L"ipv6", FK_VER, 6 },
    { L"syn", FK_FLAG, TF_SYN }, { L"rst", FK_FLAG, TF_RST }, { L"fin", FK_FLAG, TF_FIN }, { L"psh", FK_FLAG, TF_PSH },
    { L"entrada", FK_DIR, DIR_IN }, { L"in", FK_DIR, DIR_IN }, { L"salida", FK_DIR, DIR_OUT }, { L"out", FK_DIR, DIR_OUT },
};

static bool ParseNum(const std::wstring& s, uint32_t& v) {
    if (s.empty() || s.size() > 9) return false;
    for (wchar_t c : s) if (c < L'0' || c > L'9') return false;
    v = (uint32_t)_wtoi(s.c_str());
    return true;
}

static bool ParseFilter(const std::wstring& text, std::vector<FTerm>& out, std::wstring& err) {
    out.clear();
    std::vector<std::wstring> toks;
    std::wstring cur;
    bool q = false;
    for (wchar_t c : text) {
        if (c == L'"') { q = !q; continue; }
        if (!q && (c == L' ' || c == L'\t')) { if (!cur.empty()) toks.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) toks.push_back(cur);
    for (auto tok : toks) {
        FTerm t;
        if (tok.size() > 1 && (tok[0] == L'!' || tok[0] == L'-')) { t.neg = true; tok = tok.substr(1); }
        std::wstring low = Lower(tok);
        size_t s = 0;
        while (s <= low.size()) {
            size_t e = low.find(L'|', s);
            if (e == std::wstring::npos) e = low.size();
            std::wstring a = low.substr(s, e - s);
            s = e + 1;
            if (a.empty()) continue;
            FAlt f;
            auto pre = [&](const wchar_t* p) {
                size_t n = wcslen(p);
                if (a.compare(0, n, p) == 0) { f.s = a.substr(n); return true; }
                return false;
            };
            if (pre(L"ip:")) f.kind = FK_IP;
            else if (pre(L"port:") || pre(L"puerto:")) {
                f.kind = FK_PORT;
                if (!ParseNum(f.s, f.num) || f.num > 65535) { err = L"Puerto no v\u00e1lido: " + tok; return false; }
            } else if (pre(L"proc:") || pre(L"programa:")) f.kind = FK_PROC;
            else if (pre(L"host:") || pre(L"sitio:") || pre(L"dominio:")) f.kind = FK_HOST;
            else if (pre(L"len:") || pre(L"tam:")) {
                f.kind = FK_LEN;
                std::wstring v = f.s;
                size_t dd = v.find(L"..");
                if (dd != std::wstring::npos) {
                    f.cmp = 9;
                    if (!ParseNum(v.substr(0, dd), f.num) || !ParseNum(v.substr(dd + 2), f.num2)) { err = L"Rango no v\u00e1lido: " + tok; return false; }
                } else {
                    if (v.compare(0, 2, L">=") == 0) { f.cmp = 2; v = v.substr(2); }
                    else if (v.compare(0, 2, L"<=") == 0) { f.cmp = -2; v = v.substr(2); }
                    else if (!v.empty() && v[0] == L'>') { f.cmp = 1; v = v.substr(1); }
                    else if (!v.empty() && v[0] == L'<') { f.cmp = -1; v = v.substr(1); }
                    else if (!v.empty() && v[0] == L'=') v = v.substr(1);
                    if (!ParseNum(v, f.num)) { err = L"Longitud no v\u00e1lida: " + tok; return false; }
                }
            } else {
                bool kw = false;
                for (auto& w : kWords)
                    if (a == w.w) { f.kind = w.kind; f.num = w.v; kw = true; break; }
                if (!kw) { f.kind = FK_TEXT; f.s = a; }
            }
            if ((f.kind == FK_IP || f.kind == FK_PROC || f.kind == FK_HOST) && f.s.empty()) { err = L"Falta el valor en: " + tok; return false; }
            t.alts.push_back(f);
        }
        if (!t.alts.empty()) out.push_back(t);
    }
    return true;
}

// IP igual, o empieza igual y sigue un "." o ":" (ip:192.168.0 = toda la red)
static bool IpMatch(const std::wstring& ip, const std::wstring& want) {
    if (ip.size() < want.size() || ip.compare(0, want.size(), want) != 0) return false;
    return ip.size() == want.size() || ip[want.size()] == L'.' || ip[want.size()] == L':' || want.back() == L'.' || want.back() == L':';
}

// (con g_dataMx tomado si el filtro usa host:)
static bool AltMatch(const FAlt& a, const Packet& p) {
    switch (a.kind) {
    case FK_TEXT: return Lower(p.proc + L"|" + p.srcS + L"|" + p.dstS + L"|" + ProtoText(p) + L"|" + p.info + L"|" + p.host).find(a.s) != std::wstring::npos;
    case FK_PROTO: return p.proto == a.num;
    case FK_AP: return p.ap == (int)a.num;
    case FK_VER: return p.ipver == a.num;
    case FK_DIR: return p.dir == a.num;
    case FK_FLAG: return p.proto == 6 && (p.tcpFlags & a.num);
    case FK_IP: return IpMatch(Lower(IpText(p.ipver, p.src)), a.s) || IpMatch(Lower(IpText(p.ipver, p.dst)), a.s);
    case FK_PORT: return (p.proto == 6 || p.proto == 17) && !p.frag && (p.sport == a.num || p.dport == a.num);
    case FK_PROC: return Lower(p.proc).find(a.s) != std::wstring::npos;
    case FK_HOST: return Lower(p.host).find(a.s) != std::wstring::npos || Lower(RemoteNameLocked(p)).find(a.s) != std::wstring::npos;
    case FK_LEN: {
        uint32_t n = (uint32_t)p.data.size();
        switch (a.cmp) {
        case 1: return n > a.num;
        case 2: return n >= a.num;
        case -1: return n < a.num;
        case -2: return n <= a.num;
        case 9: return n >= a.num && n <= a.num2;
        }
        return n == a.num;
    }
    }
    return false;
}
static bool PacketMatches(const Packet& p) {
    for (const auto& t : g_filter) {
        bool any = false;
        for (const auto& a : t.alts) if (AltMatch(a, p)) { any = true; break; }
        if (any == t.neg) return false;
    }
    return true;
}

// Para las tablas: "proc:chrome !ssdp" -> términos simples "chrome" "-ssdp"
static void SetTableTerms(const std::wstring& text) {
    g_terms.clear();
    std::wstring low = Lower(text);
    size_t s = 0;
    while (s < low.size()) {
        while (s < low.size() && low[s] == L' ') s++;
        size_t e = low.find(L' ', s);
        if (e == std::wstring::npos) e = low.size();
        std::wstring w = low.substr(s, e - s);
        s = e;
        if (w.empty()) continue;
        bool neg = w[0] == L'!' || w[0] == L'-';
        if (neg) w = w.substr(1);
        size_t c = w.find(L':');
        if (c != std::wstring::npos && c + 1 < w.size() && w.compare(0, 4, L"len:") != 0) w = w.substr(c + 1);
        if (w.empty() || w.find(L'|') != std::wstring::npos) continue;
        g_terms.push_back(neg ? L"-" + w : w);
    }
}

// ---------------------------------------------------------------------
//  Lista de paquetes
// ---------------------------------------------------------------------
static int SelectedPacketIndex() {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    return (i >= 0 && i < (int)g_view.size()) ? i : -1;
}
static Packet* SelectedPacket() {
    int i = SelectedPacketIndex();
    return i >= 0 ? g_view[i] : nullptr;
}

static void ShowPacket(Packet* p) {
    g_selPkt = p;
    if (!p) {
        SetWindowTextW(g_hDetail, L"Selecciona un paquete para ver sus capas (IP, TCP/UDP, DNS, TLS, HTTP...).\r\n\r\nDoble clic = seguir la conversaci\u00f3n completa.");
        SetWindowTextW(g_hHex, L"");
        return;
    }
    std::wstring rn;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        rn = RemoteNameLocked(*p);
    }
    SetWindowTextW(g_hDetail, DescribePacket(*p, rn).c_str());
    SetWindowTextW(g_hHex, HexDump(p->data).c_str());
}

static void SelectPacket(Packet* p, bool ensure) {
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (!p) return;
    auto it = std::lower_bound(g_view.begin(), g_view.end(), p, [](const Packet* a, const Packet* b) { return a->no < b->no; });
    if (it != g_view.end() && *it == p) {
        int i = (int)(it - g_view.begin());
        ListView_SetItemState(g_hList, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        if (ensure) ListView_EnsureVisible(g_hList, i, FALSE);
    }
}

static void RebuildView() {
    Packet* sel = g_selPkt;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        g_view.clear();
        if (g_filter.empty()) g_view = g_packets;
        else for (Packet* p : g_packets) if (PacketMatches(*p)) g_view.push_back(p);
    }
    ListView_SetItemCountEx(g_hList, (int)g_view.size(), 0);
    SelectPacket(sel, true);
    if (!sel && Checked(g_hAuto) && !g_view.empty()) ListView_EnsureVisible(g_hList, (int)g_view.size() - 1, FALSE);
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static void Drain() {
    std::vector<Packet*> batch;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        batch.swap(g_pending);
        for (Packet* p : batch) {
            g_packets.push_back(p);
            if (g_filter.empty() || PacketMatches(*p)) g_view.push_back(p);
        }
    }
    if (batch.empty()) return;
    if (g_packets.size() > kMaxPackets) {
        // Memoria limitada: se descartan los más viejos
        uint64_t cutoff = g_packets[kDropPackets]->no;
        for (size_t i = 0; i < kDropPackets; ++i) delete g_packets[i];
        g_packets.erase(g_packets.begin(), g_packets.begin() + kDropPackets);
        auto it = std::find_if(g_view.begin(), g_view.end(), [cutoff](const Packet* p) { return p->no >= cutoff; });
        g_view.erase(g_view.begin(), it);
        if (g_selPkt && g_selPkt->no < cutoff) ShowPacket(nullptr);
        ListView_SetItemCountEx(g_hList, (int)g_view.size(), 0);
        SelectPacket(g_selPkt, false);
        g_msg = Fmt(L"Memoria: se descartaron los %s paquetes m\u00e1s viejos", Num(kDropPackets).c_str());
    } else {
        ListView_SetItemCountEx(g_hList, (int)g_view.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    }
    if (Checked(g_hAuto) && !g_view.empty()) ListView_EnsureVisible(g_hList, (int)g_view.size() - 1, FALSE);
}

static void ListDispInfo(NMLVDISPINFOW* di) {
    if (!(di->item.mask & LVIF_TEXT)) return;
    int i = di->item.iItem;
    if (i < 0 || i >= (int)g_view.size()) return;
    const Packet& p = *g_view[i];
    std::wstring s;
    switch (di->item.iSubItem) {
    case PC_NO: s = std::to_wstring(p.no); break;
    case PC_TIME: s = TimeText(p.ft); break;
    case PC_PROC: s = std::wstring(p.dir == DIR_OUT ? L"\u25B2 " : L"\u25BC ") + p.proc; break;
    case PC_SRC: s = p.srcS; break;
    case PC_DST: s = p.dstS; break;
    case PC_PROTO: s = ProtoText(p); break;
    case PC_LEN: s = std::to_wstring(p.data.size()); break;
    case PC_INFO: s = p.info; break;
    }
    lstrcpynW(di->item.pszText, s.c_str(), di->item.cchTextMax);
}

static COLORREF g_rowCol = K_TEXT;
static bool g_rowOut = false;

static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    if (stage == CDDS_POSTPAINT) {
        if (g_view.empty()) {
            RECT rc;
            GetClientRect(g_hList, &rc);
            HWND hdr = ListView_GetHeader(g_hList);
            RECT hr = {};
            if (hdr) GetWindowRect(hdr, &hr);
            rc.top += hr.bottom - hr.top;
            SetBkMode(cd->nmcd.hdc, TRANSPARENT);
            std::wstring a, b;
            if (!g_packets.empty()) { a = L"Ning\u00fan paquete pasa el filtro"; b = L"Borra el filtro (Esc) o prueba con otro"; }
            else if (g_capturing) { a = L"Esperando paquetes..."; b = L"Abre una p\u00e1gina web o haz ping para ver tr\u00e1fico"; }
            else { a = L"Captura detenida"; b = L"Pulsa \u00ab\u25B6 Iniciar captura\u00bb (Ctrl+E) o abre un archivo .pcap"; }
            int mid = (rc.top + rc.bottom) / 2;
            HFONT big = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            TextIn(cd->nmcd.hdc, { rc.left, mid - S(30), rc.right, mid }, a, K_TEXT, big, DT_CENTER);
            TextIn(cd->nmcd.hdc, { rc.left, mid + S(2), rc.right, mid + S(26) }, b, K_TEXT2, g_hFont, DT_CENTER);
            DeleteObject(big);
        }
        return CDRF_DODEFAULT;
    }
    int i = (int)cd->nmcd.dwItemSpec;
    bool valid = i >= 0 && i < (int)g_view.size();
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        if (valid) {
            const Packet& p = *g_view[i];
            g_rowCol = PacketColor(p);
            g_rowOut = p.dir == DIR_OUT;
            if (p.proto == 6 && (p.tcpFlags & TF_RST) && !(cd->nmcd.uItemState & CDIS_SELECTED)) cd->clrTextBk = K_ROWGONE;
        }
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        switch (cd->iSubItem) {
        case PC_NO: case PC_TIME: case PC_LEN: cd->clrText = K_DIM; break;
        case PC_PROC: cd->clrText = g_rowOut ? K_ACCENT : K_MAGENTA; break;
        case PC_SRC: cd->clrText = g_rowOut ? K_TEXT2 : K_AQUA; break;
        case PC_DST: cd->clrText = g_rowOut ? K_AQUA : K_TEXT2; break;
        default: cd->clrText = g_rowCol; break;
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

// ---------------------------------------------------------------------
//  Conversaciones y dominios
// ---------------------------------------------------------------------
static Table& ConvT() { return g_tbl[TAB_CONV]; }
static Table& DnsT() { return g_tbl[TAB_DNS]; }

static std::wstring ApFilterWord(int ap, int proto) {
    if (ap == AP_OTHER) return proto == 6 ? L"tcp" : proto == 17 ? L"udp" : L"";
    return Lower(kApName[ap]);
}

static void RefreshConv() {
    std::vector<Flow> fl;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        fl.reserve(g_flows.size());
        for (auto& kv : g_flows) {
            fl.push_back(kv.second);
            if (fl.back().host.empty()) {
                auto it = g_ipName.find(AddrKey(kv.second.ipver, kv.second.raddr));
                if (it != g_ipName.end()) fl.back().host = it->second;
            }
        }
    }
    auto tot = [](const Flow& f) { return f.bIn + f.bOut; };
    if (fl.size() > 5000) {
        std::partial_sort(fl.begin(), fl.begin() + 5000, fl.end(), [&](const Flow& a, const Flow& b) { return tot(a) > tot(b); });
        fl.resize(5000);
    }
    double mx = 1;
    for (auto& f : fl) mx = std::max(mx, (double)tot(f));
    std::vector<Row> rows;
    rows.reserve(fl.size());
    for (auto& f : fl) {
        bool ports = f.proto == 6 || f.proto == 17;
        std::wstring loc = EndpointText(f.ipver, f.laddr, f.lport, ports), rem = EndpointText(f.ipver, f.raddr, f.rport, ports);
        std::wstring proto = f.ap == AP_OTHER ? ProtoName(f.proto) : (f.ap == AP_ICMP && f.proto == 58 ? std::wstring(L"ICMPv6") : std::wstring(kApName[f.ap]));
        RowB b(10);
        b.s(0, f.proc.empty() ? L"(desconocido)" : f.proc, f.proc.empty() ? K_DIM : K_MAGENTA)
            .s(1, proto, ApColor(f.ap))
            .s(2, loc, K_TEXT2)
            .s(3, rem, K_AQUA)
            .s(4, f.host, K_YELLOW)
            .v(5, Num(f.pkts), (double)f.pkts)
            .v(6, FormatBytes((double)f.bOut), (double)f.bOut, K_ACCENT)
            .v(7, FormatBytes((double)f.bIn), (double)f.bIn, K_GREEN)
            .v(8, FormatBytes((double)tot(f)), (double)tot(f), K_TEXT)
            .b(8, tot(f) / mx)
            .v(9, TimeText(f.last, false), (double)f.last, K_DIM);
        b.r.key = proto + loc + L"|" + rem;
        b.r.pid = f.pid;
        b.r.path = IpText(f.ipver, f.raddr);
        std::wstring w = ApFilterWord(AP_OTHER, f.proto);
        b.r.extra = (w.empty() ? L"" : w + L" ") + L"ip:" + Lower(IpText(f.ipver, f.raddr)) + (ports ? Fmt(L" port:%u port:%u", f.lport, f.rport) : L"");
        rows.push_back(std::move(b.r));
    }
    SetRows(ConvT(), std::move(rows));
}

static void RefreshDns() {
    std::vector<DomainInfo> ds;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        for (auto& kv : g_domains) ds.push_back(kv.second);
    }
    std::vector<Row> rows;
    for (auto& d : ds) {
        std::wstring ips;
        for (auto& ip : d.ips) ips += (ips.empty() ? L"" : L", ") + ip;
        RowB b(7);
        b.s(0, d.name, K_YELLOW)
            .s(1, d.source, d.source.find(L"TLS") != std::wstring::npos ? K_GREEN : K_CYAN)
            .s(2, d.proc, K_MAGENTA)
            .s(3, ips, K_AQUA)
            .s(4, d.qtypes, K_DIM)
            .v(5, Num(d.count), (double)d.count)
            .v(6, TimeText(d.last, false), (double)d.last, K_DIM);
        b.r.key = Lower(d.name);
        b.r.extra = d.name;
        b.r.path = ips;
        rows.push_back(std::move(b.r));
    }
    SetRows(DnsT(), std::move(rows));
}

static void RefreshTable() {
    if (g_tab == 1) RefreshConv();
    else if (g_tab == 2) RefreshDns();
}

// ---------------------------------------------------------------------
//  Seguir flujo: toda la conversación en texto
// ---------------------------------------------------------------------
static LRESULT CALLBACK FollowProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: {
        RECT r;
        GetClientRect(h, &r);
        MoveWindow(GetDlgItem(h, 1), 0, 0, r.right, r.bottom, TRUE);
        return 0;
    }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, K_TEXT);
        SetBkColor((HDC)wp, K_PANEL);
        return (LRESULT)g_kPanel;
    case WM_CLOSE: DestroyWindow(h); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void AppendPrintable(std::wstring& o, const uint8_t* d, size_t n, int& col) {
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = d[i];
        if (c == '\r' && i + 1 < n && d[i + 1] == '\n') continue;
        if (c == '\n') { o += L"\r\n"; col = 0; continue; }
        if (c == '\t') o += L'\t';
        else if (c >= 32 && c < 127) o += (wchar_t)c;
        else o += L'\u00b7';
        if (++col >= 110) { o += L"\r\n"; col = 0; }
    }
}

static void FollowStream(const Packet* p0) {
    if (!p0 || (p0->proto != 6 && p0->proto != 17) || p0->frag) {
        MessageBoxW(g_hWnd, L"Solo se puede seguir una conversaci\u00f3n TCP o UDP.", L"Sniffer", MB_ICONINFORMATION);
        return;
    }
    const Packet& k = *p0;
    int al = k.ipver == 4 ? 4 : 16;
    auto same = [&](const Packet& p) {
        if (p.proto != k.proto || p.ipver != k.ipver || p.frag) return false;
        bool fwd = p.sport == k.sport && p.dport == k.dport && !memcmp(p.src, k.src, al) && !memcmp(p.dst, k.dst, al);
        bool rev = p.sport == k.dport && p.dport == k.sport && !memcmp(p.src, k.dst, al) && !memcmp(p.dst, k.src, al);
        return fwd || rev;
    };
    std::wstring body, proc, host;
    std::set<std::pair<int, uint32_t>> seen;
    int lastDir = -1, col = 0;
    uint64_t bOut = 0, bIn = 0, nPk = 0, nData = 0, retrans = 0;
    bool tls = false, trunc = false;
    for (Packet* p : g_packets) {
        if (!same(*p)) continue;
        nPk++;
        if (!p->proc.empty()) proc = p->proc;
        if (!p->host.empty() && (p->ap == AP_TLS || p->ap == AP_HTTP)) host = p->host;
        if (p->ap == AP_TLS) tls = true;
        if (!p->payLen) continue;
        if (p->proto == 6) {
            uint32_t seq = BE32(p->data.data() + p->l4Off + 4);
            if (!seen.insert({ p->dir, seq }).second) { retrans++; continue; }
        }
        nData++;
        (p->dir == DIR_OUT ? bOut : bIn) += p->payLen;
        if (body.size() > 1500000) { trunc = true; continue; }
        if (p->dir != lastDir) {
            if (col) body += L"\r\n";
            body += p->dir == DIR_OUT ? L"\r\n\u2500\u2500\u2500\u2500 \u25B2 ESTA PC  \u2192  " + p->dstS + L"  \u2500\u2500\u2500\u2500\r\n"
                                      : L"\r\n\u2500\u2500\u2500\u2500 \u25BC " + p->srcS + L"  \u2192  ESTA PC  \u2500\u2500\u2500\u2500\r\n";
            lastDir = p->dir;
            col = 0;
        }
        AppendPrintable(body, p->data.data() + p->payOff, p->payLen, col);
    }
    std::wstring rn;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        rn = RemoteNameLocked(k);
    }
    if (host.empty()) host = rn;
    const wchar_t* pn = k.proto == 6 ? L"TCP" : L"UDP";
    std::wstring loc = k.dir == DIR_OUT ? k.srcS : k.dstS, rem = k.dir == DIR_OUT ? k.dstS : k.srcS;
    std::wstring head = Fmt(L"Conversaci\u00f3n %s   %s  \u2194  %s", pn, loc.c_str(), rem.c_str()) + (host.empty() ? L"" : L"   (" + host + L")") + L"\r\n";
    head += L"Programa: " + (proc.empty() ? std::wstring(L"(desconocido)") : proc) + L"\r\n";
    head += Fmt(L"%llu paquetes  \u00b7  %llu con datos  \u00b7  enviado %s  \u00b7  recibido %s", (unsigned long long)nPk, (unsigned long long)nData,
                FormatBytes((double)bOut).c_str(), FormatBytes((double)bIn).c_str());
    if (retrans) head += Fmt(L"  \u00b7  %llu retransmisiones omitidas", (unsigned long long)retrans);
    head += L"\r\n";
    if (tls) head += L"\u26A0 Va cifrado con TLS: solo se entiende el saludo (Client Hello con el nombre del sitio). El resto se ve como basura (\u00b7).\r\n";
    if (trunc) head += L"(Recortado a 1,5 millones de caracteres)\r\n";
    if (!nData) head += L"\r\n(Esta conversaci\u00f3n no tiene datos, solo paquetes de control: SYN, ACK, FIN...)\r\n";

    HWND w = CreateWindowExW(0, L"SnifferFollow", (Fmt(L"Seguir flujo %s  \u00b7  ", pn) + rem + (host.empty() ? L"" : L"  \u00b7  " + host)).c_str(),
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, S(980), S(680), g_hWnd, nullptr, g_hInst, nullptr);
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                             0, 0, 10, 10, w, (HMENU)1, g_hInst, nullptr);
    SendMessageW(e, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(e, EM_SETLIMITTEXT, 0, 0);
    if (g_kBuild >= 17763) SetWindowTheme(e, L"DarkMode_Explorer", nullptr);
    DarkTitle(w);
    SetWindowTextW(e, (head + body).c_str());
    RECT r;
    GetClientRect(w, &r);
    MoveWindow(e, 0, 0, r.right, r.bottom, TRUE);
}

// ---------------------------------------------------------------------
//  Archivos .pcap
// ---------------------------------------------------------------------
static void ClearAll() {
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        for (Packet* p : g_pending) delete p;
        g_pending.clear();
        for (Packet* p : g_packets) delete p;
        g_packets.clear();
        g_view.clear();
        g_flows.clear();
        g_domains.clear();
        g_procBytes.clear();
        g_ipName.clear();
        memset(g_apCount, 0, sizeof(g_apCount));
        g_pktNo = 0;
        g_pktTotal = 0;
        g_bytesIn = 0;
        g_bytesOut = 0;
    }
    g_lastIn = g_lastOut = g_lastPk = 0;
    g_selPkt = nullptr;
    std::fill(g_histIn.begin(), g_histIn.end(), 0.0);
    std::fill(g_histOut.begin(), g_histOut.end(), 0.0);
}

static bool LoadPcap(const std::wstring& path, std::wstring& err, size_t& count) {
    count = 0;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"No se pudo abrir el archivo."; return false; }
    LARGE_INTEGER sz;
    GetFileSizeEx(f, &sz);
    if (sz.QuadPart > (1ll << 30)) { CloseHandle(f); err = L"El archivo pasa de 1 GB."; return false; }
    std::vector<uint8_t> d((size_t)sz.QuadPart);
    DWORD rd = 0;
    bool ok = d.empty() || (ReadFile(f, d.data(), (DWORD)d.size(), &rd, nullptr) && rd == d.size());
    CloseHandle(f);
    if (!ok || d.size() < 24) { err = L"Archivo vac\u00edo o ilegible."; return false; }
    uint32_t magic = *(uint32_t*)d.data();
    bool swap = false, nano = false;
    if (magic == 0xa1b2c3d4) {}
    else if (magic == 0xd4c3b2a1) swap = true;
    else if (magic == 0xa1b23c4d) nano = true;
    else if (magic == 0x4d3cb2a1) { swap = true; nano = true; }
    else if (magic == 0x0A0D0D0A) { err = L"Es un .pcapng. En Wireshark: Archivo \u2192 Guardar como \u2192 \u00abWireshark/tcpdump - pcap\u00bb y \u00e1brelo aqu\u00ed."; return false; }
    else { err = L"No es un archivo pcap."; return false; }
    auto rd32 = [&](size_t o) { uint32_t v = *(uint32_t*)(d.data() + o); return swap ? _byteswap_ulong(v) : v; };
    uint32_t link = rd32(20);
    if (link != 101 && link != 228 && link != 229 && link != 1 && link != 0 && link != 113 && link != 276 && link != 12 && link != 14) {
        err = Fmt(L"Tipo de enlace %u no soportado (s\u00ed: Ethernet, RAW IP, loopback, Linux SLL).", link);
        return false;
    }
    size_t off = 24;
    while (off + 16 <= d.size() && g_packets.size() < kMaxPackets) {
        uint32_t sec = rd32(off), frac = rd32(off + 4), incl = rd32(off + 8);
        off += 16;
        if (incl > d.size() - off) break;
        const uint8_t* pk = d.data() + off;
        size_t n = incl;
        off += incl;
        size_t skip = 0;
        uint16_t et = 0;
        if (link == 1) {
            if (n < 14) continue;
            et = BE16(pk + 12);
            skip = 14;
            while ((et == 0x8100 || et == 0x88a8) && n >= skip + 4) { et = BE16(pk + skip + 2); skip += 4; }
            if (et != 0x0800 && et != 0x86DD) continue;
        } else if (link == 0) skip = 4;
        else if (link == 113) { if (n < 16) continue; et = BE16(pk + 14); skip = 16; if (et != 0x0800 && et != 0x86DD) continue; }
        else if (link == 276) { if (n < 20) continue; et = BE16(pk); skip = 20; if (et != 0x0800 && et != 0x86DD) continue; }
        if (n <= skip) continue;
        auto* p = new Packet();
        p->ft = 116444736000000000ull + (uint64_t)sec * 10000000ull + (nano ? frac / 100 : (uint64_t)frac * 10);
        p->data.assign(pk + skip, pk + n);
        if (!p->data.empty() && (p->data[0] >> 4) != 4 && (p->data[0] >> 4) != 6) { delete p; continue; }
        Dissect(*p, false);
        g_pktTotal++;
        (p->dir == DIR_OUT ? g_bytesOut : g_bytesIn) += p->data.size();
        std::lock_guard<std::mutex> l(g_dataMx);
        p->no = ++g_pktNo;
        Account(*p);
        g_packets.push_back(p);
        count++;
    }
    return true;
}

static void SetCaptureButton() {
    SetWindowTextW(g_hStart, g_capturing ? L"\u25A0  Detener" : L"\u25B6  Iniciar captura");
}

static void RefreshAllViews() {
    ShowPacket(nullptr);
    RebuildView();
    RefreshTable();
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static void OpenPcapDlg() {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Capturas pcap (*.pcap;*.cap;*.dmp)\0*.pcap;*.cap;*.dmp\0Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER;
    if (!GetOpenFileNameW(&of)) return;
    if (g_capturing) { StopCapture(); g_nSocks = 0; SetCaptureButton(); }
    Sleep(50);
    ClearAll();
    std::wstring err;
    size_t n = 0;
    HCURSOR oc = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    bool ok = LoadPcap(file, err, n);
    SetCursor(oc);
    g_fileName = ok ? file : L"";
    g_msg = ok ? Fmt(L"Abierto: %s paquetes de %s", Num(n).c_str(), FileNameOf(file).c_str()) : L"";
    RefreshAllViews();
    if (!ok) MessageBoxW(g_hWnd, err.c_str(), L"Sniffer", MB_ICONWARNING);
}

static void SavePcapDlg() {
    if (g_view.empty()) { MessageBoxW(g_hWnd, L"No hay paquetes que guardar.", L"Sniffer", MB_ICONINFORMATION); return; }
    wchar_t file[MAX_PATH] = {};
    lstrcpynW(file, (L"captura_" + NowStamp() + L".pcap").c_str(), MAX_PATH);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Captura pcap para Wireshark (*.pcap)\0*.pcap\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = L"pcap";
    std::wstring title = g_filter.empty() ? Fmt(L"Guardar %s paquetes", Num(g_view.size()).c_str())
                                          : Fmt(L"Guardar los %s paquetes filtrados", Num(g_view.size()).c_str());
    of.lpstrTitle = title.c_str();
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    if (!GetSaveFileNameW(&of)) return;
    if (SavePcap(file, g_view)) g_msg = Fmt(L"Guardados %s paquetes en %s", Num(g_view.size()).c_str(), FileNameOf(file).c_str());
    else MessageBoxW(g_hWnd, L"No se pudo guardar el archivo.", L"Sniffer", MB_ICONWARNING);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void UpdateStatus();

static void ApplyFilterNow() {
    KillTimer(g_hWnd, TIMER_FILTER);
    std::wstring t = GetText(g_hFilter);
    std::vector<FTerm> f;
    std::wstring err;
    if (!ParseFilter(t, f, err)) { g_filterErr = err; UpdateStatus(); return; }
    g_filterErr.clear();
    g_filterText = t;
    g_filter = std::move(f);
    SetTableTerms(t);
    RebuildView();
    ApplyView(ConvT());
    ApplyView(DnsT());
    UpdateStatus();
}

static void SetFilter(const std::wstring& s) {
    SetWindowTextW(g_hFilter, s.c_str());
    ApplyFilterNow();
}

static void ShowTab(int t) {
    g_tab = t;
    TabCtrl_SetCurSel(g_hTab, t);
    bool pk = t == 0;
    ShowWindow(g_hList, pk ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hDetail, pk ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hHex, pk ? SW_SHOW : SW_HIDE);
    ShowWindow(ConvT().lv, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(DnsT().lv, t == 2 ? SW_SHOW : SW_HIDE);
    RefreshTable();
}

static void ToggleCapture() {
    if (g_capturing) {
        StopCapture();
        g_nSocks = 0;
        g_msg = L"Captura detenida";
    } else {
        if (!g_fileName.empty()) { ClearAll(); g_fileName.clear(); RefreshAllViews(); }
        std::wstring err;
        int sel = (int)SendMessageW(g_hIface, CB_GETCURSEL, 0, 0) - 1;
        g_nSocks = StartCapture(sel, err);
        if (!g_nSocks) {
            MessageBoxW(g_hWnd, (L"No se pudo empezar a capturar.\n\n" + err + (g_elevated ? L"" : L"\n\nHace falta abrir el programa como administrador.")).c_str(),
                        L"Sniffer", MB_ICONWARNING);
        } else {
            g_msg = Fmt(L"Capturando en %d sockets", g_nSocks);
        }
    }
    SetCaptureButton();
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
    UpdateStatus();
}

static void ShowHelp() {
    MessageBoxW(g_hWnd,
        L"FILTRO (se aplica mientras escribes; todas las palabras deben cumplirse)\n\n"
        L"  dns  tls  http  quic  tcp  udp  icmp  dhcp  mdns  ssdp  ntp  igmp\n"
        L"  ip:8.8.8.8          ese equipo (origen o destino)\n"
        L"  ip:192.168.0        toda esa red\n"
        L"  port:443            puerto de origen o destino\n"
        L"  proc:chrome         paquetes de ese programa\n"
        L"  host:google         sitio (por DNS, TLS o HTTP)\n"
        L"  len:>1000   len:100..500\n"
        L"  entrada  salida   syn  rst  fin   ipv4  ipv6\n"
        L"  !ssdp               NO (excluye)\n"
        L"  dns|tls             uno u otro\n"
        L"  cualquier texto     busca en la fila (programa, IPs, info)\n\n"
        L"Ejemplos:\n"
        L"  proc:chrome tls            a qu\u00e9 sitios se conecta Chrome\n"
        L"  dns !mdns                  solo consultas DNS normales\n"
        L"  salida !ip:192.168         lo que sale a internet\n"
        L"  tcp rst                    conexiones rechazadas\n\n"
        L"TECLAS\n"
        L"  Ctrl+E  iniciar/detener     Ctrl+L  limpiar\n"
        L"  Ctrl+F  ir al filtro        Esc  borrar filtro\n"
        L"  Ctrl+S  guardar .pcap       Ctrl+O  abrir .pcap\n"
        L"  Ctrl+T o doble clic  seguir la conversaci\u00f3n\n"
        L"  Ctrl+C  copiar fila\n\n"
        L"Clic derecho en un paquete: filtrar por conversaci\u00f3n, programa, IP o protocolo.",
        L"Sniffer \u2014 ayuda", MB_ICONINFORMATION);
}

static void PacketMenu(POINT pt) {
    Packet* p = SelectedPacket();
    if (!p) return;
    HMENU m = CreatePopupMenu();
    bool ports = (p->proto == 6 || p->proto == 17) && !p->frag;
    std::wstring rip = IpText(p->ipver, RemoteAddr(*p));
    std::wstring pw = ApFilterWord(p->ap, p->proto);
    if (ports) AppendMenuW(m, MF_STRING, IDM_FOLLOW, L"Seguir conversaci\u00f3n (ver todo el contenido)\tCtrl+T");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_F_CONV, L"Filtrar: solo esta conversaci\u00f3n");
    if (!p->proc.empty()) AppendMenuW(m, MF_STRING, IDM_F_PROC, (L"Filtrar: programa \u00ab" + p->proc + L"\u00bb").c_str());
    AppendMenuW(m, MF_STRING, IDM_F_IP, (L"Filtrar: IP " + rip).c_str());
    if (!pw.empty()) AppendMenuW(m, MF_STRING, IDM_F_PROTO, (L"Filtrar: protocolo " + ProtoText(*p)).c_str());
    if (!p->host.empty()) AppendMenuW(m, MF_STRING, IDM_F_HOST, (L"Filtrar: sitio " + p->host).c_str());
    if (!g_filter.empty()) AppendMenuW(m, MF_STRING, IDM_F_CLEAR, L"Quitar filtro\tEsc");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar fila\tCtrl+C");
    AppendMenuW(m, MF_STRING, IDM_COPYDETAIL, L"Copiar detalle");
    AppendMenuW(m, MF_STRING, IDM_COPYHEX, L"Copiar bytes (hex)");
    AppendMenuW(m, MF_STRING, IDM_COPYIP, (L"Copiar IP " + rip).c_str());
    if (p->pid > 4) AppendMenuW(m, MF_STRING, IDM_OPENPROC, L"Abrir ubicaci\u00f3n del programa");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_FOLLOW: FollowStream(p); break;
    case IDM_F_CONV:
        SetFilter((pw.empty() || !ports ? (p->proto == 6 ? L"tcp " : p->proto == 17 ? L"udp " : L"") : (p->proto == 6 ? L"tcp " : L"udp ")) +
                  std::wstring(L"ip:") + Lower(rip) + (ports ? Fmt(L" port:%u port:%u", p->sport, p->dport) : L""));
        break;
    case IDM_F_PROC: SetFilter(L"proc:\"" + p->proc + L"\""); break;
    case IDM_F_IP: SetFilter(L"ip:" + Lower(rip)); break;
    case IDM_F_PROTO: SetFilter(pw); break;
    case IDM_F_HOST: SetFilter(L"host:" + p->host); break;
    case IDM_F_CLEAR: SetFilter(L""); break;
    case IDM_COPYROW:
        CopyToClipboard(Fmt(L"%llu\t", (unsigned long long)p->no) + TimeText(p->ft) + L"\t" + p->proc + L"\t" + p->srcS + L"\t" + p->dstS + L"\t" + ProtoText(*p) +
                        Fmt(L"\t%u\t", (unsigned)p->data.size()) + p->info);
        break;
    case IDM_COPYDETAIL: CopyToClipboard(GetText(g_hDetail)); break;
    case IDM_COPYHEX: CopyToClipboard(HexDump(p->data, 1 << 20)); break;
    case IDM_COPYIP: CopyToClipboard(rip); break;
    case IDM_OPENPROC: { std::wstring path = ProcessPathOf(p->pid); if (!path.empty()) OpenInExplorer(path); break; }
    }
    UpdateStatus();
}

static void TableMenu(Table& t, POINT pt) {
    const Row* r = SelectedRow(t);
    if (!r) return;
    Row row = *r;
    HMENU m = CreatePopupMenu();
    bool conv = &t == &ConvT();
    AppendMenuW(m, MF_STRING, IDM_VIEWPKTS, conv ? L"Ver los paquetes de esta conversaci\u00f3n" : L"Ver los paquetes de este dominio");
    if (conv && row.t[0] != L"(desconocido)") AppendMenuW(m, MF_STRING, IDM_F_PROC, (L"Ver los paquetes de \u00ab" + row.t[0] + L"\u00bb").c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar fila");
    if (conv) AppendMenuW(m, MF_STRING, IDM_COPYIP, (L"Copiar IP " + row.path).c_str());
    else {
        AppendMenuW(m, MF_STRING, IDM_COPYDOMAIN, L"Copiar dominio");
        if (!row.path.empty()) AppendMenuW(m, MF_STRING, IDM_COPYIP, L"Copiar IPs");
    }
    if (conv && row.pid > 4) AppendMenuW(m, MF_STRING, IDM_OPENPROC, L"Abrir ubicaci\u00f3n del programa");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_VIEWPKTS: ShowTab(0); SetFilter(conv ? row.extra : L"host:" + row.extra); break;
    case IDM_F_PROC: ShowTab(0); SetFilter(L"proc:\"" + row.t[0] + L"\""); break;
    case IDM_COPYROW: CopyToClipboard(RowText(row)); break;
    case IDM_COPYIP: CopyToClipboard(row.path); break;
    case IDM_COPYDOMAIN: CopyToClipboard(row.extra); break;
    case IDM_OPENPROC: { std::wstring path = ProcessPathOf(row.pid); if (!path.empty()) OpenInExplorer(path); break; }
    }
}

// ---------------------------------------------------------------------
//  Barra de estado y ventana
// ---------------------------------------------------------------------
static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, g_capturing ? Fmt(L"\u25CF Capturando (%d)", g_nSocks) : !g_fileName.empty() ? L"Archivo" : L"Detenido");
    set(1, Num(g_packets.size()) + L" paquetes" + (g_filter.empty() ? L"" : L"  \u00b7  " + Num(g_view.size()) + L" mostrados"));
    set(2, !g_filterErr.empty() ? L"\u26A0 " + g_filterErr : g_filter.empty() ? L"Sin filtro" : L"Filtro: " + g_filterText);
    set(3, !g_msg.empty() ? g_msg : g_elevated ? std::wstring(L"Listo") : std::wstring(L"Sin administrador no se puede capturar"));
    set(4, kCredit);
}

static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10);
    int x = pad, y = pad, bh = S(30);
    MoveWindow(g_hIface, x, y + S(3), S(320), S(300), TRUE);
    x += S(320) + S(8);
    MoveWindow(g_hStart, x, y, S(150), bh, TRUE);
    x += S(158);
    MoveWindow(g_hClear, x, y, S(90), bh, TRUE);
    x += S(98);
    MoveWindow(g_hOpen, x, y, S(120), bh, TRUE);
    x += S(128);
    MoveWindow(g_hSave, x, y, S(130), bh, TRUE);
    MoveWindow(g_hHelp, W - pad - S(34), y, S(34), bh, TRUE);
    y += bh + S(8);
    int autoW = S(190);
    MoveWindow(g_hFilter, pad, y, W - 2 * pad - autoW - S(10), S(30), TRUE);
    MoveWindow(g_hAuto, W - pad - autoW, y + S(2), autoW, S(26), TRUE);
    y += S(30) + S(8);
    int dashH = S(104);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + S(8);
    int tabH = S(28);
    MoveWindow(g_hTab, pad, y, W - 2 * pad, tabH, TRUE);
    y += tabH;
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top;
    int avail = std::max(S(160), H - stH - S(6) - y);
    MoveWindow(ConvT().lv, pad, y, W - 2 * pad, avail, TRUE);
    MoveWindow(DnsT().lv, pad, y, W - 2 * pad, avail, TRUE);
    int listH = avail * 56 / 100, paneY = y + listH + S(6), paneH = avail - listH - S(6);
    MoveWindow(g_hList, pad, y, W - 2 * pad, listH, TRUE);
    int hexW = std::min(S(560), (W - 2 * pad) / 2);
    MoveWindow(g_hDetail, pad, paneY, W - 2 * pad - hexW - S(6), paneH, TRUE);
    MoveWindow(g_hHex, W - pad - hexW, paneY, hexW, paneH, TRUE);
    int parts[5];
    parts[0] = S(140);
    parts[1] = parts[0] + S(230);
    parts[2] = parts[1] + S(300);
    parts[3] = std::max(parts[2] + S(100), W - S(240));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
}

static HWND MakeTableList(int id) {
    HWND lv = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, id);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(lv, K_PANEL, 0, 0);
    ShowWindow(lv, SW_HIDE);
    return lv;
}

static void CreateControls() {
    g_hIface = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_IFACE);
    SendMessageW(g_hIface, CB_ADDSTRING, 0, (LPARAM)L"Todas las interfaces");
    LoadInterfaces();
    for (auto& ni : g_ifs) SendMessageW(g_hIface, CB_ADDSTRING, 0, (LPARAM)(ni.name + L"   (" + (ni.has4 ? ni.v4 : ni.v6) + L")").c_str());
    SendMessageW(g_hIface, CB_SETCURSEL, 0, 0);
    g_hStart = MakeChild(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, IDC_START);
    SetCaptureButton();
    g_hClear = MakeChild(L"BUTTON", L"Limpiar", BS_PUSHBUTTON | WS_TABSTOP, IDC_CLEAR);
    g_hOpen = MakeChild(L"BUTTON", L"Abrir .pcap...", BS_PUSHBUTTON | WS_TABSTOP, IDC_OPEN);
    g_hSave = MakeChild(L"BUTTON", L"Guardar .pcap...", BS_PUSHBUTTON | WS_TABSTOP, IDC_SAVE);
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON | WS_TABSTOP, IDC_HELPBTN);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"Filtro:  dns    tls    proc:chrome    ip:8.8.8.8    port:443    host:google    !ssdp    len:>1000     (\u00ab?\u00bb = ayuda)");
    g_hAuto = MakeChild(L"BUTTON", L"Seguir lo \u00faltimo (auto)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_AUTOSCROLL);
    SendMessageW(g_hAuto, BM_SETCHECK, BST_CHECKED, 0);

    g_hDash = CreateWindowExW(0, L"SnifferDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);

    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    const wchar_t* tabs[] = { L"  Paquetes  ", L"  Conversaciones  ", L"  Dominios (DNS / TLS)  " };
    for (int i = 0; i < 3; ++i) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)tabs[i];
        TabCtrl_InsertItem(g_hTab, i, &ti);
    }

    g_hList = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, IDC_LIST);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    struct { const wchar_t* n; int w; int fmt; } cols[PC_COUNT] = {
        { L"No.", 64, LVCFMT_RIGHT }, { L"Hora", 92, LVCFMT_LEFT }, { L"Programa", 150, LVCFMT_LEFT }, { L"Origen", 190, LVCFMT_LEFT },
        { L"Destino", 190, LVCFMT_LEFT }, { L"Protocolo", 72, LVCFMT_LEFT }, { L"Long.", 56, LVCFMT_RIGHT }, { L"Info", 620, LVCFMT_LEFT } };
    for (int i = 0; i < PC_COUNT; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)cols[i].n;
        lc.cx = S(cols[i].w);
        lc.fmt = cols[i].fmt;
        ListView_InsertColumn(g_hList, i, &lc);
    }
    SetListLogo(g_hList, K_PANEL, 0, 0);

    DWORD es = WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_TABSTOP;
    g_hDetail = MakeChild(L"EDIT", L"", es, IDC_DETAIL, WS_EX_CLIENTEDGE);
    g_hHex = MakeChild(L"EDIT", L"", es | WS_HSCROLL | ES_AUTOHSCROLL, IDC_HEX, WS_EX_CLIENTEDGE);
    SendMessageW(g_hDetail, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(g_hHex, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

    ConvT().lv = MakeTableList(IDC_CONVLIST);
    SetColumns(ConvT(), { { L"Programa", 150 }, { L"Protocolo", 70 }, { L"Local", 190 }, { L"Remoto", 220 }, { L"Sitio / nombre", 230 },
                          { L"Paquetes", 80, LVCFMT_RIGHT, true }, { L"\u25B2 Enviado", 90, LVCFMT_RIGHT, true }, { L"\u25BC Recibido", 90, LVCFMT_RIGHT, true },
                          { L"Total", 120, LVCFMT_RIGHT, true, K_ACCENT }, { L"\u00daltimo", 72, LVCFMT_LEFT, true } }, 8, false);
    DnsT().lv = MakeTableList(IDC_DNSLIST);
    SetColumns(DnsT(), { { L"Dominio", 280 }, { L"Visto en", 120 }, { L"Programa", 140 }, { L"IPs", 360 }, { L"Tipos", 80 },
                         { L"Veces", 70, LVCFMT_RIGHT, true }, { L"\u00daltima vez", 80, LVCFMT_LEFT, true } }, 6, false);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    ShowPacket(nullptr);
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom == g_hTab && nh->code == TCN_SELCHANGE) { ShowTab(TabCtrl_GetCurSel(g_hTab)); return 0; }
    if (nh->hwndFrom == g_hList) {
        switch (nh->code) {
        case LVN_GETDISPINFOW: ListDispInfo((NMLVDISPINFOW*)nh); return 0;
        case NM_CUSTOMDRAW: return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
        case NM_CLICK:
            if (Checked(g_hAuto) && SelectedPacket()) {
                SendMessageW(g_hAuto, BM_SETCHECK, BST_UNCHECKED, 0);
                g_msg = L"Auto-desplazamiento pausado para que puedas ver el paquete";
                UpdateStatus();
            }
            return 0;
        case NM_DBLCLK: FollowStream(SelectedPacket()); return 0;
        case NM_RCLICK: { POINT pt; GetCursorPos(&pt); PacketMenu(pt); return 0; }
        case LVN_ITEMCHANGED: {
            auto* nm = (NMLISTVIEW*)nh;
            if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_SELECTED) && !(nm->uOldState & LVIS_SELECTED)) {
                Packet* p = SelectedPacket();
                if (p != g_selPkt) ShowPacket(p);
            }
            return 0;
        }
        case LVN_ODFINDITEMW: return -1;
        }
        return 0;
    }
    for (int k = 0; k < NTABS; ++k) {
        Table& t = g_tbl[k];
        if (nh->hwndFrom != t.lv) continue;
        switch (nh->code) {
        case LVN_GETDISPINFOW: TableDispInfo(t, (NMLVDISPINFOW*)nh); return 0;
        case NM_CUSTOMDRAW: return TableCustomDraw(t, (NMLVCUSTOMDRAW*)nh);
        case LVN_COLUMNCLICK: OnColumnClick(t, ((NMLISTVIEW*)nh)->iSubItem); return 0;
        case NM_RCLICK: { POINT pt; GetCursorPos(&pt); TableMenu(t, pt); return 0; }
        case NM_DBLCLK:
            if (const Row* r = SelectedRow(t)) { std::wstring f = &t == &ConvT() ? r->extra : L"host:" + r->extra; ShowTab(0); SetFilter(f); }
            return 0;
        case LVN_ODFINDITEMW: return -1;
        }
        return 0;
    }
    return 0;
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_START: ToggleCapture(); break;
    case IDC_CLEAR:
        ClearAll();
        g_fileName.clear();
        g_msg = L"Limpio";
        RefreshAllViews();
        break;
    case IDC_OPEN: OpenPcapDlg(); break;
    case IDC_SAVE: SavePcapDlg(); break;
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_FILTER:
        if (code == EN_CHANGE) { KillTimer(g_hWnd, TIMER_FILTER); SetTimer(g_hWnd, TIMER_FILTER, 300, nullptr); }
        break;
    case IDC_AUTOSCROLL:
        if (code == BN_CLICKED && Checked(g_hAuto) && !g_view.empty()) ListView_EnsureVisible(g_hList, (int)g_view.size() - 1, FALSE);
        break;
    }
    UpdateStatus();
}

static bool PreTranslate(MSG& m) {
    if (m.message == WM_CHAR && m.hwnd == g_hFilter && (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE)) return true;
    if (m.message != WM_KEYDOWN) return false;
    if (GetAncestor(m.hwnd, GA_ROOT) != g_hWnd) {   // ventanas de "seguir flujo"
        if (GetKeyState(VK_CONTROL) < 0 && m.wParam == 'A') { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
        if (m.wParam == VK_ESCAPE) { DestroyWindow(GetAncestor(m.hwnd, GA_ROOT)); return true; }
        return false;
    }
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    WPARAM k = m.wParam;
    if (ctrl && k == 'F') { SetFocus(g_hFilter); SendMessageW(g_hFilter, EM_SETSEL, 0, -1); return true; }
    if (ctrl && k == 'E') { ToggleCapture(); return true; }
    if (ctrl && k == 'S') { SavePcapDlg(); UpdateStatus(); return true; }
    if (ctrl && k == 'O') { OpenPcapDlg(); return true; }
    if (ctrl && k == 'L') { OnCommand(IDC_CLEAR, 0); return true; }
    if (ctrl && k == 'T') { FollowStream(SelectedPacket()); return true; }
    if (m.hwnd == g_hFilter) {
        if (k == VK_RETURN) { ApplyFilterNow(); return true; }
        if (k == VK_ESCAPE) { SetFilter(L""); return true; }
    }
    if (ctrl && k == 'A') {
        wchar_t cls[16] = {};
        GetClassNameW(m.hwnd, cls, 16);
        if (!lstrcmpiW(cls, L"Edit")) { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
    }
    if (m.hwnd == g_hList && ctrl && k == 'C') {
        if (Packet* p = SelectedPacket())
            CopyToClipboard(Fmt(L"%llu\t", (unsigned long long)p->no) + TimeText(p->ft) + L"\t" + p->proc + L"\t" + p->srcS + L"\t" + p->dstS + L"\t" + ProtoText(*p) +
                            Fmt(L"\t%u\t", (unsigned)p->data.size()) + p->info);
        return true;
    }
    if (m.hwnd == g_hList && k == VK_ESCAPE && !g_filter.empty()) { SetFilter(L""); return true; }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SetTimer(h, TIMER_DRAIN, 150, nullptr);
        SetTimer(h, TIMER_UI, 1000, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1000);
        mm->ptMinTrackSize.y = S(640);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_DRAIN) Drain();
        else if (wp == TIMER_FILTER) ApplyFilterNow();
        else if (wp == TIMER_UI) {
            uint64_t bi = g_bytesIn, bo = g_bytesOut, pk = g_pktTotal;
            g_rateIn = (double)(bi - std::min(bi, g_lastIn));
            g_rateOut = (double)(bo - std::min(bo, g_lastOut));
            g_pps = (double)(pk - std::min(pk, g_lastPk));
            g_lastIn = bi;
            g_lastOut = bo;
            g_lastPk = pk;
            g_histIn.pop_front();
            g_histIn.push_back(g_rateIn);
            g_histOut.pop_front();
            g_histOut.push_back(g_rateOut);
            RefreshTable();
            InvalidateRect(g_hDash, nullptr, FALSE);
            UpdateStatus();
        }
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        if ((HWND)lp == g_hDetail || (HWND)lp == g_hHex) {
            SetTextColor((HDC)wp, (HWND)lp == g_hHex ? K_TEXT2 : K_TEXT);
            SetBkColor((HDC)wp, K_INPUT);
            return (LRESULT)g_kInput;
        }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_DESTROY:
        StopCapture();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modo prueba:  Sniffer.exe /selftest informe.txt segundos
//  Captura N segundos, escribe el resumen, guarda informe.txt.pcap y lo
//  vuelve a abrir para comprobar que el .pcap es correcto.
// ---------------------------------------------------------------------
static void SelfTest(const std::wstring& rep, int secs) {
    std::wstring o;
    std::wstring err;
    LoadInterfaces();
    for (auto& ni : g_ifs) o += L"interfaz: " + ni.name + L"  v4=" + ni.v4 + L"  v6=" + ni.v6 + L"\r\n";
    int n = StartCapture(-1, err);
    o += Fmt(L"sockets abiertos=%d  elevado=%d  err=%s\r\n", n, g_elevated ? 1 : 0, err.c_str());
    for (auto& c : g_socks) o += L"  " + c.what + L"\r\n";
    Sleep(secs * 1000);
    StopCapture();
    Sleep(300);
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        for (Packet* p : g_pending) g_packets.push_back(p);
        g_pending.clear();
    }
    uint64_t in = g_bytesIn, out = g_bytesOut;
    o += Fmt(L"paquetes=%llu  entrada=%llu B  salida=%llu B  conversaciones=%llu  dominios=%llu\r\n", (unsigned long long)g_packets.size(),
             (unsigned long long)in, (unsigned long long)out, (unsigned long long)g_flows.size(), (unsigned long long)g_domains.size());
    uint64_t counts[AP_COUNT];
    memcpy(counts, g_apCount, sizeof(counts));
    o += L"protocolos:";
    for (int i = 0; i < AP_COUNT; ++i) if (counts[i]) o += Fmt(L"  %s=%llu", kApName[i], (unsigned long long)counts[i]);
    size_t withProc = 0, v6 = 0;
    for (Packet* p : g_packets) { if (!p->proc.empty()) withProc++; if (p->ipver == 6) v6++; }
    o += Fmt(L"\r\ncon programa=%llu  ipv6=%llu\r\n--- programas (bytes)\r\n", (unsigned long long)withProc, (unsigned long long)v6);
    std::vector<std::pair<std::wstring, uint64_t>> pb(g_procBytes.begin(), g_procBytes.end());
    std::sort(pb.begin(), pb.end(), [](auto& a, auto& b) { return a.second > b.second; });
    for (size_t i = 0; i < pb.size() && i < 12; ++i) o += Fmt(L"  %-28s %llu\r\n", pb[i].first.c_str(), (unsigned long long)pb[i].second);
    o += L"--- dominios\r\n";
    for (auto& kv : g_domains) {
        std::wstring ips;
        for (auto& ip : kv.second.ips) ips += ip + L" ";
        o += L"  " + kv.second.name + L"  [" + kv.second.source + L"]  " + kv.second.proc + L"  " + ips + L"\r\n";
    }
    o += L"--- filtros\r\n";
    for (const wchar_t* f : { L"dns", L"tls", L"tcp", L"udp", L"icmp", L"salida", L"entrada", L"port:443", L"proc:chrome", L"!tcp", L"dns|tls", L"len:>1000", L"ipv6", L"tcp syn", L"host:google" }) {
        std::wstring e;
        if (!ParseFilter(f, g_filter, e)) { o += std::wstring(L"  ") + f + L"  ERROR " + e + L"\r\n"; continue; }
        size_t c = 0;
        {
            std::lock_guard<std::mutex> l(g_dataMx);
            for (Packet* p : g_packets) if (PacketMatches(*p)) c++;
        }
        o += Fmt(L"  %-14s %llu\r\n", f, (unsigned long long)c);
    }
    g_filter.clear();
    o += L"--- primeros paquetes\r\n";
    for (size_t i = 0; i < g_packets.size() && i < 60; ++i) {
        Packet* p = g_packets[i];
        o += Fmt(L"%5llu %s %-16s %-44s %-44s %-6s %5u  ", (unsigned long long)p->no, TimeText(p->ft).c_str(), p->proc.c_str(), p->srcS.c_str(), p->dstS.c_str(),
                 ProtoText(*p).c_str(), (unsigned)p->data.size()) + p->info + L"\r\n";
    }
    o += L"--- detalle del primer paquete TLS/DNS\r\n";
    for (Packet* p : g_packets)
        if ((p->ap == AP_TLS && !p->host.empty()) || p->ap == AP_DNS) { o += DescribePacket(*p, L"") + HexDump(p->data, 128); break; }
    // pcap: guardar y volver a abrir
    std::wstring pcap = rep + L".pcap";
    std::vector<Packet*> saved = g_packets;
    bool sv = SavePcap(pcap, saved);
    std::vector<std::wstring> before;
    for (Packet* p : saved) before.push_back(p->srcS + L">" + p->dstS + L" " + ProtoText(*p) + L" " + std::to_wstring(p->data.size()) + L" " + p->info);
    ClearAll();
    size_t cnt = 0;
    bool ld = LoadPcap(pcap, err, cnt);
    size_t same = 0;
    for (size_t i = 0; i < before.size() && i < g_packets.size(); ++i) {
        Packet* p = g_packets[i];
        if (before[i] == p->srcS + L">" + p->dstS + L" " + ProtoText(*p) + L" " + std::to_wstring(p->data.size()) + L" " + p->info) same++;
    }
    o += Fmt(L"--- pcap guardado=%d recargado=%d paquetes=%llu iguales=%llu de %llu  %s\r\n", sv ? 1 : 0, ld ? 1 : 0, (unsigned long long)cnt, (unsigned long long)same,
             (unsigned long long)before.size(), err.c_str());
    std::string u = "\xEF\xBB\xBF" + WToUtf8(o);
    HANDLE f = CreateFileW(rep.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(26);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hFontMono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 4 && EqualsI(argv[1], L"/selftest")) {
            SelfTest(argv[2], std::max(1, _wtoi(argv[3])));
            ExitProcess(0);
        }
        if (argv) LocalFree(argv);
    }

    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"SnifferMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpfnWndProc = DashProc;
    dc.lpszClassName = L"SnifferDash";
    RegisterClassExW(&dc);
    WNDCLASSEXW fc = wc;
    fc.lpfnWndProc = FollowProc;
    fc.lpszClassName = L"SnifferFollow";
    RegisterClassExW(&fc);

    std::wstring title = L"Sniffer \u2014 captura de tr\u00e1fico";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1360), (int)(wa.right - wa.left)), ht = std::min(S(880), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    if (g_elevated) ToggleCapture();   // empieza a capturar solo
    UpdateStatus();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslate(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ExitProcess((UINT)msg.wParam);
}
