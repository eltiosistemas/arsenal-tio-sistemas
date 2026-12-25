// =====================================================================
//  Compresor - Comprimir a ZIP o RAR (y extraer) con interfaz oscura
//  Created by @tio.sistemas (TikTok)
//
//  - ZIP con motor propio (deflate en paralelo, ZIP64, AES-256 con contraseña).
//  - RAR usando Rar.exe de WinRAR (partes, sólido, registro de recuperación).
//  - Extraer ZIP / RAR / 7z / TAR con UnRAR.exe o tar.exe de Windows.
//  - Arrastrar y soltar, prueba de integridad al terminar.
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "tabla.h"
#include "zip.h"

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_ADDFILES = 101, IDC_ADDDIR, IDC_REMOVE, IDC_CLEAR, IDC_EXTRACT,
    IDC_FORMAT, IDC_LEVEL, IDC_PWD, IDC_SHOWPWD, IDC_ENCNAMES, IDC_SPLIT, IDC_SOLID, IDC_RR, IDC_TEST, IDC_OPEN,
    IDC_OUT, IDC_BROWSE, IDC_GO, IDC_DASH, IDC_PROG, IDC_STATUS, IDC_LIST0 = 200,
    IDC_LBL0 = 300,
};
enum { IDM_REMOVE = 1000, IDM_OPENLOC, IDM_COPYPATH, IDM_SELALL };
enum { TIMER_UI = 1 };
enum { F_ZIP = 0, F_RAR = 1 };
enum { J_ZIP = 0, J_RAR, J_EXTRACT };

static HWND g_hDash, g_hProg, g_hStatus;
static HWND g_hAddFiles, g_hAddDir, g_hRemove, g_hClear, g_hExtract;
static HWND g_hFormat, g_hLevel, g_hPwd, g_hShowPwd, g_hEncNames, g_hSplit, g_hSolid, g_hRR, g_hTest, g_hOpen, g_hOut, g_hBrowse, g_hGo;
static HWND g_hFmtInfo;
static std::vector<HWND> g_labels;
static HFONT g_hFontBig;
static RECT g_optRect;
static std::wstring g_rarExe, g_unrarExe, g_rarVer;
static bool g_outAuto = true, g_settingOut = false;
static std::wstring g_msg;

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
static double NiceCeil(double v) {
    if (v <= 1) return 1;
    double unit = 1;
    while (v / unit >= 1024.0) unit *= 1024.0;
    double m = v / unit, p = std::pow(10.0, std::floor(std::log10(m))), r = m / p;
    double n = (r <= 1 ? 1 : r <= 2 ? 2 : r <= 5 ? 5 : 10) * p;
    return n >= 1024.0 ? unit * 1024.0 : n * unit;
}
static void DrawGraph(HDC dc, RECT r, const std::deque<double>& a, double maxV, COLORREF ca, COLORREF fill) {
    if (r.right - r.left < 20 || r.bottom - r.top < 12) return;
    FillAlpha(dc, r, RGB(6, 8, 12), 170);
    HPEN grid = CreatePen(PS_SOLID, 1, RGB(38, 46, 60));
    HGDIOBJ op = SelectObject(dc, grid);
    for (int k = 1; k < 3; ++k) { int y = r.top + (r.bottom - r.top) * k / 3; MoveToEx(dc, r.left, y, nullptr); LineTo(dc, r.right, y); }
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2);
    for (int i = 0; i < n; ++i)
        pa[i] = { r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1)),
                  r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    HBRUSH fb = CreateSolidBrush(fill);
    HGDIOBJ ob = SelectObject(dc, fb);
    SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, pa.data(), n + 2);
    SelectObject(dc, ob);
    DeleteObject(fb);
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    SelectObject(dc, op);
    DeleteObject(grid);
    DeleteObject(pA);
    Frame(dc, r, RGB(44, 52, 66));
}
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol = K_ACCENT) {
    FillAlpha(dc, r, RGB(10, 12, 18), 210);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, tcol);
    TextAt(dc, r.left + S(12), r.top + S(7), title, tcol, g_hFontBold);
    return { r.left + S(12), r.top + S(7) + FontH(dc, g_hFontBold) + S(2), r.right - S(10), r.bottom - S(6) };
}
static std::wstring TimeText(double s) {
    if (s < 0 || s > 360000) return L"--:--";
    int t = (int)(s + 0.5);
    return t >= 3600 ? Fmt(L"%d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60) : Fmt(L"%02d:%02d", t / 60, t % 60);
}

// ---------------------------------------------------------------------
//  Elementos agregados
// ---------------------------------------------------------------------
struct Item {
    std::wstring path;
    bool dir = false;
    uint64_t size = 0;
    int files = 0, dirs = 0, pre = 0;
    std::vector<Entry> entries;
};
static std::vector<Item> g_items;
static int g_scanning = 0;

static void FillEntry(Entry& e, const WIN32_FIND_DATAW& fd) {
    e.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    e.attrs = fd.dwFileAttributes;
    e.ctime = fd.ftCreationTime;
    e.atime = fd.ftLastAccessTime;
    e.mtime = fd.ftLastWriteTime;
}

static void ScanDir(Item& it, const std::wstring& dir, const std::wstring& prefix) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        Entry e;
        e.full = dir + L"\\" + fd.cFileName;
        e.name = prefix + fd.cFileName;
        FillEntry(e, fd);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            e.dir = true;
            e.size = 0;
            e.name += L"/";
            it.entries.push_back(e);
            it.dirs++;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))   // no seguir enlaces (evita bucles)
                ScanDir(it, e.full, e.name);
        } else {
            it.entries.push_back(e);
            it.files++;
            it.size += e.size;
            if (IsPrecompressed(e.name)) it.pre++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static Item ScanPath(std::wstring path) {
    Item it;
    {
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(path.c_str(), &fd);
        DWORD a = GetFileAttributesW(path.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) { if (h != INVALID_HANDLE_VALUE) FindClose(h); return it; }
        it.path = path;
        it.dir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
        std::wstring base = FileNameOf(path);
        if (base.empty()) base = path.substr(0, 1);   // raíz de una unidad
        if (it.dir) {
            Entry e;
            e.full = path;
            e.name = base + L"/";
            e.dir = true;
            if (h != INVALID_HANDLE_VALUE) FillEntry(e, fd);
            e.size = 0;
            it.entries.push_back(e);
            ScanDir(it, path, base + L"/");
        } else if (h != INVALID_HANDLE_VALUE) {
            Entry e;
            e.full = path;
            e.name = base;
            FillEntry(e, fd);
            it.entries.push_back(e);
            it.files = 1;
            it.size = e.size;
            it.pre = IsPrecompressed(base) ? 1 : 0;
        }
        if (h != INVALID_HANDLE_VALUE) FindClose(h);
    }
    return it;
}

static DWORD WINAPI ScanThread(void* p) {
    auto* paths = (std::vector<std::wstring>*)p;
    auto* out = new std::vector<Item>();
    for (auto& path : *paths) {
        Item it = ScanPath(path);
        if (!it.path.empty()) out->push_back(std::move(it));
    }
    delete paths;
    PostMessageW(g_hWnd, WM_APP_SCANNED, 0, (LPARAM)out);
    return 0;
}

static void AddPaths(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;
    g_scanning++;
    g_msg = L"Leyendo carpetas...";
    CloseHandle(CreateThread(nullptr, 0, ScanThread, new std::vector<std::wstring>(paths), 0, nullptr));
}

static void Totals(uint64_t& size, int& files, int& dirs) {
    size = 0; files = dirs = 0;
    for (auto& i : g_items) { size += i.size; files += i.files; dirs += i.dirs + (i.dir ? 1 : 0); }
}

// ---------------------------------------------------------------------
//  Trabajo en segundo plano
// ---------------------------------------------------------------------
struct Job {
    int kind = J_ZIP;
    ZipJob zip;
    std::wstring out, archive, dest;
    std::vector<std::wstring> tops;      // RAR: rutas de primer nivel
    std::wstring pwd;
    int level = 2, splitMB = 0;
    bool encNames = false, solid = false, rr = false, test = true, openAfter = true;
    uint64_t total = 0;
    std::atomic<int> pct{ -1 };
    std::atomic<bool> cancel{ false };
    std::atomic<int> phase{ 0 };         // 0 trabajando, 1 probando
    ULONGLONG start = 0;
    // resultado
    bool ok = false;
    std::wstring error, testMsg;
    uint64_t outBytes = 0;
    double secs = 0;
    int skipped = 0;
};
static Job* g_job = nullptr;
static std::atomic<HANDLE> g_toolProc{ nullptr };

struct LastResult { std::wstring line1, line2; COLORREF col = K_DIM; bool any = false; };
static LastResult g_last;

// Comillas para la línea de comandos de Windows (reglas de CommandLineToArgvW)
static std::wstring QuoteArg(const std::wstring& a) {
    std::wstring r = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { bs++; continue; }
        if (c == L'"') { r.append(bs * 2 + 1, L'\\'); r += L'"'; bs = 0; continue; }
        r.append(bs, L'\\');
        bs = 0;
        r += c;
    }
    r.append(bs * 2, L'\\');
    return r + L"\"";
}

static std::wstring ShortPath(const std::wstring& p) {
    wchar_t b[MAX_PATH * 2];
    DWORD n = GetShortPathNameW(p.c_str(), b, MAX_PATH * 2);
    return (n && n < MAX_PATH * 2) ? std::wstring(b, n) : p;
}

// Ejecuta una herramienta de consola sin ventana; lee su salida y saca el último "NN%"
static int RunTool(const std::wstring& exe, const std::wstring& args, bool nulOut, Job* j, std::string* text) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = nulOut ? nul : wr;
    si.hStdError = wr;
    std::wstring cmd = QuoteArg(exe) + L" " + args;
    PROCESS_INFORMATION pi = {};
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return -1; }
    g_toolProc = pi.hProcess;
    std::string acc;
    char buf[8192];
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail) {
            DWORD r = 0;
            if (!ReadFile(rd, buf, std::min<DWORD>(avail, sizeof(buf)), &r, nullptr) || !r) break;
            acc.append(buf, r);
            for (size_t i = acc.size(); i-- > 0 && i + 400 > acc.size();) {   // último porcentaje
                if (acc[i] != '%') continue;
                size_t k = i;
                while (k > 0 && acc[k - 1] >= '0' && acc[k - 1] <= '9') k--;
                if (k < i && i - k <= 3 && j) { j->pct = atoi(acc.c_str() + k); }
                break;
            }
            if (acc.size() > 256 * 1024) acc.erase(0, acc.size() - 64 * 1024);
        } else if (WaitForSingleObject(pi.hProcess, 60) == WAIT_OBJECT_0) {
            DWORD more = 0;
            if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &more, nullptr) || !more) break;
        }
        if (j && j->cancel) TerminateProcess(pi.hProcess, 255);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    g_toolProc = nullptr;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    if (text) *text = acc;
    return (int)code;
}

static const wchar_t* RarExitText(int c) {
    switch (c) {
    case 1: return L"aviso: algunos archivos no se pudieron leer";
    case 2: return L"error grave";
    case 3: return L"datos da\u00f1ados (CRC)";
    case 4: return L"el archivo est\u00e1 bloqueado";
    case 5: return L"no se pudo escribir (\u00bfdisco lleno?)";
    case 6: return L"no se pudo abrir un archivo";
    case 7: return L"opciones incorrectas";
    case 8: return L"sin memoria suficiente";
    case 9: return L"no se pudo crear el archivo";
    case 10: return L"no hab\u00eda archivos que comprimir";
    case 11: return L"contrase\u00f1a incorrecta";
    case 255: return L"cancelado";
    }
    return L"error desconocido";
}

static std::wstring TarPath() { return WinDir() + L"\\System32\\tar.exe"; }

static std::wstring g_winrarGui;   // WinRAR.exe (abre ZIP/7z con contraseñas con acentos; tar.exe no)
static bool IsAscii(const std::wstring& s) {
    for (wchar_t c : s) if (c > 127) return false;
    return true;
}

static uint64_t FileSize(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

// Todos los .rar que creó (con partes: nombre.part1.rar, nombre.part2.rar...)
static uint64_t RarOutputSize(const std::wstring& out, ULONGLONG startTick, int* parts) {
    std::wstring dir = DirOf(out), base = FileNameOf(out);
    std::wstring stem = base.size() > 4 && EqualsI(base.substr(base.size() - 4), L".rar") ? base.substr(0, base.size() - 4) : base;
    uint64_t total = 0;
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\" + stem + L"*.rar").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring nm = fd.cFileName;
            if (!EqualsI(nm, base) && !StartsWithI(nm, stem + L".part")) continue;
            total += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            n++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    (void)startTick;
    if (parts) *parts = n;
    return total;
}

static DWORD WINAPI JobThread(void* p) {
    Job* j = (Job*)p;
    j->start = GetTickCount64();
    if (j->kind == J_ZIP) {
        j->zip.cancel = false;
        j->ok = RunZip(j->zip);
        j->error = j->zip.error;
        j->skipped = (int)j->zip.skipped.size();
        if (j->zip.cancel) { j->cancel = true; j->ok = false; }
        if (j->ok) {
            j->outBytes = FileSize(j->out);
            if (j->test && !j->cancel) {
                j->phase = 1;
                std::string t;
                if (IsAscii(j->pwd)) {
                    std::wstring args = L"-xOf " + QuoteArg(ShortPath(j->out));
                    if (!j->pwd.empty()) args += L" --passphrase " + QuoteArg(j->pwd);
                    int c = RunTool(TarPath(), args, true, j, &t);
                    if (c == 0) j->testMsg = L"Prueba: OK, todos los archivos se leen bien";
                    else if (c < 0) j->testMsg = L"Prueba: no se pudo ejecutar tar.exe";
                    else j->testMsg = L"Prueba: \u00a1ERROR! " + Utf8ToW(t.substr(0, 200));
                } else if (!g_winrarGui.empty()) {
                    int c = RunTool(g_winrarGui, L"t -ibck -inul -p" + QuoteArg(j->pwd) + L" " + QuoteArg(j->out), true, j, &t);
                    j->testMsg = c == 0 ? L"Prueba: OK (comprobado con WinRAR)" : Fmt(L"Prueba: \u00a1ERROR! WinRAR devolvi\u00f3 %d", c);
                } else j->testMsg = L"Prueba omitida: tar.exe no acepta contrase\u00f1as con acentos o \u00f1";
            }
        }
    } else if (j->kind == J_RAR) {
        std::wstring list = ExpandEnv(L"%TEMP%") + L"\\compresor_lista_" + Fmt(L"%u", GetCurrentProcessId()) + L".txt";
        std::wstring lt;
        for (auto& t : j->tops) lt += t + L"\r\n";
        std::string u = WToUtf8(lt);
        HANDLE f = CreateFileW(list.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
        static const wchar_t* lv[] = { L"-m0", L"-m1", L"-m3", L"-m5 -md128m" };
        std::wstring args = L"a -ep1 -r -ma5 -y -scfl ";
        args += lv[std::max(0, std::min(3, j->level))];
        if (!j->pwd.empty()) args += (j->encNames ? L" -hp" : L" -p") + QuoteArg(j->pwd);
        if (j->splitMB > 0) args += Fmt(L" -v%dm", j->splitMB);
        if (j->solid) args += L" -s";
        if (j->rr) args += L" -rr3%";
        if (j->test) args += L" -t";
        args += L" -- " + QuoteArg(j->out) + L" @" + QuoteArg(list);
        std::string t;
        int c = RunTool(g_rarExe, args, false, j, &t);
        DeleteFileW(list.c_str());
        int parts = 0;
        j->outBytes = RarOutputSize(j->out, j->start, &parts);
        if (j->cancel) j->ok = false;
        else if (c == 0 || c == 1) {
            j->ok = true;
            if (c == 1) j->error = RarExitText(1);
            if (j->test) j->testMsg = L"Prueba: OK, WinRAR comprob\u00f3 el archivo";
            if (parts > 1) j->testMsg += Fmt(L"  \u00b7  %d partes", parts);
        } else {
            j->ok = false;
            j->error = c < 0 ? L"No se pudo ejecutar Rar.exe" : Fmt(L"WinRAR termin\u00f3 con error %d: %s", c, RarExitText(c));
        }
    } else {   // extraer
        std::wstring ext = Lower(j->archive.substr(j->archive.find_last_of(L'.') == std::wstring::npos ? j->archive.size() : j->archive.find_last_of(L'.')));
        CreateDirectoryW(j->dest.c_str(), nullptr);
        std::string t;
        int c;
        bool rar = ext == L".rar" && !g_unrarExe.empty();
        if (rar) {
            std::wstring args = L"x -y -o+ " + (j->pwd.empty() ? std::wstring(L"-p-") : L"-p" + QuoteArg(j->pwd)) + L" -- " + QuoteArg(j->archive) + L" " +
                                QuoteArg(j->dest + L"\\");
            c = RunTool(g_unrarExe, args, false, j, &t);
        } else if (!IsAscii(j->pwd) && !g_winrarGui.empty()) {
            rar = true;   // mismos códigos de salida que UnRAR
            c = RunTool(g_winrarGui, L"x -ibck -inul -y -o+ -p" + QuoteArg(j->pwd) + L" " + QuoteArg(j->archive) + L" " + QuoteArg(j->dest + L"\\"),
                        true, j, &t);
        } else {
            std::wstring args = L"-xf " + QuoteArg(ShortPath(j->archive)) + L" -C " + QuoteArg(ShortPath(j->dest));
            if (!j->pwd.empty()) args += L" --passphrase " + QuoteArg(j->pwd);
            c = RunTool(TarPath(), args, false, j, &t);
        }
        if (j->cancel) j->ok = false;
        else if (c == 0) j->ok = true;
        else {
            j->ok = false;
            std::string low = t;
            for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
            if ((rar && c == 11) || low.find("passphrase") != std::string::npos || low.find("password") != std::string::npos ||
                low.find("contrase") != std::string::npos)
                j->error = L"Tiene contrase\u00f1a (o es incorrecta): escr\u00edbela en el campo Contrase\u00f1a y vuelve a extraer.";
            else j->error = rar ? Fmt(L"UnRAR termin\u00f3 con error %d: %s", c, RarExitText(c))
                                : L"tar.exe no pudo extraerlo: " + Utf8ToW(t.substr(0, 220));
        }
    }
    j->secs = (GetTickCount64() - j->start) / 1000.0;
    PostMessageW(g_hWnd, WM_APP_DONE, 0, (LPARAM)j);
    return 0;
}

// ---------------------------------------------------------------------
//  Progreso y velocidad
// ---------------------------------------------------------------------
static std::deque<double> g_speedHist(60, 0.0);
static double g_speed = 0;
static uint64_t g_lastDone = 0;
static ULONGLONG g_lastTick = 0;
static int g_pulse = 0, g_tick = 0;

static uint64_t JobDone() {
    if (!g_job) return 0;
    if (g_job->kind == J_ZIP) return g_job->zip.done;
    int p = g_job->pct;
    return p < 0 ? 0 : (uint64_t)((double)g_job->total * p / 100.0);
}

static double JobFrac() {
    if (!g_job) return 0;
    if (g_job->phase == 1) return 1;
    if (g_job->kind == J_EXTRACT) return g_job->pct < 0 ? -1 : g_job->pct / 100.0;
    return g_job->total ? std::min(1.0, (double)JobDone() / g_job->total) : (g_job->pct >= 0 ? g_job->pct / 100.0 : 0);
}

static void SampleSpeed() {
    ULONGLONG now = GetTickCount64();
    uint64_t d = JobDone();
    if (g_job && g_lastTick && now > g_lastTick && d >= g_lastDone) {
        double inst = (d - g_lastDone) * 1000.0 / (now - g_lastTick);
        g_speed = g_speed <= 0 ? inst : g_speed * 0.7 + inst * 0.3;
    } else if (!g_job) g_speed = 0;
    g_lastDone = d;
    g_lastTick = now;
    g_speedHist.pop_front();
    g_speedHist.push_back(g_job ? g_speed : 0);
    g_pulse++;
}

// ---------------------------------------------------------------------
//  Panel de tarjetas
// ---------------------------------------------------------------------
static int CurFormat() { return (int)SendMessageW(g_hFormat, CB_GETCURSEL, 0, 0); }

static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    SetBkMode(dc, TRANSPARENT);
    uint64_t size; int files, dirs;
    Totals(size, files, dirs);
    int gap = S(8), x = 0;
    auto next = [&](int w) { RECT r = { x, 0, x + w, H }; x += w + gap; return r; };
    {
        RECT c = Card(dc, next(S(250)), L"A COMPRIMIR", K_CYAN);
        TextAt(dc, c.left, c.top, FormatBytes((double)size), K_CYAN, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, Fmt(L"%d archivos  \u00b7  %d carpetas", files, dirs), K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        int pre = 0;
        for (auto& i : g_items) pre += i.pre;
        TextAt(dc, c.left, y, g_scanning ? std::wstring(L"leyendo carpetas...") : pre ? Fmt(L"%d ya comprimidos (jpg, mp4, zip...)", pre) : std::wstring(L"\u00a0"),
               g_scanning ? K_YELLOW : K_DIM, g_hFontSmall);
    }
    {
        RECT c = Card(dc, next(S(270)), L"RESULTADO", K_GREEN);
        uint64_t outB = 0, inB = 0;
        if (g_job && g_job->kind == J_ZIP) { outB = g_job->zip.written; inB = g_job->zip.done; }
        else if (g_last.any && g_job == nullptr) { /* se muestra abajo */ }
        static uint64_t lastOut = 0, lastIn = 0;
        if (g_job && g_job->kind == J_ZIP) { lastOut = outB; lastIn = inB; }
        std::wstring big = L"\u2014", sub = L"pulsa COMPRIMIR";
        COLORREF col = K_DIM;
        if (g_job && (lastIn > 0 || lastOut > 0)) {
            big = FormatBytes((double)lastOut);
            double ratio = lastIn ? 100.0 * (1.0 - (double)lastOut / lastIn) : 0;
            sub = ratio > 0 ? Fmt(L"ahorro %.0f %%  (de %s)", ratio, FormatBytes((double)lastIn).c_str()) : L"no se pudo reducir";
            col = K_GREEN;
        }
        if (!g_job && g_last.any) { big = g_last.line1.empty() ? big : big; }
        extern uint64_t g_resIn, g_resOut;
        if (!g_job && g_resIn) {
            big = FormatBytes((double)g_resOut);
            double ratio = 100.0 * (1.0 - (double)g_resOut / g_resIn);
            sub = ratio > 0 ? Fmt(L"ahorro %.0f %%  (de %s)", ratio, FormatBytes((double)g_resIn).c_str()) : L"ocupa lo mismo (ya estaba comprimido)";
            col = K_GREEN;
        }
        TextAt(dc, c.left, c.top, big, col, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, sub, K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, CurFormat() == F_ZIP ? L"formato ZIP" : L"formato RAR (WinRAR)", K_DIM, g_hFontSmall);
    }
    {
        RECT c = Card(dc, next(S(210)), L"TIEMPO", K_YELLOW);
        double el = g_job ? (GetTickCount64() - g_job->start) / 1000.0 : 0;
        extern double g_resSecs;
        if (!g_job) el = g_resSecs;
        TextAt(dc, c.left, c.top, TimeText(el), K_YELLOW, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        std::wstring eta = L"\u00a0";
        if (g_job && g_job->phase == 0 && g_speed > 1 && g_job->total) {
            double left = (double)(g_job->total - std::min(g_job->total, JobDone())) / g_speed;
            eta = L"quedan " + TimeText(left);
        } else if (g_job && g_job->phase == 1) eta = L"probando el archivo...";
        TextAt(dc, c.left, y, eta, K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, Fmt(L"%d hilos (n\u00facleos)", g_pool.threads), K_DIM, g_hFontSmall);
    }
    {
        RECT r = { x, 0, W, H };
        if (r.right - r.left > S(160)) {
            RECT c = Card(dc, r, L"VELOCIDAD", K_ACCENT);
            TextAt(dc, c.left + S(96), c.top - FontH(dc, g_hFontBold) - S(1), FormatRate(g_job ? g_speed : 0), K_ACCENT, g_hFontBold);
            double mx = 1;
            for (double v : g_speedHist) mx = std::max(mx, v);
            DrawGraph(dc, c, g_speedHist, NiceCeil(mx), K_ACCENT, RGB(52, 30, 74));
        }
    }
}

uint64_t g_resIn = 0, g_resOut = 0;
double g_resSecs = 0;

static LRESULT CALLBACK BufferedProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, void (*paint)(HDC, int, int)) {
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

static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintDash); }

// ---------------------------------------------------------------------
//  Barra de progreso grande
// ---------------------------------------------------------------------
static void PaintProg(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    SetBkMode(dc, TRANSPARENT);
    RECT card = { 0, 0, W, H };
    FillAlpha(dc, card, RGB(10, 12, 18), 230);
    Frame(dc, card, RGB(52, 60, 78));
    int lh = FontH(dc, g_hFontBold);
    RECT bar = { S(12), S(8), W - S(12), S(8) + S(14) };
    FillSolid(dc, bar, RGB(30, 36, 48));
    double f = JobFrac();
    COLORREF col = g_job ? (g_job->kind == J_EXTRACT ? K_CYAN : K_ACCENT) : (g_last.any ? g_last.col : K_DIM);
    if (g_job && f < 0) {   // sin porcentaje: bloque que va y viene
        int w = (bar.right - bar.left) / 5, span = bar.right - bar.left - w;
        int t = g_pulse % 40, xx = t < 20 ? span * t / 20 : span * (40 - t) / 20;
        FillSolid(dc, { bar.left + xx, bar.top, bar.left + xx + w, bar.bottom }, col);
    } else if (g_job || g_last.any) {
        double ff = g_job ? f : 1.0;
        RECT fr = bar;
        fr.right = bar.left + (int)((bar.right - bar.left) * std::max(0.0, std::min(1.0, ff)));
        FillSolid(dc, fr, col);
    }
    int y = bar.bottom + S(6);
    std::wstring l1, l2;
    COLORREF c1 = K_TEXT, c2 = K_DIM;
    if (g_job) {
        const wchar_t* verb = g_job->kind == J_EXTRACT ? L"Extrayendo" : g_job->phase == 1 ? L"Probando" : L"Comprimiendo";
        std::wstring cur;
        if (g_job->kind == J_ZIP && g_job->phase == 0) {
            int ci = g_job->zip.cur;
            if (ci >= 0 && ci < (int)g_job->zip.entries.size()) cur = g_job->zip.entries[ci].name;
        } else if (g_job->kind == J_EXTRACT) cur = FileNameOf(g_job->archive);
        else cur = FileNameOf(g_job->out);
        l1 = std::wstring(verb) + L":  " + cur;
        std::wstring pct = f >= 0 ? Fmt(L"%.0f %%", f * 100) : L"";
        TextIn(dc, { W - S(120), y, W - S(12), y + lh }, pct, col, g_hFontBold, DT_RIGHT);
        if (g_job->kind != J_EXTRACT && g_job->total)
            l2 = FormatBytes((double)JobDone()) + L" de " + FormatBytes((double)g_job->total) + L"   \u00b7   " + FormatRate(g_speed);
        else l2 = L"esto puede tardar seg\u00fan el tama\u00f1o...";
        c1 = K_TEXT;
    } else if (g_last.any) {
        l1 = g_last.line1;
        l2 = g_last.line2;
        c1 = g_last.col;
        c2 = K_TEXT2;
    } else {
        l1 = L"Arrastra archivos o carpetas a la lista, elige ZIP o RAR y pulsa COMPRIMIR.";
        l2 = L"Para descomprimir usa \u00abExtraer un ZIP / RAR...\u00bb arriba a la derecha.";
        c1 = K_TEXT2;
    }
    TextIn(dc, { S(12), y, W - S(130), y + lh }, l1, c1, g_hFontBold);
    y += lh + S(2);
    TextIn(dc, { S(12), y, W - S(12), y + FontH(dc, g_hFontSmall) }, l2, c2, g_hFontSmall);
}

static LRESULT CALLBACK ProgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintProg); }

// ---------------------------------------------------------------------
//  Lista
// ---------------------------------------------------------------------
enum { L_NAME, L_TYPE, L_SIZE, L_CONT, L_NOTE, L_PATH, L_N };

static std::vector<ColDef> ListCols() {
    return { { L"Nombre", 230 }, { L"Tipo", 80 }, { L"Tama\u00f1o", 90, LVCFMT_RIGHT, true }, { L"Contenido", 160 },
             { L"Nota", 210 }, { L"Ubicaci\u00f3n", 360 } };
}

static void RefreshList() {
    std::vector<Row> rows;
    for (auto& it : g_items) {
        RowB b(L_N);
        std::wstring name = FileNameOf(it.path);
        if (name.empty()) name = it.path;
        b.s(L_NAME, (it.dir ? L"\U0001F4C1 " : L"") + name, it.dir ? K_YELLOW : K_TEXT);
        b.s(L_TYPE, it.dir ? L"Carpeta" : L"Archivo", K_TEXT2);
        b.v(L_SIZE, FormatBytes((double)it.size), (double)it.size, K_CYAN);
        b.s(L_CONT, it.dir ? Fmt(L"%d archivos, %d carpetas", it.files, it.dirs) : L"", K_TEXT2);
        std::wstring note;
        COLORREF nc = K_DIM;
        if (!it.dir && it.pre) { note = L"ya comprimido: se guarda tal cual"; nc = K_ORANGE; }
        else if (it.dir && it.pre) note = Fmt(L"%d ya comprimidos (se guardan tal cual)", it.pre);
        else if (it.size == 0 && !it.dir) note = L"vac\u00edo";
        b.s(L_NOTE, note, nc);
        b.s(L_PATH, DirOf(it.path), K_DIM);
        Row r = std::move(b.r);
        r.path = it.path;
        r.key = Lower(it.path);
        rows.push_back(std::move(r));
    }
    SetRows(g_tbl[TAB_FILES], std::move(rows));
    InvalidateRect(g_hDash, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Opciones
// ---------------------------------------------------------------------
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

static void SetOutText(const std::wstring& s) {
    g_settingOut = true;
    SetWindowTextW(g_hOut, s.c_str());
    g_settingOut = false;
}

static std::wstring ExtFor(int fmt) { return fmt == F_RAR ? L".rar" : L".zip"; }

static void AutoOutput() {
    if (!g_outAuto || g_items.empty()) return;
    const Item& f = g_items[0];
    std::wstring dir = DirOf(f.path), base;
    if (g_items.size() == 1) {
        base = FileNameOf(f.path);
        if (!f.dir) { size_t d = base.find_last_of(L'.'); if (d != std::wstring::npos && d > 0) base = base.substr(0, d); }
    } else {
        base = FileNameOf(dir);
        if (base.empty()) base = L"Comprimido";
    }
    if (base.empty()) base = L"Comprimido";
    if (dir.size() == 2) dir += L"\\";
    std::wstring p = dir;
    if (!p.empty() && p.back() != L'\\') p += L"\\";
    SetOutText(p + base + ExtFor(CurFormat()));
}

static void SwapExtension() {
    std::wstring s = GetText(g_hOut);
    if (s.empty()) return;
    size_t d = s.find_last_of(L'.'), sl = s.find_last_of(L'\\');
    if (d != std::wstring::npos && (sl == std::wstring::npos || d > sl)) {
        std::wstring e = Lower(s.substr(d));
        if (e == L".zip" || e == L".rar") s = s.substr(0, d);
    }
    bool was = g_outAuto;
    SetOutText(s + ExtFor(CurFormat()));
    g_outAuto = was;
}

static void UpdateOptionStates() {
    bool busy = g_job != nullptr;
    bool rar = CurFormat() == F_RAR;
    bool pwd = GetWindowTextLengthW(g_hPwd) > 0;
    for (HWND h : { g_hAddFiles, g_hAddDir, g_hRemove, g_hClear, g_hExtract, g_hFormat, g_hLevel, g_hPwd, g_hShowPwd, g_hTest, g_hOpen, g_hOut, g_hBrowse })
        EnableWindow(h, !busy);
    EnableWindow(g_hEncNames, !busy && rar && pwd);
    EnableWindow(g_hSplit, !busy && rar);
    EnableWindow(g_hSolid, !busy && rar);
    EnableWindow(g_hRR, !busy && rar);
    std::wstring info;
    if (rar) {
        info = g_rarExe.empty() ? L"\u26A0 WinRAR no est\u00e1 instalado: el formato RAR necesita Rar.exe."
                                : L"RAR: comprime m\u00e1s, permite partes y registro de recuperaci\u00f3n. Para abrirlo hace falta WinRAR o 7-Zip.";
        if (pwd) info += Checked(g_hEncNames) ? L" Cifrado AES-256, nombres ocultos." : L" Cifrado AES-256.";
    } else {
        info = L"ZIP: lo abre cualquier Windows sin instalar nada.";
        if (pwd) info = L"ZIP con AES-256: el Explorador de Windows no abre ZIP con contrase\u00f1a; usa WinRAR o 7-Zip.";
    }
    SetWindowTextW(g_hFmtInfo, info.c_str());
    SetWindowTextW(g_hGo, busy ? L"CANCELAR" : L"COMPRIMIR");
    InvalidateRect(g_hGo, nullptr, FALSE);
}

static void UpdateStatus() {
    uint64_t size; int files, dirs;
    Totals(size, files, dirs);
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, Fmt(L"%d elementos", (int)g_items.size()));
    set(1, Fmt(L"%d archivos  \u00b7  ", files) + FormatBytes((double)size));
    set(2, g_rarExe.empty() ? L"WinRAR: no instalado (solo ZIP)" : L"WinRAR " + g_rarVer + L" encontrado");
    set(3, g_msg.empty() ? L"Listo" : g_msg);
    set(4, kCredit);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void AddFilesDialog() {
    std::vector<wchar_t> buf(65536, 0);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Todos los archivos\0*.*\0";
    of.lpstrFile = buf.data();
    of.nMaxFile = (DWORD)buf.size();
    of.lpstrTitle = L"Elige los archivos que quieres comprimir";
    of.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return;
    std::vector<std::wstring> paths;
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (!*p) paths.push_back(first);
    else for (; *p; p += wcslen(p) + 1) paths.push_back(first + (first.back() == L'\\' ? L"" : L"\\") + p);
    AddPaths(paths);
}

static bool PickFolder(const wchar_t* title, const std::wstring& start, std::wstring& out) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD opt = 0;
    d->GetOptions(&opt);
    d->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(title);
    if (!start.empty()) {
        IShellItem* si = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); }
    }
    bool ok = false;
    if (SUCCEEDED(d->Show(g_hWnd))) {
        IShellItem* r = nullptr;
        if (SUCCEEDED(d->GetResult(&r))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; }
            r->Release();
        }
    }
    d->Release();
    return ok;
}

static void AddFolderDialog() {
    std::wstring f;
    if (PickFolder(L"Elige la carpeta que quieres comprimir", L"", f)) AddPaths({ f });
}

static void RemoveSelected() {
    const Row* r = SelectedRow(g_tbl[TAB_FILES]);
    if (!r) return;
    std::wstring k = r->key;
    g_items.erase(std::remove_if(g_items.begin(), g_items.end(), [&](const Item& i) { return Lower(i.path) == k; }), g_items.end());
    RefreshList();
    AutoOutput();
    UpdateStatus();
}

static void BrowseOutput() {
    wchar_t file[MAX_PATH * 2] = {};
    lstrcpynW(file, GetText(g_hOut).c_str(), MAX_PATH * 2);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    bool rar = CurFormat() == F_RAR;
    of.lpstrFilter = rar ? L"Archivo RAR (*.rar)\0*.rar\0" : L"Archivo ZIP (*.zip)\0*.zip\0";
    of.lpstrDefExt = rar ? L"rar" : L"zip";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Guardar el archivo comprimido como";
    of.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&of)) { SetOutText(file); g_outAuto = false; }
}

static void StartJob(Job* j) {
    g_job = j;
    g_last = LastResult();
    g_resIn = g_resOut = 0;
    g_speed = 0;
    g_lastDone = 0;
    g_lastTick = 0;
    for (auto& v : g_speedHist) v = 0;
    j->start = GetTickCount64();
    UpdateOptionStates();
    CloseHandle(CreateThread(nullptr, 0, JobThread, j, 0, nullptr));
}

static void Compress() {
    if (g_scanning) { MessageBoxW(g_hWnd, L"Todav\u00eda estoy leyendo las carpetas, espera un segundo.", L"Compresor", MB_ICONINFORMATION); return; }
    if (g_items.empty()) { MessageBoxW(g_hWnd, L"Primero agrega archivos o carpetas (o arr\u00e1stralos a la lista).", L"Compresor", MB_ICONINFORMATION); return; }
    int fmt = CurFormat();
    if (fmt == F_RAR && g_rarExe.empty()) {
        MessageBoxW(g_hWnd, L"Para crear RAR hace falta WinRAR (Rar.exe). Inst\u00e1lalo o elige ZIP.", L"Compresor", MB_ICONWARNING);
        return;
    }
    std::wstring out = TrimSpaces(GetText(g_hOut));
    if (out.empty()) { BrowseOutput(); out = TrimSpaces(GetText(g_hOut)); if (out.empty()) return; }
    std::wstring ext = Lower(out.size() > 4 ? out.substr(out.size() - 4) : L"");
    if (ext != ExtFor(fmt)) { out += ExtFor(fmt); SetOutText(out); }
    std::wstring dir = DirOf(out);
    DWORD da = GetFileAttributesW(dir.c_str());
    if (da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY)) {
        MessageBoxW(g_hWnd, (L"La carpeta de destino no existe:\n" + dir).c_str(), L"Compresor", MB_ICONWARNING);
        return;
    }
    for (auto& it : g_items)
        if (it.dir && (StartsWithI(out, it.path + L"\\"))) {
            MessageBoxW(g_hWnd, L"El archivo de salida est\u00e1 dentro de una carpeta que vas a comprimir. Elige otro lugar en \u00abGuardar como\u00bb.", L"Compresor", MB_ICONWARNING);
            return;
        }
    std::wstring pwd = GetText(g_hPwd);
    if (fmt == F_RAR && pwd.find(L'"') != std::wstring::npos) {
        MessageBoxW(g_hWnd, L"Para RAR la contrase\u00f1a no puede llevar comillas (\").", L"Compresor", MB_ICONWARNING);
        return;
    }
    if (FileExists(out)) {
        if (MessageBoxW(g_hWnd, (L"Ya existe:\n" + out + L"\n\n\u00bfReemplazarlo?").c_str(), L"Compresor", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        if (fmt == F_RAR && !DeleteFileW(out.c_str())) { MessageBoxW(g_hWnd, L"No se pudo borrar el archivo anterior (\u00bfest\u00e1 abierto?).", L"Compresor", MB_ICONERROR); return; }
    }

    Job* j = new Job();
    j->kind = fmt == F_ZIP ? J_ZIP : J_RAR;
    j->out = out;
    j->pwd = pwd;
    j->level = (int)SendMessageW(g_hLevel, CB_GETCURSEL, 0, 0);
    j->test = Checked(g_hTest);
    j->openAfter = Checked(g_hOpen);
    j->encNames = Checked(g_hEncNames);
    j->solid = Checked(g_hSolid);
    j->rr = Checked(g_hRR);
    static const int splits[] = { 0, 100, 700, 1024, 4000 };
    int si = (int)SendMessageW(g_hSplit, CB_GETCURSEL, 0, 0);
    j->splitMB = si >= 0 && si < 5 ? splits[si] : 0;
    uint64_t size; int files, dirs;
    Totals(size, files, dirs);
    j->total = size;
    if (j->kind == J_ZIP) {
        j->zip.out = out;
        j->zip.level = j->level;
        j->zip.password = WToUtf8(pwd);
        j->zip.total = size;
        for (auto& it : g_items) j->zip.entries.insert(j->zip.entries.end(), it.entries.begin(), it.entries.end());
    } else {
        for (auto& it : g_items) j->tops.push_back(it.path);
    }
    g_msg = L"Comprimiendo...";
    StartJob(j);
}

static void Extract() {
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Archivos comprimidos\0*.zip;*.rar;*.7z;*.tar;*.gz;*.tgz;*.bz2;*.xz;*.cab;*.iso\0Todos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Elige el archivo que quieres extraer";
    of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return;
    std::wstring arch = file;
    std::wstring base = FileNameOf(arch);
    size_t d = base.find_last_of(L'.');
    if (d != std::wstring::npos && d > 0) base = base.substr(0, d);
    if (base.size() > 6 && EqualsI(base.substr(base.size() - 6, 5), L".part")) base = base.substr(0, base.size() - 6);   // nombre.part1
    std::wstring where;
    std::wstring title = L"\u00bfD\u00f3nde extraer? Se crear\u00e1 la carpeta \u00ab" + base + L"\u00bb";
    if (!PickFolder(title.c_str(), DirOf(arch), where)) return;
    std::wstring ext = Lower(arch.substr(arch.find_last_of(L'.') == std::wstring::npos ? arch.size() : arch.find_last_of(L'.')));
    if (ext == L".rar" && g_unrarExe.empty())
        MessageBoxW(g_hWnd, L"No est\u00e1 WinRAR: intentar\u00e9 con tar.exe de Windows (abre RAR sin contrase\u00f1a).", L"Compresor", MB_ICONINFORMATION);
    Job* j = new Job();
    j->kind = J_EXTRACT;
    j->archive = arch;
    std::wstring w = where;
    if (!w.empty() && w.back() == L'\\') w.pop_back();
    j->dest = w + L"\\" + base;
    j->pwd = GetText(g_hPwd);
    j->openAfter = Checked(g_hOpen);
    j->total = FileSize(arch);
    g_msg = L"Extrayendo...";
    StartJob(j);
}

static void OnJobDone(Job* j) {
    g_job = nullptr;
    g_last.any = true;
    if (j->kind == J_EXTRACT) {
        if (j->ok) {
            g_last.col = K_GREEN;
            g_last.line1 = L"\u2714 Extra\u00eddo en  " + j->dest;
            g_last.line2 = L"Tard\u00f3 " + TimeText(j->secs) + L"   \u00b7   desde " + FileNameOf(j->archive);
            if (j->openAfter) ShellExecuteW(g_hWnd, L"open", j->dest.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (j->cancel) {
            g_last.col = K_ORANGE; g_last.line1 = L"Extracci\u00f3n cancelada"; g_last.line2 = L"Puede haber quedado a medias en " + j->dest;
        } else {
            g_last.col = K_RED; g_last.line1 = L"\u2716 No se pudo extraer"; g_last.line2 = j->error;
        }
        g_resIn = g_resOut = 0;
    } else {
        g_resSecs = j->secs;
        if (j->ok) {
            g_resIn = j->total;
            g_resOut = j->outBytes;
            double ratio = j->total ? 100.0 * (1.0 - (double)j->outBytes / j->total) : 0;
            bool testBad = j->testMsg.find(L"ERROR") != std::wstring::npos;
            g_last.col = testBad ? K_RED : K_GREEN;
            g_last.line1 = (testBad ? L"\u26A0 " : L"\u2714 ") + FileNameOf(j->out) + L"   " + FormatBytes((double)j->total) + L"  \u2192  " +
                           FormatBytes((double)j->outBytes) + (ratio > 0 ? Fmt(L"   (ahorro %.0f %%)", ratio) : L"") + L"   en " + TimeText(j->secs);
            std::wstring l2 = j->testMsg;
            if (j->skipped) l2 += Fmt(L"   \u00b7   %d archivos no se pudieron leer (estaban bloqueados)", j->skipped);
            if (!j->error.empty()) l2 += L"   \u00b7   " + j->error;
            if (!j->pwd.empty()) l2 += L"   \u00b7   con contrase\u00f1a (AES-256)";
            g_last.line2 = l2.empty() ? DirOf(j->out) : l2;
            if (j->openAfter) OpenInExplorer(j->out);
        } else if (j->cancel) {
            g_resIn = g_resOut = 0;
            g_last.col = K_ORANGE; g_last.line1 = L"Cancelado"; g_last.line2 = L"No se dej\u00f3 ning\u00fan archivo a medias.";
            if (j->kind == J_RAR) RarOutputSize(j->out, 0, nullptr);
        } else {
            g_resIn = g_resOut = 0;
            g_last.col = K_RED; g_last.line1 = L"\u2716 No se pudo comprimir"; g_last.line2 = j->error;
        }
    }
    g_msg = j->ok ? L"Terminado" : j->cancel ? L"Cancelado" : L"Error";
    MessageBeep(j->ok ? MB_OK : MB_ICONEXCLAMATION);
    delete j;
    UpdateOptionStates();
    UpdateStatus();
    InvalidateRect(g_hDash, nullptr, FALSE);
    InvalidateRect(g_hProg, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Controles y distribución
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static HWND Label(const wchar_t* t) {
    HWND h = MakeChild(L"STATIC", t, SS_LEFT | SS_NOPREFIX, IDC_LBL0 + (int)g_labels.size());
    g_labels.push_back(h);
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10), ch = S(30);
    int x = pad, y = pad;
    auto btn = [&](HWND h, int w) { MoveWindow(h, x, y, w, ch, TRUE); x += w + S(8); };
    btn(g_hAddFiles, S(160));
    btn(g_hAddDir, S(160));
    btn(g_hRemove, S(90));
    btn(g_hClear, S(110));
    MoveWindow(g_hExtract, W - pad - S(200), y, S(200), ch, TRUE);
    y += ch + S(8);
    int dashH = S(96);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + S(8);

    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top;
    int progH = S(62);
    int contentH = std::max(S(200), H - sh - pad - progH - S(8) - y);
    int optW = S(340);
    MoveWindow(g_tbl[TAB_FILES].lv, pad, y, W - 3 * pad - optW, contentH, TRUE);
    MoveWindow(g_hProg, pad, y + contentH + S(8), W - 2 * pad, progH, TRUE);

    // Panel de opciones
    int ox = W - pad - optW, ow = optW;
    g_optRect = { ox, y, ox + ow, y + contentH };
    int ix = ox + S(14), iw = ow - S(28), oy = y + S(34), lh = S(18), cH = S(26);
    size_t li = 0;
    auto lab = [&]() { MoveWindow(g_labels[li++], ix, oy, iw, lh, TRUE); oy += lh + S(2); };
    lab(); MoveWindow(g_hFormat, ix, oy, iw, S(200), TRUE); oy += cH + S(4);
    MoveWindow(g_hFmtInfo, ix, oy, iw, S(48), TRUE); oy += S(50);
    lab(); MoveWindow(g_hLevel, ix, oy, iw, S(200), TRUE); oy += cH + S(8);
    lab(); MoveWindow(g_hPwd, ix, oy, iw - S(84), cH, TRUE); MoveWindow(g_hShowPwd, ix + iw - S(78), oy + S(2), S(78), S(22), TRUE); oy += cH + S(4);
    MoveWindow(g_hEncNames, ix, oy, iw, S(22), TRUE); oy += S(26);
    lab(); MoveWindow(g_hSplit, ix, oy, iw, S(200), TRUE); oy += cH + S(6);
    MoveWindow(g_hSolid, ix, oy, iw, S(22), TRUE); oy += S(24);
    MoveWindow(g_hRR, ix, oy, iw, S(22), TRUE); oy += S(24);
    MoveWindow(g_hTest, ix, oy, iw, S(22), TRUE); oy += S(24);
    MoveWindow(g_hOpen, ix, oy, iw, S(22), TRUE); oy += S(28);
    lab(); MoveWindow(g_hOut, ix, oy, iw - S(40), cH, TRUE); MoveWindow(g_hBrowse, ix + iw - S(34), oy, S(34), cH, TRUE); oy += cH + S(10);
    int goH = S(46);
    int goY = std::max(oy, (int)g_optRect.bottom - goH - S(12));
    MoveWindow(g_hGo, ix, goY, iw, goH, TRUE);

    int parts[5];
    parts[0] = S(120);
    parts[1] = parts[0] + S(200);
    parts[2] = parts[1] + S(230);
    parts[3] = std::max(parts[2] + S(100), W - S(240));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

static void CreateControls() {
    g_hAddFiles = MakeChild(L"BUTTON", L"\uFF0B  Agregar archivos", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADDFILES);
    g_hAddDir = MakeChild(L"BUTTON", L"\uFF0B  Agregar carpeta", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADDDIR);
    g_hRemove = MakeChild(L"BUTTON", L"Quitar", BS_PUSHBUTTON | WS_TABSTOP, IDC_REMOVE);
    g_hClear = MakeChild(L"BUTTON", L"Limpiar todo", BS_PUSHBUTTON | WS_TABSTOP, IDC_CLEAR);
    g_hExtract = MakeChild(L"BUTTON", L"Extraer un ZIP / RAR...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXTRACT);

    g_hDash = CreateWindowExW(0, L"CompresorDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hProg = CreateWindowExW(0, L"CompresorProg", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_PROG, g_hInst, nullptr);

    HWND lv = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST0);
    SetWindowTheme(lv, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(lv, K_PANEL, 0, 0);
    g_tbl[TAB_FILES].lv = lv;
    SetColumns(g_tbl[TAB_FILES], ListCols(), -1, true);

    Label(L"Formato");
    g_hFormat = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_FORMAT);
    SendMessageW(g_hFormat, CB_ADDSTRING, 0, (LPARAM)L"ZIP  \u2014  lo abre cualquier Windows");
    SendMessageW(g_hFormat, CB_ADDSTRING, 0, (LPARAM)(g_rarExe.empty() ? L"RAR  \u2014  (WinRAR no instalado)" : L"RAR  \u2014  m\u00e1s compresi\u00f3n (WinRAR)"));
    SendMessageW(g_hFormat, CB_SETCURSEL, 0, 0);
    g_hFmtInfo = MakeChild(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, IDC_LBL0 + 90);
    SendMessageW(g_hFmtInfo, WM_SETFONT, (WPARAM)g_hFontSmall, TRUE);
    Label(L"Nivel de compresi\u00f3n");
    g_hLevel = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_LEVEL);
    for (const wchar_t* s : { L"Sin comprimir (solo juntar, rapid\u00edsimo)", L"R\u00e1pido", L"Normal (recomendado)", L"M\u00e1ximo (m\u00e1s lento, m\u00e1s peque\u00f1o)" })
        SendMessageW(g_hLevel, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hLevel, CB_SETCURSEL, 2, 0);
    Label(L"Contrase\u00f1a (opcional)");
    g_hPwd = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP, IDC_PWD, WS_EX_CLIENTEDGE);
    SendMessageW(g_hPwd, EM_SETCUEBANNER, TRUE, (LPARAM)L"vac\u00edo = sin contrase\u00f1a");
    g_hShowPwd = MakeChild(L"BUTTON", L"Mostrar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SHOWPWD);
    g_hEncNames = MakeChild(L"BUTTON", L"Ocultar tambi\u00e9n los nombres (RAR)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_ENCNAMES);
    Label(L"Dividir en partes (RAR)");
    g_hSplit = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_SPLIT);
    for (const wchar_t* s : { L"No dividir", L"Partes de 100 MB", L"Partes de 700 MB (CD)", L"Partes de 1 GB", L"Partes de 4 GB (USB FAT32)" })
        SendMessageW(g_hSplit, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hSplit, CB_SETCURSEL, 0, 0);
    g_hSolid = MakeChild(L"BUTTON", L"S\u00f3lido: m\u00e1s compresi\u00f3n con muchos archivos (RAR)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SOLID);
    g_hRR = MakeChild(L"BUTTON", L"Registro de recuperaci\u00f3n 3 % (RAR)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_RR);
    g_hTest = MakeChild(L"BUTTON", L"Probar el archivo al terminar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_TEST);
    SendMessageW(g_hTest, BM_SETCHECK, BST_CHECKED, 0);
    g_hOpen = MakeChild(L"BUTTON", L"Abrir la carpeta al terminar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_OPEN);
    SendMessageW(g_hOpen, BM_SETCHECK, BST_CHECKED, 0);
    Label(L"Guardar como");
    g_hOut = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_OUT, WS_EX_CLIENTEDGE);
    SendMessageW(g_hOut, EM_SETCUEBANNER, TRUE, (LPARAM)L"se pone solo al agregar archivos");
    g_hBrowse = MakeChild(L"BUTTON", L"...", BS_PUSHBUTTON | WS_TABSTOP, IDC_BROWSE);
    g_hGo = MakeChild(L"BUTTON", L"COMPRIMIR", BS_OWNERDRAW | WS_TABSTOP, IDC_GO);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd,
                                (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void DrawGoButton(DRAWITEMSTRUCT* di) {
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    bool down = (di->itemState & ODS_SELECTED) != 0;
    bool busy = g_job != nullptr;
    COLORREF base = busy ? RGB(190, 40, 52) : K_ACCENT;
    COLORREF bg = down ? RGB(GetRValue(base) * 3 / 4, GetGValue(base) * 3 / 4, GetBValue(base) * 3 / 4) : base;
    FillSolid(dc, r, K_BG);
    HBRUSH b = CreateSolidBrush(bg);
    HPEN p = CreatePen(PS_SOLID, 1, bg);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(8), S(8));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
    SetBkMode(dc, TRANSPARENT);
    std::wstring t = busy ? L"\u2716  CANCELAR" : L"\u25BC  COMPRIMIR";
    HFONT f = CreateFontW(-S(17), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    TextIn(dc, r, t, RGB(255, 255, 255), f, DT_CENTER);
    DeleteObject(f);
}

static void PaintMain(HDC dc) {
    RECT r = g_optRect;
    if (r.right <= r.left) return;
    FillSolid(dc, r, K_BG);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, K_ACCENT);
    SetBkMode(dc, TRANSPARENT);
    TextAt(dc, r.left + S(14), r.top + S(9), L"OPCIONES", K_ACCENT, g_hFontBold);
}

// Texto de ayuda cuando la lista está vacía
static void DrawEmptyHint(HDC dc, HWND lv) {
    RECT rc;
    GetClientRect(lv, &rc);
    HWND hdr = ListView_GetHeader(lv);
    RECT hr = {};
    if (hdr) GetWindowRect(hdr, &hr);
    rc.top += hr.bottom - hr.top;
    SetBkMode(dc, TRANSPARENT);
    int mid = (rc.top + rc.bottom) / 2;
    HFONT big = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    RECT a = { rc.left, mid - S(30), rc.right, mid };
    TextIn(dc, a, L"Arrastra aqu\u00ed archivos y carpetas", K_TEXT, big, DT_CENTER);
    RECT b = { rc.left, mid + S(2), rc.right, mid + S(26) };
    TextIn(dc, b, L"o usa \u00abAgregar archivos\u00bb / \u00abAgregar carpeta\u00bb", K_TEXT2, g_hFont, DT_CENTER);
    DeleteObject(big);
}

static void ShowContextMenu() {
    const Row* r = SelectedRow(g_tbl[TAB_FILES]);
    if (!r || g_job) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_REMOVE, L"Quitar de la lista\tSupr");
    AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicaci\u00f3n");
    AppendMenuW(m, MF_STRING, IDM_COPYPATH, L"Copiar ruta");
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_ADDFILES: AddFilesDialog(); break;
    case IDC_ADDDIR: AddFolderDialog(); break;
    case IDC_REMOVE: case IDM_REMOVE: RemoveSelected(); break;
    case IDC_CLEAR:
        g_items.clear();
        RefreshList();
        g_outAuto = true;
        SetOutText(L"");
        UpdateStatus();
        break;
    case IDC_EXTRACT: Extract(); break;
    case IDC_FORMAT:
        if (code == CBN_SELCHANGE) {
            if (CurFormat() == F_RAR && g_rarExe.empty()) {
                MessageBoxW(g_hWnd, L"Para crear RAR hace falta WinRAR (Rar.exe), y no est\u00e1 instalado. Se queda en ZIP.", L"Compresor", MB_ICONINFORMATION);
                SendMessageW(g_hFormat, CB_SETCURSEL, F_ZIP, 0);
            }
            SwapExtension();
            UpdateOptionStates();
            InvalidateRect(g_hDash, nullptr, FALSE);
        }
        break;
    case IDC_PWD:
        if (code == EN_CHANGE) UpdateOptionStates();
        break;
    case IDC_SHOWPWD:
        SendMessageW(g_hPwd, EM_SETPASSWORDCHAR, Checked(g_hShowPwd) ? 0 : 0x25CF, 0);
        InvalidateRect(g_hPwd, nullptr, TRUE);
        break;
    case IDC_ENCNAMES: UpdateOptionStates(); break;
    case IDC_OUT:
        if (code == EN_CHANGE && !g_settingOut) g_outAuto = false;
        break;
    case IDC_BROWSE: BrowseOutput(); break;
    case IDC_GO:
        if (g_job) {
            g_job->cancel = true;
            g_job->zip.cancel = true;
            if (HANDLE p = g_toolProc) TerminateProcess(p, 255);
            g_msg = L"Cancelando...";
            UpdateStatus();
        } else Compress();
        break;
    case IDM_OPENLOC: if (const Row* r = SelectedRow(g_tbl[TAB_FILES])) OpenInExplorer(r->path); break;
    case IDM_COPYPATH: if (const Row* r = SelectedRow(g_tbl[TAB_FILES])) CopyToClipboard(r->path); break;
    }
}

static LRESULT OnNotify(NMHDR* nh) {
    if ((int)nh->idFrom != IDC_LIST0) return 0;
    Table& t = g_tbl[TAB_FILES];
    switch (nh->code) {
    case LVN_GETDISPINFOW: TableDispInfo(t, (NMLVDISPINFOW*)nh); return 0;
    case NM_CUSTOMDRAW: {
        auto* cd = (NMLVCUSTOMDRAW*)nh;
        if (cd->nmcd.dwDrawStage == CDDS_POSTPAINT) { if (t.view.empty()) DrawEmptyHint(cd->nmcd.hdc, t.lv); return CDRF_DODEFAULT; }
        LRESULT r = TableCustomDraw(t, cd);
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) r |= CDRF_NOTIFYPOSTPAINT;
        return r;
    }
    case LVN_COLUMNCLICK: OnColumnClick(t, ((NMLISTVIEW*)nh)->iSubItem); return 0;
    case NM_RCLICK: ShowContextMenu(); return 0;
    case NM_DBLCLK: if (const Row* r = SelectedRow(t)) OpenInExplorer(r->path); return 0;
    case LVN_KEYDOWN:
        if (((NMLVKEYDOWN*)nh)->wVKey == VK_DELETE && !g_job) RemoveSelected();
        return 0;
    }
    return 0;
}

static void FindWinRar() {
    std::vector<std::wstring> dirs = { ExpandEnv(L"%ProgramFiles%\\WinRAR"), ExpandEnv(L"%ProgramW6432%\\WinRAR"), ExpandEnv(L"%ProgramFiles(x86)%\\WinRAR") };
    std::wstring ap = ReadRegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\WinRAR.exe", nullptr, KEY_WOW64_64KEY);
    if (!ap.empty()) dirs.insert(dirs.begin(), DirOf(ap));
    for (auto& d : dirs) {
        if (FileExists(d + L"\\Rar.exe")) {
            g_rarExe = d + L"\\Rar.exe";
            if (FileExists(d + L"\\WinRAR.exe")) g_winrarGui = d + L"\\WinRAR.exe";
            if (FileExists(d + L"\\UnRAR.exe")) g_unrarExe = d + L"\\UnRAR.exe";
            DWORD hnd = 0, sz = GetFileVersionInfoSizeW(g_rarExe.c_str(), &hnd);
            if (sz) {
                std::vector<BYTE> v(sz);
                VS_FIXEDFILEINFO* fi = nullptr;
                UINT len = 0;
                if (GetFileVersionInfoW(g_rarExe.c_str(), 0, sz, v.data()) && VerQueryValueW(v.data(), L"\\", (void**)&fi, &len) && fi)
                    g_rarVer = Fmt(L"%u.%02u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS));
            }
            return;
        }
    }
    if (g_unrarExe.empty())
        for (auto& d : dirs) if (FileExists(d + L"\\UnRAR.exe")) { g_unrarExe = d + L"\\UnRAR.exe"; break; }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        // Permite soltar archivos aunque el programa corra como administrador
        ChangeWindowMessageFilterEx(h, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
        ChangeWindowMessageFilterEx(h, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
        ChangeWindowMessageFilterEx(h, 0x0049, MSGFLT_ALLOW, nullptr);
        UpdateOptionStates();
        UpdateStatus();
        RefreshList();
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        std::vector<std::wstring> args;
        for (int i = 1; argv && i < argc; ++i) args.push_back(argv[i]);
        if (argv) LocalFree(argv);
        AddPaths(args);
        SetTimer(h, TIMER_UI, 250, nullptr);
        return 0;
    }
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1000);
        mm->ptMinTrackSize.y = S(760);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintMain(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        SampleSpeed();
        if (g_job) { InvalidateRect(g_hDash, nullptr, FALSE); InvalidateRect(g_hProg, nullptr, FALSE); }
        else if (g_tick++ % 4 == 0) InvalidateRect(g_hDash, nullptr, FALSE);
        return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> paths;
        for (UINT i = 0; i < n; ++i) {
            wchar_t b[MAX_PATH * 4];
            if (DragQueryFileW(d, i, b, MAX_PATH * 4)) paths.push_back(b);
        }
        DragFinish(d);
        if (!g_job) AddPaths(paths);
        return 0;
    }
    case WM_APP_SCANNED: {
        auto* v = (std::vector<Item>*)lp;
        for (auto& it : *v) {
            bool dup = false;
            for (auto& e : g_items) if (EqualsI(e.path, it.path)) dup = true;
            if (!dup) g_items.push_back(std::move(it));
        }
        delete v;
        g_scanning--;
        g_msg = g_scanning ? L"Leyendo carpetas..." : L"Listo";
        RefreshList();
        AutoOutput();
        UpdateStatus();
        return 0;
    }
    case WM_APP_DONE: OnJobDone((Job*)lp); return 0;
    case WM_DRAWITEM:
        if (wp == IDC_GO) { DrawGoButton((DRAWITEMSTRUCT*)lp); return TRUE; }
        break;
    case WM_CTLCOLORSTATIC: {
        LRESULT r = DarkCtlColor(msg, wp, lp);
        if ((HWND)lp == g_hFmtInfo) SetTextColor((HDC)wp, K_DIM);
        return r;
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_CONTEXTMENU: return DefWindowProcW(h, msg, wp, lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_CLOSE:
        if (g_job) {
            if (MessageBoxW(h, L"Hay un trabajo en marcha. \u00bfCancelarlo y salir?", L"Compresor", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            g_job->cancel = true;
            g_job->zip.cancel = true;
            if (HANDLE p = g_toolProc) TerminateProcess(p, 255);
            Sleep(300);
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_UI);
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
    g_elevated = IsElevated();
    DeflateInit();
    PoolInit();
    FindWinRar();

    // Modo sin ventana (para scripts):  Compresor.exe /zip salida.zip nivel(0-3) contraseña|- ruta1 [ruta2...]
    // Código de salida: 0 bien, 1 error, 2 bien pero con archivos que no se pudieron leer.
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 6 && EqualsI(argv[1], L"/zip")) {
            auto fullPath = [](const wchar_t* p) {
                wchar_t b[MAX_PATH * 4];
                DWORD n = GetFullPathNameW(p, MAX_PATH * 4, b, nullptr);
                return (n && n < MAX_PATH * 4) ? std::wstring(b, n) : std::wstring(p);
            };
            ZipJob* zj = new ZipJob();
            zj->out = fullPath(argv[2]);
            zj->level = std::max(0, std::min(3, _wtoi(argv[3])));
            if (wcscmp(argv[4], L"-") != 0) zj->password = WToUtf8(argv[4]);
            for (int i = 5; i < argc; ++i) {
                Item it = ScanPath(fullPath(argv[i]));
                zj->total += it.size;
                zj->entries.insert(zj->entries.end(), it.entries.begin(), it.entries.end());
            }
            LocalFree(argv);
            bool ok = RunZip(*zj);
            return ok ? (zj->skipped.empty() ? 0 : 2) : 1;
        }
        if (argv) LocalFree(argv);
    }

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(28);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);

    DarkInit();
    LoadWallpaper();
    HICON iconBig = LoadAppIcon(GetSystemMetrics(SM_CXICON)), iconSmall = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"CompresorMain";
    wc.hIcon = iconBig;
    wc.hIconSm = iconSmall;
    RegisterClassExW(&wc);
    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpfnWndProc = DashProc;
    dc.lpszClassName = L"CompresorDash";
    RegisterClassExW(&dc);
    dc.lpfnWndProc = ProgProc;
    dc.lpszClassName = L"CompresorProg";
    RegisterClassExW(&dc);

    std::wstring title = L"Compresor \u2014 ZIP y RAR";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;
    int w = S(1240), ht = S(820);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left));
    ht = std::min(ht, (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}
