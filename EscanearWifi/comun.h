// =====================================================================
//  comun.h - Cabeceras, globales y utilidades de EscanearWifi
// =====================================================================
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601   // Windows 7 o superior
#endif
#ifndef WINVER
#define WINVER _WIN32_WINNT
#endif
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>
#include <wlanapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <ole2.h>
#include <olectl.h>
#include <uxtheme.h>

#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

static const wchar_t* kCredit = L"Created by @tio.sistemas (TikTok)";

static HINSTANCE g_hInst;
static HWND  g_hWnd;
static HFONT g_hFont, g_hFontBold, g_hFontSmall;
static double g_scale = 1.0;

static int S(int v) { return (int)(v * g_scale + 0.5); }

static const COLORREF CLR_DEF = 0xFE000000;   // "color por defecto" en una celda

static std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[2048];
    va_list ap;
    va_start(ap, f);
    _vsnwprintf(b, 2047, f, ap);
    va_end(ap);
    b[2047] = 0;
    return b;
}

static std::wstring Lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) {   // no es UTF-8 válido: se lee como Latin-1
        std::wstring w;
        for (unsigned char c : s) w += (wchar_t)c;
        return w;
    }
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}

static std::wstring NowStamp(const wchar_t* fmt = L"%04d-%02d-%02d_%02d-%02d-%02d") {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Fmt(fmt, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

static void CopyToClipboard(const std::wstring& s) {
    if (!OpenClipboard(g_hWnd)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
        memcpy(GlobalLock(h), s.c_str(), bytes);
        GlobalUnlock(h);
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
    }
    CloseClipboard();
}
