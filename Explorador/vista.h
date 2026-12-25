// =====================================================================
//  vista.h - Vista previa (en un hilo aparte para no trabar la lista)
//   · Imágenes: WIC, con giro EXIF y transparencia
//   · Texto y código: primeros 256 KB (UTF-8, UTF-16, ANSI)
//   · Binarios: volcado hexadecimal
//   · Vídeo, PDF, Office...: la miniatura de Windows
//   · Carpetas: cuántos archivos y cuánto ocupan
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "shell.h"
#include <wincodec.h>
#include <propsys.h>

enum { PV_NONE, PV_IMAGE, PV_TEXT, PV_THUMB, PV_MULTI, PV_FOLDER };
struct PreviewResult {
    uint64_t seq = 0;
    int kind = PV_NONE;
    HBITMAP bmp = nullptr;
    int bw = 0, bh = 0;
    std::wstring title, text, badge;
    std::vector<std::pair<std::wstring, std::wstring>> info;
    bool final = true;
    ~PreviewResult() { if (bmp) DeleteObject(bmp); }
};
static const UINT WM_PREVIEW = WM_APP + 3;
static std::atomic<uint64_t> g_pvSeq{ 0 };

static const std::set<std::wstring> kTextExt = { L"txt", L"md", L"log", L"csv", L"tsv", L"json", L"xml", L"html", L"htm", L"css", L"js", L"mjs", L"ts", L"jsx", L"tsx",
    L"c", L"cc", L"cpp", L"h", L"hpp", L"cs", L"java", L"py", L"ps1", L"psm1", L"bat", L"cmd", L"ini", L"cfg", L"conf", L"yml", L"yaml", L"sql", L"sh", L"rs", L"go",
    L"php", L"rb", L"lua", L"reg", L"inf", L"nfo", L"srt", L"vtt", L"toml", L"gitignore", L"env", L"properties", L"kt", L"swift", L"vb", L"vbs", L"asm", L"manifest",
    L"rc", L"cmake", L"make", L"gradle", L"tex", L"svg", L"diff", L"patch", L"lst", L"m3u", L"url" };
static const std::set<std::wstring> kWicExt = { L"jpg", L"jpeg", L"jfif", L"png", L"gif", L"bmp", L"tif", L"tiff", L"ico", L"webp", L"heic", L"heif", L"dds", L"jxr", L"avif" };

static HBITMAP MakeDib(int w, int h, void** bits) {
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    return CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, bits, nullptr, 0);
}

// Imagen ajustada a maxW×maxH, en BGRA premultiplicado
static HBITMAP WicLoadFit(const std::wstring& path, int maxW, int maxH, int& ow, int& oh, int& srcW, int& srcH) {
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f))) return nullptr;
    HBITMAP out = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapFlipRotator* rot = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    do {
        if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) break;
        if (FAILED(dec->GetFrame(0, &fr))) break;
        int orient = 1;
        IWICMetadataQueryReader* q = nullptr;
        if (SUCCEEDED(fr->GetMetadataQueryReader(&q)) && q) {
            PROPVARIANT v;
            PropVariantInit(&v);
            for (const wchar_t* key : { L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}" })
                if (SUCCEEDED(q->GetMetadataByName(key, &v))) { if (v.vt == VT_UI2) orient = v.uiVal; PropVariantClear(&v); break; }
            q->Release();
        }
        IWICBitmapSource* src = fr;
        WICBitmapTransformOptions t = WICBitmapTransformRotate0;
        if (orient == 3) t = WICBitmapTransformRotate180;
        else if (orient == 6) t = WICBitmapTransformRotate90;
        else if (orient == 8) t = WICBitmapTransformRotate270;
        else if (orient == 2) t = WICBitmapTransformFlipHorizontal;
        else if (orient == 4) t = WICBitmapTransformFlipVertical;
        if (t != WICBitmapTransformRotate0 && SUCCEEDED(f->CreateBitmapFlipRotator(&rot)) && SUCCEEDED(rot->Initialize(fr, t))) src = rot;
        UINT w = 0, h = 0;
        if (FAILED(src->GetSize(&w, &h)) || !w || !h) break;
        srcW = w; srcH = h;
        double s = std::min(1.0, std::min((double)maxW / w, (double)maxH / h));
        ow = std::max(1, (int)(w * s));
        oh = std::max(1, (int)(h * s));
        if (s < 1 && SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(src, ow, oh, WICBitmapInterpolationModeFant))) src = sc;
        else { ow = w; oh = h; }
        if (FAILED(f->CreateFormatConverter(&cv)) || FAILED(cv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) break;
        void* bits = nullptr;
        out = MakeDib(ow, oh, &bits);
        if (out && FAILED(cv->CopyPixels(nullptr, ow * 4, ow * oh * 4, (BYTE*)bits))) { DeleteObject(out); out = nullptr; }
    } while (0);
    if (cv) cv->Release();
    if (sc) sc->Release();
    if (rot) rot->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    f->Release();
    return out;
}

// Miniatura que da Windows (vídeos, PDF, Office, iconos de programas...)
static HBITMAP ShellThumb(const std::wstring& path, int size, int& ow, int& oh) {
    IShellItemImageFactory* f = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&f)))) return nullptr;
    HBITMAP hb = nullptr;
    SIZE sz = { size, size };
    if (FAILED(f->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &hb))) hb = nullptr;
    f->Release();
    if (!hb) return nullptr;
    BITMAP bm = {};
    GetObjectW(hb, sizeof(bm), &bm);
    ow = bm.bmWidth;
    oh = abs(bm.bmHeight);
    void* bits = nullptr;
    HBITMAP out = MakeDib(ow, oh, &bits);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = ow;
    bi.bmiHeader.biHeight = -oh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = GetDC(nullptr);
    GetDIBits(dc, hb, 0, oh, bits, &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    DeleteObject(hb);
    uint32_t* p = (uint32_t*)bits;
    bool anyAlpha = false;
    for (int i = 0; i < ow * oh; ++i) if (p[i] >> 24) { anyAlpha = true; break; }
    if (!anyAlpha) for (int i = 0; i < ow * oh; ++i) p[i] |= 0xFF000000;   // fotos sin canal alfa
    return out;
}

static std::wstring BytesLong(uint64_t b) {
    std::wstring n = std::to_wstring(b), g;
    int c = 0;
    for (auto it = n.rbegin(); it != n.rend(); ++it) { if (c && c % 3 == 0) g.insert(g.begin(), L'.'); g.insert(g.begin(), *it); ++c; }
    return FormatBytes((double)b) + L"  (" + g + L" bytes)";
}
static std::wstring AttrText(DWORD a) {
    std::wstring s;
    if (a & FILE_ATTRIBUTE_READONLY) s += L"Solo lectura · ";
    if (a & FILE_ATTRIBUTE_HIDDEN) s += L"Oculto · ";
    if (a & FILE_ATTRIBUTE_SYSTEM) s += L"Sistema · ";
    if (a & FILE_ATTRIBUTE_COMPRESSED) s += L"Comprimido · ";
    if (a & FILE_ATTRIBUTE_ENCRYPTED) s += L"Cifrado · ";
    if (a & FILE_ATTRIBUTE_REPARSE_POINT) s += L"Enlace · ";
    if (a & FILE_ATTRIBUTE_OFFLINE || a & 0x00400000) s += L"En la nube · ";
    if (s.empty()) return L"Normal";
    return s.substr(0, s.size() - 3);
}

// Texto: detecta BOM / UTF-16 / UTF-8; si parece binario devuelve volcado hexadecimal
static bool ReadPreviewText(const std::wstring& path, std::wstring& out, bool& binary, bool forceText) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const DWORD MAXB = 256 * 1024;
    std::vector<uint8_t> b(MAXB);
    DWORD got = 0;
    ReadFile(h, b.data(), MAXB, &got, nullptr);
    LARGE_INTEGER sz = {};
    GetFileSizeEx(h, &sz);
    CloseHandle(h);
    b.resize(got);
    binary = false;
    bool u16 = got >= 2 && b[0] == 0xFF && b[1] == 0xFE;
    bool u16be = got >= 2 && b[0] == 0xFE && b[1] == 0xFF;
    if (!u16 && !u16be && got >= 4) {   // UTF-16 sin BOM: muchos ceros en posiciones impares
        int z = 0;
        for (DWORD i = 1; i < std::min<DWORD>(got, 2000); i += 2) z += b[i] == 0;
        if (z > (int)std::min<DWORD>(got, 2000) / 2 * 8 / 10) u16 = true;
    }
    if (!u16 && !u16be && !forceText) {
        int nul = 0;
        for (DWORD i = 0; i < std::min<DWORD>(got, 8192); ++i) nul += b[i] == 0;
        if (nul > 2) binary = true;
    }
    std::wstring t;
    if (binary) {
        DWORD n = std::min<DWORD>(got, 4096);
        for (DWORD off = 0; off < n; off += 16) {
            t += Fmt(L"%08X  ", off);
            for (int i = 0; i < 16; ++i) t += off + i < n ? Fmt(L"%02X ", b[off + i]) : L"   ";
            t += L" ";
            for (int i = 0; i < 16 && off + i < n; ++i) { uint8_t c = b[off + i]; t += (c >= 32 && c < 127) ? (wchar_t)c : L'·'; }
            t += L"\r\n";
        }
        if ((uint64_t)sz.QuadPart > n) t += Fmt(L"\r\n… (primeros %u bytes de %s)", n, FormatBytes((double)sz.QuadPart).c_str());
        out = t;
        return true;
    }
    if (u16 || u16be) {
        size_t start = (got >= 2 && (b[0] == 0xFF || b[0] == 0xFE)) ? 2 : 0;
        for (size_t i = start; i + 1 < b.size(); i += 2) t += u16be ? (wchar_t)((b[i] << 8) | b[i + 1]) : (wchar_t)(b[i] | (b[i + 1] << 8));
    } else {
        size_t start = (got >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) ? 3 : 0;
        size_t len = b.size() - start;
        while (len > 0 && len > b.size() - start - 4 && (b[start + len - 1] & 0xC0) == 0x80) --len;   // no cortar un carácter UTF-8
        if (len > 0 && (b[start + len - 1] & 0xC0) == 0xC0) --len;
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char*)b.data() + start, (int)len, nullptr, 0);
        UINT cp = n > 0 ? CP_UTF8 : CP_ACP;
        n = MultiByteToWideChar(cp, 0, (char*)b.data() + start, (int)len, nullptr, 0);
        t.resize(n);
        MultiByteToWideChar(cp, 0, (char*)b.data() + start, (int)len, &t[0], n);
    }
    out.clear();
    out.reserve(t.size() + t.size() / 20);
    for (size_t i = 0; i < t.size(); ++i) {   // el Edit necesita \r\n
        wchar_t c = t[i];
        if (c == L'\n' && (i == 0 || t[i - 1] != L'\r')) out += L'\r';
        if (c == 0) c = L' ';
        if (c == L'\t') { out += L"    "; continue; }
        out += c;
    }
    if ((uint64_t)sz.QuadPart > got) out += Fmt(L"\r\n\r\n… (vista previa de los primeros %s de %s)", FormatBytes(got).c_str(), FormatBytes((double)sz.QuadPart).c_str());
    return true;
}

static std::wstring VersionString(const std::vector<BYTE>& vi, const wchar_t* key) {
    struct LANG { WORD l, c; }* tr = nullptr;
    UINT n = 0;
    if (!VerQueryValueW(vi.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &n) || n < 4) return L"";
    std::wstring q = Fmt(L"\\StringFileInfo\\%04x%04x\\%s", tr[0].l, tr[0].c, key);
    wchar_t* v = nullptr;
    UINT vl = 0;
    if (VerQueryValueW(vi.data(), q.c_str(), (void**)&v, &vl) && v && vl) return TrimSpaces(v);
    return L"";
}

// Duración y resolución de vídeo / audio desde las propiedades de Windows
static const PROPERTYKEY kPK_Duration = { { 0x64440490, 0x4C8B, 0x11D1, { 0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03 } }, 3 };
static const PROPERTYKEY kPK_FrameW = { { 0x64440491, 0x4C8B, 0x11D1, { 0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03 } }, 3 };
static const PROPERTYKEY kPK_FrameH = { { 0x64440491, 0x4C8B, 0x11D1, { 0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03 } }, 4 };
static const PROPERTYKEY kPK_Bitrate = { { 0x64440490, 0x4C8B, 0x11D1, { 0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03 } }, 4 };
static const PROPERTYKEY kPK_Pages = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 14 };
static void MediaInfo(const std::wstring& path, std::vector<std::pair<std::wstring, std::wstring>>& info) {
    IShellItem2* si = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&si)))) return;
    ULONGLONG d = 0;
    ULONG w = 0, h = 0, br = 0;
    int pages = 0;
    if (SUCCEEDED(si->GetUInt64(kPK_Duration, &d)) && d) {
        ULONGLONG s = d / 10000000ULL;
        info.push_back({ L"Duración", s >= 3600 ? Fmt(L"%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60) : Fmt(L"%llu:%02llu", s / 60, s % 60) });
    }
    if (SUCCEEDED(si->GetUInt32(kPK_FrameW, &w)) && SUCCEEDED(si->GetUInt32(kPK_FrameH, &h)) && w && h) info.push_back({ L"Resolución", Fmt(L"%lu × %lu", w, h) });
    if (SUCCEEDED(si->GetUInt32(kPK_Bitrate, &br)) && br) info.push_back({ L"Bitrate audio", Fmt(L"%lu kbps", br / 1000) });
    if (SUCCEEDED(si->GetInt32(kPK_Pages, &pages)) && pages > 0) info.push_back({ L"Páginas", std::to_wstring(pages) });
    si->Release();
}

struct PvRequest {
    uint64_t seq;
    std::vector<Item> items;   // 0 = la carpeta actual (resumen)
    std::wstring folder;
    size_t folderCount = 0;
    uint64_t folderBytes = 0;
    int boxW, boxH;
    HWND notify;
};
static void Post(const PvRequest& rq, PreviewResult* r) {
    r->seq = rq.seq;
    if (g_pvSeq != rq.seq || !PostMessageW(rq.notify, WM_PREVIEW, 0, (LPARAM)r)) delete r;
}
static void CountTree(const std::wstring& root, uint64_t seq, uint64_t& files, uint64_t& dirs, uint64_t& bytes, bool& cut) {
    std::vector<std::wstring> st = { root };
    ULONGLONG t0 = GetTickCount64();
    while (!st.empty()) {
        if (g_pvSeq != seq) { cut = true; return; }
        if (GetTickCount64() - t0 > 6000) { cut = true; return; }
        std::wstring d = st.back();
        st.pop_back();
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(JoinPath(d, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { ++dirs; if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) st.push_back(JoinPath(d, fd.cFileName)); }
            else { ++files; bytes += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}
static void PreviewWorker(PvRequest rq) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto* r = new PreviewResult();
    int box = std::max(64, std::min(rq.boxW, rq.boxH));
    if (rq.items.size() > 1) {
        r->kind = PV_MULTI;
        uint64_t bytes = 0;
        int dirs = 0;
        std::map<std::wstring, int> types;
        for (auto& it : rq.items) { if (it.IsDir()) ++dirs; else { bytes += it.size; types[TypeName(it)]++; } }
        r->title = Fmt(L"%d elementos seleccionados", (int)rq.items.size());
        if (dirs) r->info.push_back({ L"Carpetas", std::to_wstring(dirs) });
        r->info.push_back({ L"Archivos", std::to_wstring(rq.items.size() - dirs) });
        r->info.push_back({ L"Tamaño (archivos)", BytesLong(bytes) });
        int k = 0;
        for (auto& t : types) { if (++k > 6) break; r->info.push_back({ t.first, std::to_wstring(t.second) }); }
        r->bmp = ShellThumb(rq.items[0].path, box / 2, r->bw, r->bh);
        r->badge = Fmt(L"×%d", (int)rq.items.size());
        Post(rq, r);
        CoUninitialize();
        return;
    }
    if (rq.items.empty()) {   // resumen de la carpeta abierta
        r->kind = PV_FOLDER;
        r->title = DisplayName(rq.folder);
        r->bmp = rq.folder == kThisPC ? nullptr : ShellThumb(rq.folder, box / 2, r->bw, r->bh);
        r->info.push_back({ L"Elementos", std::to_wstring(rq.folderCount) });
        if (rq.folder != kThisPC) {
            r->info.push_back({ L"Archivos de aquí", FormatBytes((double)rq.folderBytes) });
            ULARGE_INTEGER fr = {}, tot = {};
            if (GetDiskFreeSpaceExW(rq.folder.c_str(), &fr, &tot, nullptr) && tot.QuadPart)
                r->info.push_back({ L"Disco", Fmt(L"%s libres de %s", FormatBytes((double)fr.QuadPart).c_str(), FormatBytes((double)tot.QuadPart).c_str()) });
            r->info.push_back({ L"Ruta", rq.folder });
        }
        Post(rq, r);
        CoUninitialize();
        return;
    }
    const Item& it = rq.items[0];
    r->title = it.name;
    std::wstring ext = ExtOfName(it.name);
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    bool haveFa = !it.drive && GetFileAttributesExW(it.path.c_str(), GetFileExInfoStandard, &fa);
    std::vector<std::pair<std::wstring, std::wstring>> base;
    base.push_back({ L"Tipo", TypeName(it) });
    if (it.drive) {
        base.push_back({ L"Capacidad", FormatBytes((double)it.total) });
        base.push_back({ L"Libre", BytesLong(it.size) });
        if (it.total) base.push_back({ L"Usado", Fmt(L"%.0f%%", 100.0 * (it.total - it.size) / it.total) });
        wchar_t fs[64] = {};
        GetVolumeInformationW(it.path.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, 64);
        if (fs[0]) base.push_back({ L"Sistema de archivos", fs });
    } else if (!it.IsDir()) base.push_back({ L"Tamaño", BytesLong(haveFa ? (((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : it.size) });
    if (haveFa) {
        base.push_back({ L"Modificado", DateText(Ft64(fa.ftLastWriteTime)) });
        base.push_back({ L"Creado", DateText(Ft64(fa.ftCreationTime)) });
        base.push_back({ L"Atributos", AttrText(fa.dwFileAttributes) });
    }
    base.push_back({ L"Ruta", it.path });

    if (it.IsDir()) {
        r->kind = PV_FOLDER;
        r->bmp = ShellThumb(it.path, box / 2, r->bw, r->bh);
        r->info = base;
        if (!it.drive) {
            r->info.insert(r->info.begin() + 1, { L"Contenido", L"calculando…" });
            r->final = false;
        }
        auto* first = r;
        Post(rq, first);
        if (!it.drive) {   // segunda pasada: tamaño total de la carpeta
            uint64_t files = 0, dirs = 0, bytes = 0;
            bool cut = false;
            CountTree(it.path, rq.seq, files, dirs, bytes, cut);
            if (g_pvSeq == rq.seq) {
                auto* r2 = new PreviewResult();
                r2->kind = PV_FOLDER;
                r2->title = it.name;
                r2->bmp = ShellThumb(it.path, box / 2, r2->bw, r2->bh);
                r2->info = base;
                r2->info.insert(r2->info.begin() + 1, { L"Contenido", Fmt(L"%llu archivos, %llu carpetas%s", files, dirs, cut ? L" (o más)" : L"") });
                r2->info.insert(r2->info.begin() + 2, { L"Tamaño total", (cut ? L"más de " : L"") + BytesLong(bytes) });
                Post(rq, r2);
            }
        }
        CoUninitialize();
        return;
    }
    if (kWicExt.count(ext)) {
        int sw = 0, sh = 0;
        r->bmp = WicLoadFit(it.path, rq.boxW, rq.boxH, r->bw, r->bh, sw, sh);
        if (r->bmp) {
            r->kind = PV_IMAGE;
            base.insert(base.begin() + 1, { L"Dimensiones", Fmt(L"%d × %d px  (%.1f MP)", sw, sh, sw * sh / 1e6) });
        }
    }
    bool isText = kTextExt.count(ext) != 0;
    if (!r->bmp && (isText || (it.size > 0 && it.size < 4 * 1024 * 1024 && ExtSet(FT_VIDEO).count(ext) == 0 && ExtSet(FT_AUDIO).count(ext) == 0 && ExtSet(FT_DOC).count(ext) == 0
                               && ExtSet(FT_ARCHIVE).count(ext) == 0 && ext != L"exe" && ext != L"dll" && ext != L"lnk" && ext != L"msi"))) {
        bool bin = false;
        std::wstring t;
        if (ReadPreviewText(it.path, t, bin, isText)) {
            r->kind = PV_TEXT;
            r->text = t;
            int lines = 1;
            for (wchar_t c : t) lines += c == L'\n';
            base.insert(base.begin() + 1, { bin ? L"Vista" : L"Líneas", bin ? L"Hexadecimal (archivo binario)" : std::to_wstring(lines) + (t.find(L"… (vista previa") != std::wstring::npos ? L"+" : L"") });
        }
    }
    if (r->kind == PV_NONE) {
        r->kind = PV_THUMB;
        r->bmp = ShellThumb(it.path, std::min(box, 1024), r->bw, r->bh);
        MediaInfo(it.path, base);
    }
    if (ext == L"exe" || ext == L"dll" || ext == L"sys" || ext == L"msi" || ext == L"ocx") {
        DWORD hnd = 0, n = GetFileVersionInfoSizeW(it.path.c_str(), &hnd);
        if (n) {
            std::vector<BYTE> vi(n);
            if (GetFileVersionInfoW(it.path.c_str(), 0, n, vi.data())) {
                struct { const wchar_t* k; const wchar_t* lbl; } keys[] = { { L"FileDescription", L"Descripción" }, { L"CompanyName", L"Empresa" }, { L"ProductName", L"Producto" }, { L"FileVersion", L"Versión" }, { L"LegalCopyright", L"Copyright" } };
                size_t at = 1;
                for (auto& k : keys) { std::wstring v = VersionString(vi, k.k); if (!v.empty()) base.insert(base.begin() + at++, { k.lbl, v }); }
            }
        }
    }
    if (ext == L"lnk") {
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && SUCCEEDED(pf->Load(it.path.c_str(), STGM_READ))) {
                wchar_t t[MAX_PATH * 2] = {}, a[1024] = {};
                sl->GetPath(t, MAX_PATH * 2, nullptr, 0);
                sl->GetArguments(a, 1024);
                if (t[0]) base.insert(base.begin() + 1, { L"Destino", std::wstring(t) + (a[0] ? L" " + std::wstring(a) : L"") });
            }
            if (pf) pf->Release();
            sl->Release();
        }
    }
    r->info = base;
    Post(rq, r);
    CoUninitialize();
}
static void RequestPreview(PvRequest rq) {
    rq.seq = ++g_pvSeq;
    std::thread(PreviewWorker, std::move(rq)).detach();
}
