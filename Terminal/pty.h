// =====================================================================
//  pty.h - Pseudoconsola de Windows (ConPTY): arranca la shell y conecta
//  su entrada/salida a nuestro emulador. Perfiles de shell detectados.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <thread>
#include <mutex>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif
typedef void* HPCON_;
typedef HRESULT(WINAPI* PFN_CreatePC)(COORD, HANDLE, HANDLE, DWORD, HPCON_*);
typedef HRESULT(WINAPI* PFN_ResizePC)(HPCON_, COORD);
typedef void(WINAPI* PFN_ClosePC)(HPCON_);
static PFN_CreatePC pCreatePC;
static PFN_ResizePC pResizePC;
static PFN_ClosePC pClosePC;
static bool ConPtyAvailable() {
    static int ok = -1;
    if (ok < 0) {
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        pCreatePC = (PFN_CreatePC)(void*)GetProcAddress(k, "CreatePseudoConsole");
        pResizePC = (PFN_ResizePC)(void*)GetProcAddress(k, "ResizePseudoConsole");
        pClosePC = (PFN_ClosePC)(void*)GetProcAddress(k, "ClosePseudoConsole");
        ok = pCreatePC && pResizePC && pClosePC;
    }
    return ok == 1;
}

struct Pty : std::enable_shared_from_this<Pty> {
    HPCON_ hpc = nullptr;
    HANDLE inW = nullptr, outR = nullptr;
    PROCESS_INFORMATION pi = {};
    std::thread reader;
    std::mutex mu;
    std::string buf;                 // salida aún no procesada
    std::atomic<bool> posted{ false }, exited{ false };
    DWORD exitCode = 0;
    HWND notify = nullptr;
    UINT msgData = 0, msgExit = 0;
    HANDLE wait = nullptr;
    std::wstring err;
    LPARAM tag = 0;

    // función normal con CALLBACK (stdcall): en 32 bits una lambda no sirve aquí
    static VOID CALLBACK OnExit(PVOID ctx, BOOLEAN) {
        Pty* p = (Pty*)ctx;
        GetExitCodeProcess(p->pi.hProcess, &p->exitCode);
        p->exited = true;
        PostMessageW(p->notify, p->msgExit, 0, p->tag);
    }
    bool Start(const std::wstring& cmd, const std::wstring& cwd, int cols, int rows, HWND n, UINT md, UINT me, LPARAM tg) {
        notify = n; msgData = md; msgExit = me; tag = tg;
        if (!ConPtyAvailable()) { err = L"Esta versión de Windows no tiene ConPTY (hace falta Windows 10 1809 o más nuevo)."; return false; }
        HANDLE inR = nullptr, outW = nullptr;
        if (!CreatePipe(&inR, &inW, nullptr, 0) || !CreatePipe(&outR, &outW, nullptr, 0)) { err = L"No se pudieron crear las tuberías."; return false; }
        COORD sz = { (SHORT)cols, (SHORT)rows };
        HRESULT hr = pCreatePC(sz, inR, outW, 0, &hpc);
        CloseHandle(inR);
        CloseHandle(outW);
        if (FAILED(hr)) { err = Fmt(L"CreatePseudoConsole falló (0x%08X).", (unsigned)hr); return false; }
        STARTUPINFOEXW si = {};
        si.StartupInfo.cb = sizeof(si);
        SIZE_T attrSz = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSz);
        std::vector<uint8_t> attr(attrSz);
        si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
        InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSz);
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc, sizeof(hpc), nullptr, nullptr);
        std::vector<wchar_t> cl(cmd.begin(), cmd.end());
        cl.push_back(0);
        std::wstring dir = cwd;
        if (dir.empty() || GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) dir = ExpandEnv(L"%USERPROFILE%");
        BOOL ok = CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr, dir.c_str(), &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok) {
            DWORD e = GetLastError();
            wchar_t* m = nullptr;
            FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
            err = L"No se pudo abrir: " + cmd + L"\r\n" + (m ? TrimSpaces(m) : Fmt(L"error %lu", e));
            if (m) LocalFree(m);
            pClosePC(hpc);
            hpc = nullptr;
            return false;
        }
        std::shared_ptr<Pty> self = shared_from_this();
        reader = std::thread([this, self]() {
            std::vector<char> b(64 * 1024);
            for (;;) {
                DWORD got = 0;
                if (!ReadFile(outR, b.data(), (DWORD)b.size(), &got, nullptr) || !got) break;
                {
                    std::lock_guard<std::mutex> l(mu);
                    buf.append(b.data(), got);
                }
                if (!posted.exchange(true)) PostMessageW(notify, msgData, 0, tag);
            }
        });
        RegisterWaitForSingleObject(&wait, pi.hProcess, OnExit, this, INFINITE, WT_EXECUTEONLYONCE);
        return true;
    }
    std::string Take() {
        std::lock_guard<std::mutex> l(mu);
        std::string s;
        s.swap(buf);
        posted = false;
        return s;
    }
    void Write(const std::string& s) {
        if (!inW || s.empty()) return;
        DWORD w;
        WriteFile(inW, s.data(), (DWORD)s.size(), &w, nullptr);
    }
    void Resize(int cols, int rows) { if (hpc) pResizePC(hpc, { (SHORT)cols, (SHORT)rows }); }
    // Cierra todo sin bloquear la ventana (ClosePseudoConsole espera a que se vacíe la salida)
    void Close() {
        if (wait) { UnregisterWaitEx(wait, INVALID_HANDLE_VALUE); wait = nullptr; }
        HPCON_ h = hpc;
        hpc = nullptr;
        if (pi.hProcess && !exited) TerminateProcess(pi.hProcess, 0);
        if (inW) { CloseHandle(inW); inW = nullptr; }
        std::thread r = std::move(reader);
        HANDLE o = outR;
        outR = nullptr;
        HANDLE hp = pi.hProcess, ht = pi.hThread;
        pi = {};
        std::thread([h, o, hp, ht](std::thread rd) {
            if (h) pClosePC(h);
            if (rd.joinable()) rd.join();
            if (o) CloseHandle(o);
            if (hp) CloseHandle(hp);
            if (ht) CloseHandle(ht);
        }, std::move(r)).detach();
    }
};

// ---------------------------------------------------------------------
//  Perfiles (shells disponibles)
// ---------------------------------------------------------------------
struct Profile { std::wstring name, cmd, icon; COLORREF color; };

static std::wstring B64(const std::string& s) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::wstring o;
    size_t i = 0;
    for (; i + 2 < s.size(); i += 3) {
        uint32_t v = ((uint8_t)s[i] << 16) | ((uint8_t)s[i + 1] << 8) | (uint8_t)s[i + 2];
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63];
    }
    if (i + 1 == s.size()) { uint32_t v = (uint8_t)s[i] << 16; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += L"=="; }
    else if (i + 2 == s.size()) { uint32_t v = ((uint8_t)s[i] << 16) | ((uint8_t)s[i + 1] << 8); o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += L'='; }
    return o;
}
// Prompt de PowerShell con colores, ruta y aviso de carpeta (OSC 9;9) para que
// los paneles nuevos abran en la misma carpeta
static std::wstring PsPromptScript() {
    std::wstring s =
        L"try{[Console]::OutputEncoding=[Text.Encoding]::UTF8}catch{}\n"
        L"function global:prompt {\n"
        L" $ok=$?; $e=[char]27\n"
        L" $p=$executionContext.SessionState.Path.CurrentLocation\n"
        L" $d=if($p.Provider.Name -eq 'FileSystem'){$p.ProviderPath}else{$p.Path}\n"
        L" $h=$d; if($h.StartsWith($HOME,[StringComparison]::OrdinalIgnoreCase)){$h='~'+$h.Substring($HOME.Length)}\n"
        L" $adm=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)\n"
        L" $u=if($adm){\"$e[1;91m\" + $env:USERNAME + ' (admin)'}else{\"$e[1;95m\" + $env:USERNAME}\n"
        L" $t=Get-Date -Format 'HH:mm'\n"
        L" $c=if($ok){\"$e[92m\"}else{\"$e[91m\"}\n"
        L" \"$e]9;9;$d$e\\\" + $u + \"$e[0m $e[90min $e[1;96m$h$e[0m $e[90m$t$e[0m`n$c\" + [char]0x276F + \"$e[0m \"\n"
        L"}\n";
    std::wstring w = s;
    std::string u16;
    for (wchar_t ch : w) { u16 += (char)(ch & 0xFF); u16 += (char)(ch >> 8); }
    return B64(u16);
}
static std::wstring FindInPath(const wchar_t* exe) {
    wchar_t out[MAX_PATH];
    if (SearchPathW(nullptr, exe, nullptr, MAX_PATH, out, nullptr)) return out;
    return L"";
}
static std::vector<Profile> g_profiles;
static bool g_fancyPrompt = true;
static void DetectProfiles() {
    g_profiles.clear();
    std::wstring sys = NativePath(WinDir() + L"\\System32") + L"\\";   // en 32 bits: Sysnative (consolas de 64 bits y WSL)
    std::wstring ps = sys + L"WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring psArgs = g_fancyPrompt ? L" -NoLogo -NoExit -EncodedCommand " + PsPromptScript() : L" -NoLogo";
    std::wstring pwsh = FindInPath(L"pwsh.exe");
    if (pwsh.empty() && FileExists(ProgramFiles64() + L"\\PowerShell\\7\\pwsh.exe")) pwsh = ProgramFiles64() + L"\\PowerShell\\7\\pwsh.exe";
    if (!pwsh.empty()) g_profiles.push_back({ L"PowerShell 7", L"\"" + pwsh + L"\"" + psArgs, L"⚡", RGB(90, 160, 255) });
    g_profiles.push_back({ L"PowerShell", L"\"" + ps + L"\"" + psArgs, L"⚡", RGB(60, 130, 230) });
    g_profiles.push_back({ L"Símbolo del sistema (CMD)", L"\"" + sys + L"cmd.exe\"", L"▣", RGB(200, 200, 200) });
    // WSL: una entrada por distribución instalada
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t sub[128];
        for (DWORD i = 0;; ++i) {
            DWORD n = 128;
            if (RegEnumKeyExW(k, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring dn = ReadRegStr(k, sub, L"DistributionName");
            if (!dn.empty()) g_profiles.push_back({ dn + L" (WSL)", L"\"" + sys + L"wsl.exe\" -d " + dn + L" --cd ~", L"🐧", RGB(240, 120, 60) });
        }
        RegCloseKey(k);
    }
    for (const wchar_t* gb : { L"%ProgramFiles%\\Git\\bin\\bash.exe", L"%ProgramFiles(x86)%\\Git\\bin\\bash.exe", L"%LOCALAPPDATA%\\Programs\\Git\\bin\\bash.exe" }) {
        std::wstring p = ExpandEnv(gb);
        if (FileExists(p)) { g_profiles.push_back({ L"Git Bash", L"\"" + p + L"\" --login -i", L"◆", RGB(240, 80, 50) }); break; }
    }
    std::wstring py = FindInPath(L"python.exe");
    if (!py.empty() && !ContainsI(py, L"WindowsApps")) g_profiles.push_back({ L"Python", L"\"" + py + L"\"", L"🐍", RGB(255, 210, 80) });
    std::wstring node = FindInPath(L"node.exe");
    if (!node.empty()) g_profiles.push_back({ L"Node.js", L"\"" + node + L"\"", L"⬢", RGB(110, 200, 90) });
}
// Prompt de CMD con colores y aviso de carpeta
static const wchar_t* kCmdPrompt = L"$E]9;9;$P$E\\$E[1;95m%USERNAME%$E[0m $E[90min$E[0m $E[1;96m$P$E[0m$_$E[92m$G$E[0m ";
