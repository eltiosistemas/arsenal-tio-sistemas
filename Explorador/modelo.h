// =====================================================================
//  modelo.h - Elementos de una carpeta, orden, formato y búsqueda
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <shlwapi.h>
#include <thread>
#include <mutex>
#include <functional>
#include <condition_variable>

struct Item {
    std::wstring name;     // lo que se ve
    std::wstring path;     // ruta completa
    DWORD attr = 0;
    uint64_t size = 0;
    uint64_t mtime = 0;    // FILETIME en 64 bits
    uint64_t total = 0;    // unidades: tamaño total (size = libre)
    int icon = -1;
    bool drive = false;
    std::wstring match;    // búsqueda por contenido: texto encontrado
    bool IsDir() const { return drive || (attr & FILE_ATTRIBUTE_DIRECTORY); }
};

enum { COL_NAME, COL_DIR, COL_SIZE, COL_TYPE, COL_DATE, COL_MATCH, NCOLS };
static const wchar_t* kThisPC = L"::equipo";

static uint64_t Ft64(const FILETIME& f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static std::wstring DateText(uint64_t t) {
    if (!t) return L"";
    FILETIME f = { (DWORD)t, (DWORD)(t >> 32) }, l;
    SYSTEMTIME s;
    FileTimeToLocalFileTime(&f, &l);
    FileTimeToSystemTime(&l, &s);
    return Fmt(L"%02d/%02d/%04d %02d:%02d", s.wDay, s.wMonth, s.wYear, s.wHour, s.wMinute);
}
static std::wstring ExtOfName(const std::wstring& n) {
    size_t d = n.find_last_of(L'.');
    if (d == std::wstring::npos || d == 0) return L"";
    return Lower(n.substr(d + 1));
}
static std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    return dir.back() == L'\\' ? dir + name : dir + L"\\" + name;
}
static std::wstring ParentOf(const std::wstring& p) {
    if (p == kThisPC) return L"";
    std::wstring s = p;
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    if (s.size() <= 3) return kThisPC;                 // C:\ → Este equipo
    size_t k = s.find_last_of(L'\\');
    if (k == std::wstring::npos) return kThisPC;
    if (s.rfind(L"\\\\", 0) == 0 && std::count(s.begin(), s.end(), L'\\') <= 3) return kThisPC;   // \\servidor\recurso
    std::wstring r = s.substr(0, k);
    if (r.size() == 2 && r[1] == L':') r += L'\\';
    return r;
}
static std::wstring DisplayName(const std::wstring& p) {
    if (p == kThisPC || p.empty()) return L"Este equipo";
    std::wstring s = p;
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    if (s.size() <= 3 && s.size() >= 2 && s[1] == L':') {
        wchar_t label[MAX_PATH] = {};
        std::wstring root = s.substr(0, 2) + L"\\";
        GetVolumeInformationW(root.c_str(), label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
        return (label[0] ? std::wstring(label) : L"Disco") + L" (" + s.substr(0, 2) + L")";
    }
    return FileNameOf(s);
}

// ---------------------------------------------------------------------
//  Tipos (color del nombre y filtro tipo:)
// ---------------------------------------------------------------------
enum { FT_OTHER, FT_DIR, FT_IMAGE, FT_VIDEO, FT_AUDIO, FT_DOC, FT_CODE, FT_ARCHIVE, FT_EXE, FT_COUNT };
static const wchar_t* kTypeWords[FT_COUNT] = { L"otro", L"carpeta", L"imagen", L"video", L"audio", L"documento", L"codigo", L"comprimido", L"programa" };
static const std::set<std::wstring>& ExtSet(int t) {
    static std::set<std::wstring> s[FT_COUNT] = {
        {}, {},
        { L"jpg", L"jpeg", L"jfif", L"png", L"gif", L"bmp", L"webp", L"tif", L"tiff", L"ico", L"heic", L"heif", L"svg", L"raw", L"cr2", L"nef", L"psd", L"avif", L"dds" },
        { L"mp4", L"mkv", L"avi", L"mov", L"wmv", L"flv", L"webm", L"m4v", L"mpg", L"mpeg", L"3gp", L"ts" },
        { L"mp3", L"wav", L"flac", L"aac", L"ogg", L"m4a", L"wma", L"opus", L"mid", L"midi" },
        { L"pdf", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"odt", L"ods", L"odp", L"rtf", L"txt", L"md", L"csv", L"epub" },
        { L"c", L"cpp", L"cc", L"h", L"hpp", L"cs", L"java", L"py", L"js", L"ts", L"jsx", L"tsx", L"html", L"htm", L"css", L"php", L"go", L"rs", L"rb", L"lua",
          L"json", L"xml", L"yml", L"yaml", L"sql", L"sh", L"ps1", L"bat", L"cmd", L"ini", L"cfg", L"toml", L"kt", L"swift", L"vb", L"asm", L"reg" },
        { L"zip", L"rar", L"7z", L"tar", L"gz", L"bz2", L"xz", L"cab", L"iso", L"tgz" },
        { L"exe", L"msi", L"dll", L"com", L"scr", L"appx", L"msix", L"sys", L"lnk" },
    };
    return s[t];
}
static int TypeOf(const Item& it) {
    if (it.IsDir()) return FT_DIR;
    std::wstring e = ExtOfName(it.name);
    for (int t = FT_IMAGE; t < FT_COUNT; ++t) if (ExtSet(t).count(e)) return t;
    return FT_OTHER;
}

// ---------------------------------------------------------------------
//  Leer una carpeta
// ---------------------------------------------------------------------
static bool LoadFolder(const std::wstring& path, bool hidden, std::vector<Item>& out, DWORD& err) {
    out.clear();
    err = 0;
    if (path == kThisPC) {
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
            if (mask & (1u << i)) {
                Item it;
                it.path = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
                it.drive = true;
                it.attr = FILE_ATTRIBUTE_DIRECTORY;
                ULARGE_INTEGER fr = {}, tot = {};
                UINT dt = GetDriveTypeW(it.path.c_str());
                if (dt == DRIVE_NO_ROOT_DIR) continue;
                if (dt != DRIVE_REMOVABLE || true) GetDiskFreeSpaceExW(it.path.c_str(), &fr, &tot, nullptr);
                it.size = fr.QuadPart;
                it.total = tot.QuadPart;
                it.name = DisplayName(it.path);
                out.push_back(it);
            }
        return true;
    }
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(JoinPath(path, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) { err = GetLastError(); return err == ERROR_FILE_NOT_FOUND; }
    out.reserve(256);
    do {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
        if (!hidden && (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
        Item it;
        it.name = fd.cFileName;
        it.path = JoinPath(path, it.name);
        it.attr = fd.dwFileAttributes;
        it.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        it.mtime = Ft64(fd.ftLastWriteTime);
        out.push_back(std::move(it));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

// ---------------------------------------------------------------------
//  Orden: carpetas primero, luego por columna (nombres "naturales": 2 < 10)
// ---------------------------------------------------------------------
static void SortItems(std::vector<Item>& v, int key, bool asc) {
    std::stable_sort(v.begin(), v.end(), [&](const Item& a, const Item& b) {
        bool da = a.IsDir(), db = b.IsDir();
        if (da != db) return da;
        int c = 0;
        switch (key) {
        case COL_DIR: c = StrCmpLogicalW(DirOf(a.path).c_str(), DirOf(b.path).c_str()); break;
        case COL_SIZE: c = a.size < b.size ? -1 : a.size > b.size ? 1 : 0; break;
        case COL_TYPE: c = _wcsicmp(ExtOfName(a.name).c_str(), ExtOfName(b.name).c_str()); break;
        case COL_DATE: c = a.mtime < b.mtime ? -1 : a.mtime > b.mtime ? 1 : 0; break;
        case COL_MATCH: c = _wcsicmp(a.match.c_str(), b.match.c_str()); break;
        }
        if (c == 0) c = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
        return asc ? c < 0 : c > 0;
    });
}

// ---------------------------------------------------------------------
//  Búsqueda recursiva (hilo aparte)
//   Palabras sueltas: todas deben estar en el nombre (o comodines * ?)
//   ext:pdf,docx   tipo:imagen|video|audio|documento|codigo|comprimido|programa|carpeta
//   tam:>10mb  tam:<500kb   fecha:hoy|ayer|semana|mes|año|2026  contiene:"texto"
// ---------------------------------------------------------------------
struct SearchOpts {
    std::wstring root, raw;
    std::vector<std::wstring> words;   // en minúsculas
    std::set<std::wstring> exts;
    int type = -1;
    uint64_t minSize = 0, maxSize = UINT64_MAX, minTime = 0, maxTime = UINT64_MAX;
    std::wstring content;
    bool hidden = false, onlyFiles = false, onlyDirs = false, matchCase = false;
};
static bool ParseSize(std::wstring s, uint64_t& v) {
    s = Lower(s);
    double n = _wtof(s.c_str());
    uint64_t m = 1;
    if (s.find(L"tb") != std::wstring::npos) m = 1ull << 40;
    else if (s.find(L"gb") != std::wstring::npos || s.find(L'g') != std::wstring::npos) m = 1ull << 30;
    else if (s.find(L"mb") != std::wstring::npos || s.find(L'm') != std::wstring::npos) m = 1ull << 20;
    else if (s.find(L"kb") != std::wstring::npos || s.find(L'k') != std::wstring::npos) m = 1ull << 10;
    if (n <= 0 && s.find(L'0') == std::wstring::npos) return false;
    v = (uint64_t)(n * m);
    return true;
}
static uint64_t NowFt() { FILETIME f; GetSystemTimeAsFileTime(&f); return Ft64(f); }
static uint64_t LocalMidnightFt(int daysBack) {
    SYSTEMTIME s;
    GetLocalTime(&s);
    s.wHour = s.wMinute = s.wSecond = s.wMilliseconds = 0;
    FILETIME l, u;
    SystemTimeToFileTime(&s, &l);
    LocalFileTimeToFileTime(&l, &u);
    return Ft64(u) - (uint64_t)daysBack * 864000000000ull;
}
static void ParseSearch(SearchOpts& o) {
    std::vector<std::wstring> toks;
    std::wstring cur;
    bool q = false;
    for (wchar_t c : o.raw) {
        if (c == L'"') { q = !q; continue; }
        if (c == L' ' && !q) { if (!cur.empty()) toks.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    if (!cur.empty()) toks.push_back(cur);
    for (auto& t : toks) {
        std::wstring l = Lower(t);
        auto val = [&](size_t p) { return t.substr(p); };
        if (l.rfind(L"ext:", 0) == 0) {
            std::wstring e = Lower(val(4));
            size_t a = 0;
            while (a <= e.size()) { size_t b = e.find(L',', a); if (b == std::wstring::npos) b = e.size(); std::wstring x = e.substr(a, b - a); if (!x.empty() && x[0] == L'.') x = x.substr(1); if (!x.empty()) o.exts.insert(x); a = b + 1; }
        } else if (l.rfind(L"tipo:", 0) == 0) {
            std::wstring w = l.substr(5);
            for (int i = 1; i < FT_COUNT; ++i) if (w.rfind(std::wstring(kTypeWords[i]).substr(0, 3), 0) == 0) o.type = i;
            if (w.rfind(L"foto", 0) == 0) o.type = FT_IMAGE;
            if (w.rfind(L"vid", 0) == 0) o.type = FT_VIDEO;
            if (w.rfind(L"cód", 0) == 0) o.type = FT_CODE;
        } else if (l.rfind(L"tam:", 0) == 0 || l.rfind(L"size:", 0) == 0) {
            std::wstring w = l.substr(l.find(L':') + 1);
            uint64_t v;
            if (!w.empty() && w[0] == L'<') { if (ParseSize(w.substr(1), v)) o.maxSize = v; }
            else if (!w.empty() && w[0] == L'>') { if (ParseSize(w.substr(1), v)) o.minSize = v; }
            else if (ParseSize(w, v)) { o.minSize = v * 9 / 10; o.maxSize = v * 11 / 10; }
        } else if (l.rfind(L"fecha:", 0) == 0) {
            std::wstring w = l.substr(6);
            if (w == L"hoy") o.minTime = LocalMidnightFt(0);
            else if (w == L"ayer") { o.minTime = LocalMidnightFt(1); o.maxTime = LocalMidnightFt(0); }
            else if (w == L"semana") o.minTime = LocalMidnightFt(7);
            else if (w == L"mes") o.minTime = LocalMidnightFt(30);
            else if (w == L"año" || w == L"ano") o.minTime = LocalMidnightFt(365);
            else if (w.size() == 4 && iswdigit(w[0])) {
                SYSTEMTIME s = {};
                s.wYear = (WORD)_wtoi(w.c_str()); s.wMonth = 1; s.wDay = 1;
                FILETIME l1, u1;
                SystemTimeToFileTime(&s, &l1); LocalFileTimeToFileTime(&l1, &u1); o.minTime = Ft64(u1);
                s.wYear++;
                SystemTimeToFileTime(&s, &l1); LocalFileTimeToFileTime(&l1, &u1); o.maxTime = Ft64(u1);
            }
        } else if (l.rfind(L"contiene:", 0) == 0) o.content = val(9);
        else if (!t.empty()) o.words.push_back(o.matchCase ? t : l);
    }
}
static bool WildMatchI(const wchar_t* s, const wchar_t* p) {
    const wchar_t *star = nullptr, *ss = nullptr;
    while (*s) {
        if (*p == L'?' || towlower(*p) == towlower(*s)) { ++s; ++p; continue; }
        if (*p == L'*') { star = p++; ss = s; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return false;
    }
    while (*p == L'*') ++p;
    return !*p;
}
static bool NameMatches(const SearchOpts& o, const std::wstring& name) {
    if (o.words.empty()) return true;
    std::wstring l = o.matchCase ? name : Lower(name);
    for (auto& w : o.words) {
        if (w.find_first_of(L"*?") != std::wstring::npos) { if (!WildMatchI(l.c_str(), w.c_str())) return false; }
        else if (l.find(w) == std::wstring::npos) return false;
    }
    return true;
}

// Búsqueda dentro de archivos (texto ASCII/UTF-8 y UTF-16, sin distinguir mayúsculas)
static const std::set<std::wstring> kNoContent = { L"exe", L"dll", L"sys", L"jpg", L"jpeg", L"png", L"gif", L"bmp", L"webp", L"mp4", L"mkv", L"avi", L"mov", L"mp3",
                                                   L"wav", L"flac", L"zip", L"rar", L"7z", L"iso", L"gz", L"msi", L"cab", L"ico", L"heic", L"psd", L"pdb", L"obj", L"lib", L"wmv", L"ogg" };
static std::wstring FindInFile(const std::wstring& path, const std::string& n8, const std::atomic<bool>& stop) {
    if (n8.empty()) return L"";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    static uint8_t lut[256];
    static bool lutInit = false;
    if (!lutInit) { for (int i = 0; i < 256; ++i) lut[i] = (uint8_t)((i >= 'A' && i <= 'Z') ? i + 32 : i); lutInit = true; }
    const size_t CH = 256 * 1024;
    thread_local std::vector<uint8_t> buf;
    if (buf.size() < CH + 4096) buf.resize(CH + 4096);
    std::string lo = n8;
    for (auto& c : lo) c = (char)lut[(uint8_t)c];
    std::wstring w = Utf8ToW(lo);
    size_t nl = lo.size(), keep = 0;
    uint64_t read = 0;
    bool first = true, u16 = false;
    std::wstring found;
    while (!stop && read < (16ull << 20)) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data() + keep, (DWORD)CH, &got, nullptr) || !got) break;
        read += got;
        size_t n = keep + got;
        if (first) {   // ¿texto? (un binario con ceros se salta, salvo UTF-16)
            first = false;
            size_t m = std::min<size_t>(n, 4096), zeros = 0, oddZeros = 0;
            for (size_t i = 0; i < m; ++i) if (!buf[i]) { ++zeros; if (i & 1) ++oddZeros; }
            u16 = (n >= 2 && buf[0] == 0xFF && buf[1] == 0xFE) || (m > 64 && oddZeros > m * 4 / 10 && zeros - oddZeros < m / 50);
            if (zeros > 0 && !u16) break;
        }
        if (!u16) {
            uint8_t c0 = (uint8_t)lo[0], C0 = (c0 >= 'a' && c0 <= 'z') ? (uint8_t)(c0 - 32) : c0;
            for (size_t i = 0; i + nl <= n; ++i) {
                uint8_t b = buf[i];
                if (b != c0 && b != C0) continue;
                size_t k = 1;
                while (k < nl && lut[buf[i + k]] == (uint8_t)lo[k]) ++k;
                if (k == nl) { size_t a0 = i > 40 ? i - 40 : 0; std::string s((char*)buf.data() + a0, std::min(n - a0, (size_t)120)); found = Utf8ToW(s); goto done; }
            }
        } else {
            for (size_t i = 0; i + w.size() * 2 <= n; i += 2) {
                size_t k = 0;
                while (k < w.size() && buf[i + 2 * k + 1] == 0 && (wchar_t)lut[buf[i + 2 * k]] == w[k]) ++k;
                if (k == w.size()) { size_t a0 = i > 80 ? (i - 80) & ~(size_t)1 : 0; size_t len = std::min(n - a0, (size_t)240) / 2; found.assign((wchar_t*)(buf.data() + a0), len); goto done; }
            }
        }
        keep = std::min(n, std::max(nl, w.size() * 2) + 2);
        if (keep & 1) ++keep;
        keep = std::min(keep, n);
        memmove(buf.data(), buf.data() + n - keep, keep);
    }
done:
    CloseHandle(h);
    for (auto& c : found) if (c < 32) c = L' ';
    return TrimSpaces(found);
}

struct SearchState {
    std::mutex mu;
    std::vector<Item> pending;          // resultados aún no pasados a la lista
    std::atomic<bool> stop{ false }, running{ false };
    std::atomic<uint64_t> scanned{ 0 }, folders{ 0 };
    std::wstring curDir;
    int tabId = 0;
    uint64_t seq = 0;
};
static SearchState g_search;
static std::thread g_searchThread;
static const std::set<std::wstring> kNoContent2 = { L"vdi", L"vmdk", L"vhd", L"vhdx", L"ova", L"img", L"bin", L"dat", L"db", L"sqlite", L"pak", L"pdf", L"docx", L"xlsx",
                                                    L"pptx", L"odt", L"jar", L"class", L"pyc", L"woff", L"woff2", L"ttf", L"otf", L"mp4", L"node", L"wasm", L"apk", L"dmp", L"etl", L"evtx" };

static void SearchWorker(SearchOpts o, uint64_t seq, HWND notify, UINT msg) {
    std::vector<std::wstring> stack = { o.root };
    std::vector<Item> batch;
    std::mutex bm;
    ULONGLONG lastPost = GetTickCount64();
    std::string n8 = WToUtf8(o.content);
    std::atomic<size_t> total{ 0 };
    auto flush = [&](bool force) {   // llamar con bm tomado
        if (batch.empty() && !force) return;
        if (!force && batch.size() < 400 && GetTickCount64() - lastPost < 150) return;
        {
            std::lock_guard<std::mutex> l(g_search.mu);
            if (g_search.seq != seq) { batch.clear(); return; }
            for (auto& b : batch) g_search.pending.push_back(std::move(b));
        }
        batch.clear();
        lastPost = GetTickCount64();
        PostMessageW(notify, msg, 0, (LPARAM)seq);
    };
    auto add = [&](Item&& it) { std::lock_guard<std::mutex> l(bm); batch.push_back(std::move(it)); ++total; flush(false); };
    // búsqueda por contenido: 4 hilos leen archivos mientras este recorre carpetas
    std::deque<Item> work;
    std::mutex wm;
    std::condition_variable cv;
    bool walking = true;
    std::vector<std::thread> readers;
    if (!o.content.empty())
        for (int i = 0; i < 4; ++i)
            readers.emplace_back([&]() {
                for (;;) {
                    Item it;
                    {
                        std::unique_lock<std::mutex> l(wm);
                        cv.wait(l, [&] { return !work.empty() || !walking || g_search.stop; });
                        if (g_search.stop) return;
                        if (work.empty()) { if (!walking) return; continue; }
                        it = std::move(work.front());
                        work.pop_front();
                    }
                    cv.notify_all();
                    it.match = FindInFile(it.path, n8, g_search.stop);
                    if (!it.match.empty()) add(std::move(it));
                }
            });
    while (!stack.empty() && !g_search.stop && total < 300000) {
        std::wstring dir = stack.back();
        stack.pop_back();
        g_search.folders++;
        if (g_search.folders % 16 == 0) { std::lock_guard<std::mutex> l(g_search.mu); g_search.curDir = dir; }
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(JoinPath(dir, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        std::vector<std::wstring> subs;
        do {
            if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
            bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (!o.hidden && (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
            g_search.scanned++;
            std::wstring full = JoinPath(dir, fd.cFileName);
            if (isDir && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) subs.push_back(full);
            if (o.onlyFiles && isDir) continue;
            if (o.onlyDirs && !isDir) continue;
            if (!NameMatches(o, fd.cFileName)) continue;
            Item it;
            it.name = fd.cFileName;
            it.path = full;
            it.attr = fd.dwFileAttributes;
            it.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            it.mtime = Ft64(fd.ftLastWriteTime);
            if (!o.exts.empty() && (isDir || !o.exts.count(ExtOfName(it.name)))) continue;
            if (o.type >= 0 && TypeOf(it) != o.type) continue;
            if (!isDir && (it.size < o.minSize || it.size > o.maxSize)) continue;
            if ((o.minSize > 0 || o.maxSize != UINT64_MAX) && isDir) continue;
            if (it.mtime < o.minTime || it.mtime > o.maxTime) continue;
            if (!o.content.empty()) {
                std::wstring e = ExtOfName(it.name);
                if (isDir || it.size == 0 || kNoContent.count(e) || kNoContent2.count(e) || it.size > (256ull << 20) || (fd.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | 0x00400000))) continue;
                std::unique_lock<std::mutex> l(wm);
                cv.wait(l, [&] { return work.size() < 2000 || g_search.stop; });
                work.push_back(std::move(it));
                l.unlock();
                cv.notify_one();
                continue;
            }
            add(std::move(it));
        } while (FindNextFileW(h, &fd) && !g_search.stop);
        FindClose(h);
        for (auto it = subs.rbegin(); it != subs.rend(); ++it) stack.push_back(*it);
    }
    { std::lock_guard<std::mutex> l(wm); walking = false; }
    cv.notify_all();
    for (auto& t : readers) t.join();
    { std::lock_guard<std::mutex> l(bm); flush(true); }
    g_search.running = false;
    PostMessageW(notify, msg, 1, (LPARAM)seq);
}static void StopSearch() {
    g_search.stop = true;
    if (g_searchThread.joinable()) g_searchThread.join();
    g_search.stop = false;
    std::lock_guard<std::mutex> l(g_search.mu);
    g_search.pending.clear();
}
static void StartSearch(const SearchOpts& o, int tabId, HWND notify, UINT msg) {
    StopSearch();
    {
        std::lock_guard<std::mutex> l(g_search.mu);
        g_search.seq++;
        g_search.tabId = tabId;
        g_search.curDir = o.root;
    }
    g_search.scanned = 0;
    g_search.folders = 0;
    g_search.running = true;
    g_searchThread = std::thread(SearchWorker, o, g_search.seq, notify, msg);
}
