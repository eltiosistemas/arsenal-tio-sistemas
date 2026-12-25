// =====================================================================
//  shell.h - Lo que hace Windows por nosotros: iconos, tipos, menú
//  contextual real, copiar / cortar / pegar, papelera, renombrar,
//  arrastrar y soltar (de y hacia otros programas).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "modelo.h"
#include <shobjidl.h>
#include <commoncontrols.h>

#ifndef FOFX_RECYCLEONDELETE
#define FOFX_RECYCLEONDELETE 0x00080000
#endif
#ifndef FOFX_ADDUNDORECORD
#define FOFX_ADDUNDORECORD 0x20000000
#endif

static HIMAGELIST g_imgSmall, g_imgBig;
static const GUID kIID_IImageList = { 0x46EB5926, 0x582E, 0x4017, { 0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50 } };

// ---------------------------------------------------------------------
//  Iconos y nombres de tipo (en caché por extensión)
// ---------------------------------------------------------------------
static std::unordered_map<std::wstring, int> g_iconByExt;
static std::unordered_map<std::wstring, std::wstring> g_typeByExt;
static std::mutex g_typeMu;   // la vista previa (otro hilo) también pregunta tipos
static void InitShellImages() {
    SHFILEINFOW sfi = {};
    g_imgSmall = (HIMAGELIST)SHGetFileInfoW(L"C:\\", 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    IImageList* il = nullptr;
    if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, kIID_IImageList, (void**)&il)) && il) g_imgBig = (HIMAGELIST)il;
}
static bool NeedsOwnIcon(const std::wstring& e) {
    return e == L"exe" || e == L"lnk" || e == L"ico" || e == L"url" || e == L"cur" || e == L"msc" || e == L"appref-ms" || e == L"scr" || e == L"cpl";
}
static int IconOf(Item& it) {
    if (it.icon >= 0) return it.icon;
    SHFILEINFOW sfi = {};
    if (it.IsDir()) {
        if (SHGetFileInfoW(it.path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) it.icon = sfi.iIcon;
        else { SHGetFileInfoW(L"x", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES); it.icon = sfi.iIcon; }
        return it.icon;
    }
    std::wstring e = ExtOfName(it.name);
    if (NeedsOwnIcon(e)) {
        if (SHGetFileInfoW(it.path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) return it.icon = sfi.iIcon;
    }
    auto f = g_iconByExt.find(e);
    if (f != g_iconByExt.end()) return it.icon = f->second;
    SHGetFileInfoW((L"x." + e).c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES);
    g_iconByExt[e] = sfi.iIcon;
    return it.icon = sfi.iIcon;
}
static int IconOfPath(const std::wstring& p) {
    SHFILEINFOW sfi = {};
    SHGetFileInfoW(p.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX);
    return sfi.iIcon;
}
static std::wstring TypeName(const Item& it) {
    static const std::wstring folder = L"Carpeta de archivos", none = L"Archivo";
    if (it.drive) {
        std::wstring d;
        d = Fmt(L"%s libres de %s", FormatBytes((double)it.size).c_str(), FormatBytes((double)it.total).c_str());
        return d;
    }
    if (it.IsDir()) return folder;
    std::wstring e = ExtOfName(it.name);
    std::lock_guard<std::mutex> lk(g_typeMu);
    auto f = g_typeByExt.find(e);
    if (f != g_typeByExt.end()) return f->second;
    SHFILEINFOW sfi = {};
    SHGetFileInfoW((L"x." + e).c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES);
    std::wstring t = sfi.szTypeName[0] ? sfi.szTypeName : (e.empty() ? none : L"Archivo " + e);
    return g_typeByExt[e] = t;
}

// ---------------------------------------------------------------------
//  PIDL de varias rutas con la misma carpeta padre
// ---------------------------------------------------------------------
struct PidlSet {
    std::vector<PIDLIST_ABSOLUTE> abs;
    std::vector<PCUITEMID_CHILD> kids;
    IShellFolder* parent = nullptr;
    ~PidlSet() { for (auto p : abs) CoTaskMemFree(p); if (parent) parent->Release(); }
    bool Build(const std::vector<std::wstring>& paths) {
        std::wstring par;
        for (auto& p : paths) {
            PIDLIST_ABSOLUTE a = nullptr;
            if (FAILED(SHParseDisplayName(p.c_str(), nullptr, &a, 0, nullptr)) || !a) return false;
            abs.push_back(a);
            std::wstring d = ParentOf(p);
            if (par.empty()) par = d;
            else if (!EqualsI(par, d)) return false;   // carpetas distintas
        }
        if (abs.empty()) return false;
        PCUITEMID_CHILD c0;
        if (FAILED(SHBindToParent(abs[0], IID_IShellFolder, (void**)&parent, &c0))) return false;
        for (auto a : abs) kids.push_back(ILFindLastID(a));
        return true;
    }
    template <class T> T* Ui(HWND h, REFIID iid) {
        T* p = nullptr;
        if (parent) parent->GetUIObjectOf(h, (UINT)kids.size(), kids.data(), iid, nullptr, (void**)&p);
        return p;
    }
};

// ---------------------------------------------------------------------
//  Operaciones de archivos con la interfaz de Windows (progreso,
//  conflictos, papelera y Ctrl+Z del Explorador)
// ---------------------------------------------------------------------
enum { FO_COPYX, FO_MOVEX, FO_DELETEX, FO_RENAMEX };
static bool ShellFileOp(HWND owner, int op, const std::vector<std::wstring>& src, const std::wstring& dst, bool recycle = true, const std::wstring& newName = L"") {
    IFileOperation* fo = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&fo)))) return false;
    fo->SetOwnerWindow(owner);
    DWORD fl = FOFX_ADDUNDORECORD;
    if (op == FO_DELETEX) fl |= recycle ? (FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE) : 0;
    else fl |= FOF_ALLOWUNDO;
    if (op == FO_COPYX) for (auto& s : src) if (EqualsI(ParentOf(s), dst)) { fl |= FOF_RENAMEONCOLLISION; break; }   // pegar en la misma carpeta = «- copia»
    fo->SetOperationFlags(fl);
    IShellItem* d = nullptr;
    if (op == FO_COPYX || op == FO_MOVEX) {
        if (FAILED(SHCreateItemFromParsingName(dst.c_str(), nullptr, IID_PPV_ARGS(&d)))) { fo->Release(); return false; }
    }
    int n = 0;
    for (auto& s : src) {
        IShellItem* it = nullptr;
        if (FAILED(SHCreateItemFromParsingName(s.c_str(), nullptr, IID_PPV_ARGS(&it)))) continue;
        HRESULT hr = E_FAIL;
        switch (op) {
        case FO_COPYX: hr = fo->CopyItem(it, d, nullptr, nullptr); break;
        case FO_MOVEX: hr = fo->MoveItem(it, d, nullptr, nullptr); break;
        case FO_DELETEX: hr = fo->DeleteItem(it, nullptr); break;
        case FO_RENAMEX: hr = fo->RenameItem(it, newName.c_str(), nullptr); break;
        }
        if (SUCCEEDED(hr)) ++n;
        it->Release();
    }
    bool ok = n > 0 && SUCCEEDED(fo->PerformOperations());
    BOOL aborted = FALSE;
    fo->GetAnyOperationsAborted(&aborted);
    if (d) d->Release();
    fo->Release();
    return ok && !aborted;
}

// ---------------------------------------------------------------------
//  Portapapeles compatible con el Explorador de Windows
// ---------------------------------------------------------------------
static UINT CfDropEffect() { static UINT f = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT); return f; }
static bool ClipSetFiles(HWND owner, const std::vector<std::wstring>& paths, bool cut) {
    size_t chars = 1;
    for (auto& p : paths) chars += p.size() + 1;
    HGLOBAL h = GlobalAlloc(GHND, sizeof(DROPFILES) + chars * sizeof(wchar_t));
    if (!h) return false;
    auto* df = (DROPFILES*)GlobalLock(h);
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t* w = (wchar_t*)(df + 1);
    for (auto& p : paths) { memcpy(w, p.c_str(), p.size() * 2); w += p.size() + 1; }
    GlobalUnlock(h);
    HGLOBAL he = GlobalAlloc(GHND, sizeof(DWORD));
    *(DWORD*)GlobalLock(he) = cut ? DROPEFFECT_MOVE : (DROPEFFECT_COPY | DROPEFFECT_LINK);
    GlobalUnlock(he);
    if (!OpenClipboard(owner)) { GlobalFree(h); GlobalFree(he); return false; }
    EmptyClipboard();
    SetClipboardData(CF_HDROP, h);
    SetClipboardData(CfDropEffect(), he);
    CloseClipboard();
    return true;
}
static bool ClipGetFiles(HWND owner, std::vector<std::wstring>& paths, bool& cut) {
    paths.clear();
    cut = false;
    if (!OpenClipboard(owner)) return false;
    if (HDROP hd = (HDROP)GetClipboardData(CF_HDROP)) {
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) { wchar_t p[32768]; if (DragQueryFileW(hd, i, p, 32768)) paths.push_back(p); }
        if (HANDLE he = GetClipboardData(CfDropEffect())) { if (DWORD* e = (DWORD*)GlobalLock(he)) { cut = (*e & DROPEFFECT_MOVE) != 0; GlobalUnlock(he); } }
    }
    CloseClipboard();
    return !paths.empty();
}
static bool ClipHasFiles() { return IsClipboardFormatAvailable(CF_HDROP) != FALSE; }

// ---------------------------------------------------------------------
//  Menú contextual real de Windows (con «Enviar a», «Abrir con», 7-Zip,
//  WinRAR, antivirus...). Los submenús necesitan reenviar mensajes.
// ---------------------------------------------------------------------
static IContextMenu2* g_cm2 = nullptr;
static IContextMenu3* g_cm3 = nullptr;
static bool ForwardMenuMsg(UINT m, WPARAM wp, LPARAM lp, LRESULT& r) {
    if (g_cm3) { if (SUCCEEDED(g_cm3->HandleMenuMsg2(m, wp, lp, &r))) return true; }
    else if (g_cm2) { if (SUCCEEDED(g_cm2->HandleMenuMsg(m, wp, lp))) { r = 0; return true; } }
    return false;
}
struct MenuExtra { UINT id; std::wstring text; bool sep; bool enabled; };
// Devuelve: id propio (>0, <1000) elegido; 0 nada; -1 la acción la hizo Windows; -2 renombrar
static int ShellContextMenu(HWND owner, const std::vector<std::wstring>& paths, POINT pt, const std::vector<MenuExtra>& extra, const std::wstring& dir) {
    PidlSet ps;
    IContextMenu* cm = nullptr;
    if (ps.Build(paths)) cm = ps.Ui<IContextMenu>(owner, IID_IContextMenu);
    HMENU m = CreatePopupMenu();
    UINT pos = 0;
    for (auto& e : extra) {
        if (e.sep) InsertMenuW(m, pos++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        else InsertMenuW(m, pos++, MF_BYPOSITION | MF_STRING | (e.enabled ? 0 : MF_GRAYED), e.id, e.text.c_str());
    }
    if (cm) {
        if (pos) InsertMenuW(m, pos++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        UINT fl = CMF_NORMAL | CMF_EXPLORE | CMF_CANRENAME;
        if (GetKeyState(VK_SHIFT) < 0) fl |= CMF_EXTENDEDVERBS;
        cm->QueryContextMenu(m, pos, 1000, 0x7FFF, fl);
        cm->QueryInterface(IID_IContextMenu3, (void**)&g_cm3);
        if (!g_cm3) cm->QueryInterface(IID_IContextMenu2, (void**)&g_cm2);
    }
    int cmd = (int)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, owner, nullptr);
    if (g_cm3) { g_cm3->Release(); g_cm3 = nullptr; }
    if (g_cm2) { g_cm2->Release(); g_cm2 = nullptr; }
    int result = 0;
    if (cmd >= 1000 && cm) {
        char verb[128] = {};
        if (FAILED(cm->GetCommandString(cmd - 1000, GCS_VERBA, nullptr, verb, sizeof(verb)))) verb[0] = 0;
        if (!_stricmp(verb, "rename")) result = -2;
        else {
            CMINVOKECOMMANDINFOEX ci = { sizeof(ci) };
            ci.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
            if (GetKeyState(VK_CONTROL) < 0) ci.fMask |= CMIC_MASK_CONTROL_DOWN;
            if (GetKeyState(VK_SHIFT) < 0) ci.fMask |= CMIC_MASK_SHIFT_DOWN;
            ci.hwnd = owner;
            ci.lpVerb = MAKEINTRESOURCEA(cmd - 1000);
            ci.lpVerbW = MAKEINTRESOURCEW(cmd - 1000);
            ci.lpDirectoryW = dir.c_str();
            ci.nShow = SW_SHOWNORMAL;
            ci.ptInvoke = pt;
            cm->InvokeCommand((CMINVOKECOMMANDINFO*)&ci);
            result = -1;
        }
    } else if (cmd > 0) result = cmd;
    if (cm) cm->Release();
    DestroyMenu(m);
    return result;
}
static void ShowProperties(HWND owner, const std::vector<std::wstring>& paths) {
    if (paths.size() == 1) { SHObjectProperties(owner, SHOP_FILEPATH, paths[0].c_str(), nullptr); return; }
    PidlSet ps;
    if (!ps.Build(paths)) { SHObjectProperties(owner, SHOP_FILEPATH, paths[0].c_str(), nullptr); return; }
    if (IDataObject* d = ps.Ui<IDataObject>(owner, IID_IDataObject)) { SHMultiFileProperties(d, 0); d->Release(); }
}

// Abre un archivo con su programa (o resuelve accesos directos a carpetas)
static std::wstring ResolveLinkDir(const std::wstring& lnk) {
    IShellLinkW* sl = nullptr;
    std::wstring r;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
                wchar_t t[MAX_PATH * 2] = {};
                if (SUCCEEDED(sl->GetPath(t, MAX_PATH * 2, nullptr, 0)) && t[0]) {
                    DWORD a = GetFileAttributesW(t);
                    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) r = t;
                }
            }
            pf->Release();
        }
        sl->Release();
    }
    return r;
}
static bool OpenWithShell(HWND owner, const std::wstring& path, const wchar_t* verb = nullptr) {
    SHELLEXECUTEINFOW se = { sizeof(se) };
    se.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_FLAG_LOG_USAGE;
    se.hwnd = owner;
    se.lpVerb = verb;
    se.lpFile = path.c_str();
    std::wstring dir = ParentOf(path);
    se.lpDirectory = dir == kThisPC ? nullptr : dir.c_str();
    se.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&se) != FALSE;
}
static void OpenTerminalAt(const std::wstring& dir) {
    SHELLEXECUTEINFOW se = { sizeof(se) };
    se.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    se.lpFile = L"wt.exe";
    std::wstring args = L"-d \"" + dir + (dir.back() == L'\\' ? L"\\" : L"") + L"\"";
    se.lpParameters = args.c_str();
    se.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&se)) return;
    se.lpFile = L"powershell.exe";
    se.lpParameters = L"-NoExit";
    se.lpDirectory = dir.c_str();
    ShellExecuteExW(&se);
}

// ---------------------------------------------------------------------
//  Soltar archivos encima de la lista: se reenvía al «destino» de
//  Windows de la carpeta (o de la subcarpeta que tengas debajo), así
//  copiar / mover / Mayús / Ctrl funcionan igual que en el Explorador.
// ---------------------------------------------------------------------
static IDropTarget* DropTargetFor(HWND owner, const std::wstring& path) {
    if (path.empty() || path == kThisPC) return nullptr;
    PidlSet ps;
    if (!ps.Build({ path })) return nullptr;
    return ps.Ui<IDropTarget>(owner, IID_IDropTarget);
}
struct DropFwd : public IDropTarget {
    LONG ref = 1;
    HWND list = nullptr;
    IDropTarget* inner = nullptr;
    std::wstring innerPath;
    IDataObject* data = nullptr;
    IDropTargetHelper* helper = nullptr;
    std::function<std::wstring(POINT)> targetAt;   // ruta destino bajo el ratón
    std::function<void(int)> hover;                // fila resaltada (-1 ninguna)
    std::function<void()> dropped;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == IID_IDropTarget) { *p = this; AddRef(); return S_OK; }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&ref); }   // estático: nunca se borra
    void Switch(const std::wstring& path, DWORD ks, POINTL pt, DWORD* eff) {
        if (EqualsI(path, innerPath) && (inner || path.empty())) { if (inner) inner->DragOver(ks, pt, eff); else *eff = DROPEFFECT_NONE; return; }
        if (inner) { inner->DragLeave(); inner->Release(); inner = nullptr; }
        innerPath = path;
        inner = DropTargetFor(list, path);
        if (inner) { if (FAILED(inner->DragEnter(data, ks, pt, eff))) { inner->Release(); inner = nullptr; *eff = DROPEFFECT_NONE; } }
        else *eff = DROPEFFECT_NONE;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD ks, POINTL pt, DWORD* eff) override {
        data = d;
        data->AddRef();
        if (!helper) CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_IDropTargetHelper, (void**)&helper);
        POINT p = { pt.x, pt.y };
        if (helper) helper->DragEnter(list, d, &p, *eff);
        innerPath = L"\x01";
        DragOver(ks, pt, eff);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD ks, POINTL pt, DWORD* eff) override {
        POINT p = { pt.x, pt.y };
        DWORD want = *eff;
        Switch(targetAt ? targetAt(p) : L"", ks, pt, eff);
        if (!inner) *eff = DROPEFFECT_NONE;
        (void)want;
        if (helper) helper->DragOver(&p, *eff);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        if (helper) helper->DragLeave();
        if (inner) { inner->DragLeave(); inner->Release(); inner = nullptr; }
        if (data) { data->Release(); data = nullptr; }
        innerPath.clear();
        if (hover) hover(-1);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD ks, POINTL pt, DWORD* eff) override {
        POINT p = { pt.x, pt.y };
        if (helper) helper->Drop(d, &p, *eff);
        if (inner) { inner->Drop(d, ks, pt, eff); inner->Release(); inner = nullptr; }
        else *eff = DROPEFFECT_NONE;
        if (data) { data->Release(); data = nullptr; }
        innerPath.clear();
        if (hover) hover(-1);
        if (dropped) dropped();
        return S_OK;
    }
};

// Arrastrar desde la lista hacia otro programa / carpeta
static void DragOut(HWND owner, const std::vector<std::wstring>& paths) {
    PidlSet ps;
    if (!ps.Build(paths)) return;
    IDataObject* d = ps.Ui<IDataObject>(owner, IID_IDataObject);
    if (!d) return;
    DWORD eff = 0;
    SHDoDragDrop(owner, d, nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &eff);
    d->Release();
}
