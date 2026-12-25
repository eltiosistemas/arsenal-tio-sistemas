// =====================================================================
//  vt.h - Emulador de terminal VT/xterm: pantalla, historial y parser
//  (colores 16/256/RGB, cursor, regiones de scroll, pantalla alterna,
//   ratón, pegado con corchetes, títulos OSC, dibujo de líneas DEC)
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"

// Color de celda: 0xFF000000 = por defecto, 0xFE0000nn = paleta nn, si no RGB 0x00RRGGBB
static const uint32_t COL_DEFAULT = 0xFF000000u;
static inline uint32_t ColPal(int i) { return 0xFE000000u | (uint32_t)(i & 255); }
static inline bool ColIsPal(uint32_t c) { return (c & 0xFF000000u) == 0xFE000000u; }

enum : uint16_t {
    AT_BOLD = 1, AT_DIM = 2, AT_ITALIC = 4, AT_UNDER = 8, AT_BLINK = 16, AT_INVERSE = 32, AT_HIDDEN = 64, AT_STRIKE = 128,
    AT_WIDE = 256,       // primera mitad de un carácter ancho
    AT_WCONT = 512,      // segunda mitad (no se dibuja)
    AT_DUNDER = 1024,
};

struct Cell {
    uint32_t ch = 0;            // 0 = vacía (se ve como espacio)
    uint32_t fg = COL_DEFAULT, bg = COL_DEFAULT;
    uint16_t at = 0;
};
struct Line {
    std::vector<Cell> c;
    bool wrapped = false;       // la línea sigue en la siguiente (ajuste automático)
};

// Ancho en celdas de un carácter (aproximado: CJK y emoji = 2, combinantes = 0)
static int CharWidth(uint32_t c) {
    if (c < 0x300) return 1;
    if ((c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x20E3 || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x20D0 && c <= 0x20FF)) return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) ||
        (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x1F680 && c <= 0x1F6FF) || (c >= 0x20000 && c <= 0x3FFFD) || (c >= 0x2600 && c <= 0x26FF && (c == 0x2614 || c == 0x2615 || (c >= 0x2648 && c <= 0x2653) || c == 0x267F || c == 0x2693 || c == 0x26A1 || c == 0x26AA || c == 0x26AB || c == 0x26BD || c == 0x26BE || c == 0x26C4 || c == 0x26C5 || c == 0x26CE || c == 0x26D4 || c == 0x26EA || c == 0x26F2 || c == 0x26F3 || c == 0x26F5 || c == 0x26FA || c == 0x26FD)) ||
        c == 0x2705 || c == 0x270A || c == 0x270B || c == 0x2728 || c == 0x274C || c == 0x274E || (c >= 0x2753 && c <= 0x2755) || c == 0x2757 || (c >= 0x2795 && c <= 0x2797) || c == 0x27B0 || c == 0x27BF || c == 0x2B1B || c == 0x2B1C || c == 0x2B50 || c == 0x2B55)
        return 2;
    return 1;
}

// Gráficos especiales DEC (ESC ( 0): caracteres de líneas
static uint32_t DecGraphics(uint32_t c) {
    static const uint16_t map[] = { 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA,
                                    0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7 };
    if (c >= 0x60 && c <= 0x7E) return map[c - 0x60];
    return c;
}

class Term {
public:
    int cols = 80, rows = 24;
    std::deque<Line> sb;                 // historial (líneas que salieron por arriba)
    size_t sbMax = 10000;
    std::vector<Line> scr, altScr;       // pantalla visible (y la alterna guardada)
    bool alt = false;
    int cx = 0, cy = 0;                  // cursor
    bool pendWrap = false;               // escribió en la última columna: el siguiente carácter salta de línea
    Cell pen;                            // atributos actuales (ch ignorado)
    int top = 0, bot = 23;               // región de scroll
    struct Saved { int x = 0, y = 0; Cell pen; bool origin = false; bool g0dec = false; } saved, savedAlt;
    // modos
    bool autowrap = true, cursorVisible = true, appCursor = false, appKeypad = false, bracketPaste = false, origin = false, insert = false, lnm = false;
    bool reverseVideo = false, focusReport = false;
    int mouseMode = 0;                   // 0 nada, 1000 clic, 1002 arrastre, 1003 todo
    bool mouseSgr = false;
    int cursorShape = 0;                 // 0 por defecto, 1-2 bloque, 3-4 subrayado, 5-6 barra
    bool g0dec = false, g1dec = false, shiftOut = false;
    std::vector<bool> tabs;
    std::wstring title, cwd;
    bool titleChanged = false, bell = false, cwdChanged = false;
    std::string reply;                   // respuestas para el programa (DSR, DA...)
    uint64_t gen = 0;                    // sube con cada cambio (para repintar)
    uint64_t sbPushed = 0;               // total de líneas que entraron al historial
    std::vector<uint32_t> palOverride;   // OSC 4 (no se usa para dibujar, solo se acepta)

    Term() { Resize(80, 24); }

    void Resize(int c, int r) {
        c = std::max(2, std::min(c, 1000));
        r = std::max(1, std::min(r, 500));
        if (!alt) { FitBuf(scr, c, r, true, true); if (!altScr.empty()) FitBuf(altScr, c, r, false, false); }
        else { FitBuf(scr, c, r, true, false); FitBuf(altScr, c, r, false, true); }
        cols = c; rows = r;
        top = 0; bot = r - 1;
        cx = std::min(cx, c - 1);
        cy = std::max(0, std::min(cy, r - 1));
        pendWrap = false;
        tabs.assign(c, false);
        for (int i = 8; i < c; i += 8) tabs[i] = true;
        ++gen;
    }

    // ------------------------------------------------------------------
    void Feed(const char* p, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            uint8_t b = (uint8_t)p[i];
            if (u8need) {
                if ((b & 0xC0) == 0x80) {
                    u8cp = (u8cp << 6) | (b & 0x3F);
                    if (--u8need == 0) Codepoint(u8cp);
                    continue;
                }
                u8need = 0;
                Codepoint(0xFFFD);
            }
            if (b < 0x80) Codepoint(b);
            else if ((b & 0xE0) == 0xC0) { u8cp = b & 0x1F; u8need = 1; }
            else if ((b & 0xF0) == 0xE0) { u8cp = b & 0x0F; u8need = 2; }
            else if ((b & 0xF8) == 0xF0) { u8cp = b & 0x07; u8need = 3; }
            else Codepoint(0xFFFD);
        }
        ++gen;
    }

    // Texto de una línea (historial + pantalla, índice absoluto)
    int TotalLines() const { return (int)sb.size() + rows; }
    const Line& LineAt(int abs) const { return abs < (int)sb.size() ? sb[abs] : scr[abs - sb.size()]; }
    std::wstring LineText(int abs, int from = 0, int to = -1, bool trimRight = true) const {
        const Line& l = LineAt(abs);
        if (to < 0 || to > (int)l.c.size()) to = (int)l.c.size();
        std::wstring s;
        for (int x = from; x < to; ++x) {
            const Cell& c = l.c[x];
            if (c.at & AT_WCONT) continue;
            uint32_t ch = c.ch ? c.ch : L' ';
            if (ch >= 0x10000) { ch -= 0x10000; s += (wchar_t)(0xD800 + (ch >> 10)); s += (wchar_t)(0xDC00 + (ch & 0x3FF)); }
            else s += (wchar_t)ch;
        }
        if (trimRight) while (!s.empty() && s.back() == L' ') s.pop_back();
        return s;
    }

    void Reset() {
        pen = Cell();
        autowrap = true; cursorVisible = true; appCursor = appKeypad = bracketPaste = origin = insert = lnm = reverseVideo = focusReport = false;
        mouseMode = 0; mouseSgr = false; cursorShape = 0; g0dec = g1dec = shiftOut = false;
        if (alt) { scr.swap(altScr); alt = false; }
        for (auto& l : scr) { for (auto& c : l.c) c = Cell(); l.wrapped = false; }
        cx = cy = 0; top = 0; bot = rows - 1; pendWrap = false;
        tabs.assign(cols, false);
        for (int i = 8; i < cols; i += 8) tabs[i] = true;
    }

private:
    uint32_t u8cp = 0;
    int u8need = 0;
    enum St { S_GROUND, S_ESC, S_ESCI, S_CSI, S_OSC, S_OSCESC, S_STR, S_STRESC, S_CHARSET } st = S_GROUND;
    std::vector<int> par;
    std::vector<bool> parSub;            // el parámetro iba tras ':' (subparámetro)
    int curPar = -1;
    char csiPriv = 0, csiInter = 0;
    std::wstring osc;
    int charsetSlot = 0;
    uint32_t lastPrinted = L' ';

    static bool LineEmpty(const Line& l) { for (auto& ce : l.c) if ((ce.ch && ce.ch != L' ') || ce.bg != COL_DEFAULT) return false; return true; }
    void FitBuf(std::vector<Line>& v, int c, int r, bool cursorBuf, bool toSb) {
        if (v.empty()) v.assign(r, Line());
        if ((int)v.size() > r) {
            int minKeep = cursorBuf ? cy + 1 : 0;
            while ((int)v.size() > r && (int)v.size() > minKeep && LineEmpty(v.back())) v.pop_back();
            int cut = (int)v.size() - r;
            if (cut > 0) {
                for (int i = 0; i < cut; ++i) if (toSb) PushSb(std::move(v[i]));
                v.erase(v.begin(), v.begin() + cut);
                if (cursorBuf) cy -= cut;
            }
        }
        while ((int)v.size() < r) v.push_back(Line());
        for (auto& l : v) l.c.resize(c);
    }
    void PushSb(Line&& l) {
        sb.push_back(std::move(l));
        ++sbPushed;
        while (sb.size() > sbMax) sb.pop_front();
    }
    Cell Blank() const { Cell c; c.bg = pen.bg; return c; }   // borrar usa el fondo actual (BCE)
    void ClearCells(Line& l, int a, int b) { Cell e = Blank(); for (int x = std::max(0, a); x < std::min(b, (int)l.c.size()); ++x) l.c[x] = e; }

    void ScrollUp(int n, int t, int b) {
        n = std::min(n, b - t + 1);
        for (int k = 0; k < n; ++k) {
            Line old = std::move(scr[t]);
            if (t == 0 && !alt && b == rows - 1) PushSb(std::move(old));
            for (int y = t; y < b; ++y) scr[y] = std::move(scr[y + 1]);
            scr[b] = Line();
            scr[b].c.assign(cols, Blank());
        }
    }
    void ScrollDown(int n, int t, int b) {
        n = std::min(n, b - t + 1);
        for (int k = 0; k < n; ++k) {
            for (int y = b; y > t; --y) scr[y] = std::move(scr[y - 1]);
            scr[t] = Line();
            scr[t].c.assign(cols, Blank());
        }
    }
    void LineFeed() {
        pendWrap = false;
        if (cy == bot) ScrollUp(1, top, bot);
        else if (cy < rows - 1) ++cy;
    }
    void Put(uint32_t ch) {
        if (shiftOut ? g1dec : g0dec) ch = DecGraphics(ch);
        int w = CharWidth(ch);
        if (w == 0) {   // combinante: se pega al anterior (simplificado: se ignora)
            return;
        }
        if (pendWrap) {
            if (autowrap) { scr[cy].wrapped = true; cx = 0; LineFeed(); }
            pendWrap = false;
        }
        if (w == 2 && cx == cols - 1) {   // no cabe: salta de línea
            if (autowrap) { scr[cy].c[cx] = Blank(); scr[cy].wrapped = true; cx = 0; LineFeed(); }
            else return;
        }
        Line& l = scr[cy];
        if (insert) {
            for (int x = cols - 1; x >= cx + w; --x) l.c[x] = l.c[x - w];
        }
        // si pisamos media celda ancha, limpiar la otra mitad
        if (l.c[cx].at & AT_WCONT && cx > 0) l.c[cx - 1] = Blank();
        if (l.c[cx].at & AT_WIDE && cx + 1 < cols) l.c[cx + 1] = Blank();
        Cell c = pen;
        c.ch = ch;
        c.at &= ~(AT_WIDE | AT_WCONT);
        if (w == 2) {
            c.at |= AT_WIDE;
            l.c[cx] = c;
            Cell c2 = pen;
            c2.ch = 0;
            c2.at = (uint16_t)((pen.at & ~(AT_WIDE)) | AT_WCONT);
            if (cx + 1 < cols) { if (l.c[cx + 1].at & AT_WIDE && cx + 2 < cols) l.c[cx + 2] = Blank(); l.c[cx + 1] = c2; }
        } else l.c[cx] = c;
        lastPrinted = ch;
        if (cx + w >= cols) { cx = cols - 1; pendWrap = true; }
        else cx += w;
    }

    void Codepoint(uint32_t c) {
        // controles C0 (valen en casi cualquier estado)
        if (c < 0x20 || c == 0x7F) {
            if (st == S_OSC || st == S_STR) {
                if (c == 0x07) { if (st == S_OSC) DoOsc(); st = S_GROUND; return; }
                if (c == 0x1B) { st = st == S_OSC ? S_OSCESC : S_STRESC; return; }
                if (st == S_OSC) return;
                return;
            }
            switch (c) {
            case 0x07: bell = true; return;
            case 0x08: if (cx > 0) { if (pendWrap) pendWrap = false; else --cx; } return;
            case 0x09: { pendWrap = false; int x = cx + 1; while (x < cols - 1 && !tabs[x]) ++x; cx = std::min(x, cols - 1); return; }
            case 0x0A: case 0x0B: case 0x0C: LineFeed(); if (lnm) cx = 0; return;
            case 0x0D: cx = 0; pendWrap = false; return;
            case 0x0E: shiftOut = true; return;
            case 0x0F: shiftOut = false; return;
            case 0x18: case 0x1A: st = S_GROUND; return;
            case 0x1B: st = S_ESC; csiInter = 0; return;
            case 0x7F: return;
            }
            return;
        }
        switch (st) {
        case S_GROUND: Put(c); return;
        case S_ESC:
            if (c >= 0x20 && c <= 0x2F) {   // intermedio
                if (c == '(' || c == ')') { charsetSlot = c == '(' ? 0 : 1; st = S_CHARSET; return; }
                csiInter = (char)c; st = S_ESCI; return;
            }
            st = S_GROUND;
            switch (c) {
            case '[': st = S_CSI; par.clear(); parSub.clear(); curPar = -1; csiPriv = 0; csiInter = 0; sepColon = false; return;
            case ']': st = S_OSC; osc.clear(); return;
            case 'P': case 'X': case '^': case '_': st = S_STR; return;
            case '7': SaveCursor(); return;
            case '8': RestoreCursor(); return;
            case 'D': LineFeed(); return;
            case 'E': cx = 0; LineFeed(); return;
            case 'M': pendWrap = false; if (cy == top) ScrollDown(1, top, bot); else if (cy > 0) --cy; return;
            case 'H': tabs[cx] = true; return;
            case 'c': Reset(); return;
            case '=': appKeypad = true; return;
            case '>': appKeypad = false; return;
            case '\\': return;
            }
            return;
        case S_ESCI:
            if (c >= 0x20 && c <= 0x2F) return;
            st = S_GROUND;
            if (csiInter == '#' && c == '8') {   // DECALN: llenar de E
                for (auto& l : scr) for (auto& ce : l.c) { ce = Cell(); ce.ch = 'E'; }
            }
            return;
        case S_CHARSET:
            st = S_GROUND;
            if (charsetSlot == 0) g0dec = c == '0'; else g1dec = c == '0';
            return;
        case S_CSI:
            if (c >= '0' && c <= '9') { if (curPar < 0) curPar = 0; curPar = std::min(curPar * 10 + (int)(c - '0'), 100000); return; }
            if (c == ';' || c == ':') { par.push_back(curPar); parSub.push_back(sepColon); sepColon = c == ':'; curPar = -1; return; }
            if (c >= 0x3C && c <= 0x3F) { csiPriv = (char)c; return; }
            if (c >= 0x20 && c <= 0x2F) { csiInter = (char)c; return; }
            if (c >= 0x40 && c <= 0x7E) {
                if (curPar >= 0 || !par.empty()) { par.push_back(curPar); parSub.push_back(sepColon); }
                sepColon = false;
                st = S_GROUND;
                DoCsi((char)c);
                return;
            }
            st = S_GROUND;
            return;
        case S_OSC:
            if (osc.size() < 8192) osc += (wchar_t)(c < 0x10000 ? c : 0xFFFD);
            return;
        case S_OSCESC:
            if (c == '\\') DoOsc();
            st = S_GROUND;
            return;
        case S_STR: return;
        case S_STRESC: st = c == '\\' ? S_GROUND : S_STR; return;
        }
    }
    bool sepColon = false;


    int P(size_t i, int def) const { return i < par.size() && par[i] > 0 ? par[i] : def; }
    int P0(size_t i, int def) const { return i < par.size() && par[i] >= 0 ? par[i] : def; }

    void SaveCursor() {
        Saved& s = alt ? savedAlt : saved;
        s.x = cx; s.y = cy; s.pen = pen; s.origin = origin; s.g0dec = g0dec;
    }
    void RestoreCursor() {
        Saved& s = alt ? savedAlt : saved;
        cx = std::min(s.x, cols - 1); cy = std::min(s.y, rows - 1); pen = s.pen; origin = s.origin; g0dec = s.g0dec;
        pendWrap = false;
    }
    void MoveTo(int x, int y) {
        pendWrap = false;
        if (origin) { y += top; cy = std::max(top, std::min(y, bot)); }
        else cy = std::max(0, std::min(y, rows - 1));
        cx = std::max(0, std::min(x, cols - 1));
    }
    void SetAltScreen(bool on, bool clear, bool saveCur) {
        if (on == alt) return;
        if (on) {
            if (saveCur) SaveCursor();
            if (altScr.size() != (size_t)rows) { altScr.assign(rows, Line()); for (auto& l : altScr) l.c.assign(cols, Cell()); }
            scr.swap(altScr);
            alt = true;
            if (clear) for (auto& l : scr) { l.c.assign(cols, Blank()); l.wrapped = false; }
        } else {
            scr.swap(altScr);
            alt = false;
            if (saveCur) RestoreCursor();
        }
        top = 0; bot = rows - 1;
    }
    void SetMode(bool priv, int m, bool on) {
        if (!priv) {
            if (m == 4) insert = on;
            else if (m == 20) lnm = on;
            return;
        }
        switch (m) {
        case 1: appCursor = on; break;
        case 5: reverseVideo = on; break;
        case 6: origin = on; MoveTo(0, 0); break;
        case 7: autowrap = on; break;
        case 25: cursorVisible = on; break;
        case 47: case 1047: SetAltScreen(on, m == 1047, false); break;
        case 1048: if (on) SaveCursor(); else RestoreCursor(); break;
        case 1049: SetAltScreen(on, true, true); break;
        case 1000: case 1002: case 1003: mouseMode = on ? m : 0; break;
        case 1004: focusReport = on; break;
        case 1006: mouseSgr = on; break;
        case 2004: bracketPaste = on; break;
        }
    }
    uint32_t ExtColor(size_t& i) {
        // 38;5;n  38;2;r;g;b  (también con ':' y el formato 38:2::r:g:b)
        if (i + 1 >= par.size()) return COL_DEFAULT;
        int mode = par[i + 1];
        if (mode == 5 && i + 2 < par.size()) { int n = std::max(0, par[i + 2]); i += 2; return ColPal(n); }
        if (mode == 2) {
            size_t j = i + 2;
            // 38:2::r:g:b trae un id de espacio de color (vacío) antes del rojo
            if (parSub.size() > i + 1 && parSub[i + 1]) { size_t k = j; while (k < par.size() && parSub[k]) ++k; if (k - j >= 4) ++j; }
            if (j + 2 < par.size()) {
                int r = std::max(0, par[j]) & 255, g = std::max(0, par[j + 1]) & 255, b = std::max(0, par[j + 2]) & 255;
                i = j + 2;
                return (uint32_t)((r << 16) | (g << 8) | b);
            }
            i = par.size();
        }
        return COL_DEFAULT;
    }
    void DoSgr() {
        if (par.empty()) { pen.fg = pen.bg = COL_DEFAULT; pen.at = 0; return; }
        for (size_t i = 0; i < par.size(); ++i) {
            int p = std::max(0, par[i]);
            switch (p) {
            case 0: pen.fg = pen.bg = COL_DEFAULT; pen.at = 0; break;
            case 1: pen.at |= AT_BOLD; break;
            case 2: pen.at |= AT_DIM; break;
            case 3: pen.at |= AT_ITALIC; break;
            case 4: pen.at |= AT_UNDER; if (i + 1 < par.size() && parSub.size() > i + 1 && parSub[i + 1]) { int s = par[++i]; pen.at &= ~(AT_UNDER | AT_DUNDER); if (s == 2) pen.at |= AT_DUNDER; else if (s > 0) pen.at |= AT_UNDER; } break;
            case 5: case 6: pen.at |= AT_BLINK; break;
            case 7: pen.at |= AT_INVERSE; break;
            case 8: pen.at |= AT_HIDDEN; break;
            case 9: pen.at |= AT_STRIKE; break;
            case 21: pen.at |= AT_DUNDER; break;
            case 22: pen.at &= ~(AT_BOLD | AT_DIM); break;
            case 23: pen.at &= ~AT_ITALIC; break;
            case 24: pen.at &= ~(AT_UNDER | AT_DUNDER); break;
            case 25: pen.at &= ~AT_BLINK; break;
            case 27: pen.at &= ~AT_INVERSE; break;
            case 28: pen.at &= ~AT_HIDDEN; break;
            case 29: pen.at &= ~AT_STRIKE; break;
            case 38: pen.fg = ExtColor(i); break;
            case 39: pen.fg = COL_DEFAULT; break;
            case 48: pen.bg = ExtColor(i); break;
            case 49: pen.bg = COL_DEFAULT; break;
            case 58: ExtColor(i); break;   // color de subrayado: se ignora
            default:
                if (p >= 30 && p <= 37) pen.fg = ColPal(p - 30);
                else if (p >= 40 && p <= 47) pen.bg = ColPal(p - 40);
                else if (p >= 90 && p <= 97) pen.fg = ColPal(p - 90 + 8);
                else if (p >= 100 && p <= 107) pen.bg = ColPal(p - 100 + 8);
            }
        }
    }
    void DoCsi(char f) {
        if (csiPriv == '>' || csiPriv == '=') {
            if (f == 'c' && csiPriv == '>') reply += "\x1b[>0;10;1c";
            return;
        }
        bool priv = csiPriv == '?';
        if (csiInter == ' ' && f == 'q') { cursorShape = P0(0, 0); return; }
        if (csiInter == '!' && f == 'p') { Reset(); return; }
        if (csiInter == '$' || csiInter == '"' || csiInter == '\'') return;
        Line& l = scr[cy];
        switch (f) {
        case 'A': pendWrap = false; cy = std::max(cy >= top ? top : 0, cy - P(0, 1)); break;
        case 'B': case 'e': { int y = cy + P(0, 1); if (cy <= bot) y = std::min(y, bot); pendWrap = false; cy = std::min(y, rows - 1); break; }
        case 'C': case 'a': pendWrap = false; cx = std::min(cols - 1, cx + P(0, 1)); break;
        case 'D': pendWrap = false; cx = std::max(0, cx - P(0, 1)); break;
        case 'E': { pendWrap = false; int y = cy + P(0, 1); cy = std::min(y, cy <= bot ? bot : rows - 1); cx = 0; break; }
        case 'F': { pendWrap = false; int y = cy - P(0, 1); cy = std::max(y, cy >= top ? top : 0); cx = 0; break; }
        case 'G': case '`': pendWrap = false; cx = std::max(0, std::min(cols - 1, P(0, 1) - 1)); break;
        case 'H': case 'f': MoveTo(P(1, 1) - 1, P(0, 1) - 1); break;
        case 'd': MoveTo(cx, P(0, 1) - 1); break;
        case 'I': for (int k = P(0, 1); k > 0; --k) { int x = cx + 1; while (x < cols - 1 && !tabs[x]) ++x; cx = std::min(x, cols - 1); } pendWrap = false; break;
        case 'Z': for (int k = P(0, 1); k > 0; --k) { int x = cx - 1; while (x > 0 && !tabs[x]) --x; cx = std::max(0, x); } pendWrap = false; break;
        case 'J': {
            int m = P0(0, 0);
            if (m == 0) { ClearCells(l, cx, cols); for (int y = cy + 1; y < rows; ++y) { ClearCells(scr[y], 0, cols); scr[y].wrapped = false; } }
            else if (m == 1) { ClearCells(l, 0, cx + 1); for (int y = 0; y < cy; ++y) ClearCells(scr[y], 0, cols); }
            else if (m == 2) { for (auto& ln : scr) { ClearCells(ln, 0, cols); ln.wrapped = false; } }
            else if (m == 3) { if (!alt) sb.clear(); }
            break;
        }
        case 'K': {
            int m = P0(0, 0);
            if (m == 0) { ClearCells(l, cx, cols); l.wrapped = false; }
            else if (m == 1) ClearCells(l, 0, cx + 1);
            else ClearCells(l, 0, cols);
            break;
        }
        case 'X': ClearCells(l, cx, cx + P(0, 1)); break;
        case '@': { int n = std::min(P(0, 1), cols - cx); for (int x = cols - 1; x >= cx + n; --x) l.c[x] = l.c[x - n]; ClearCells(l, cx, cx + n); break; }
        case 'P': { int n = std::min(P(0, 1), cols - cx); for (int x = cx; x < cols - n; ++x) l.c[x] = l.c[x + n]; ClearCells(l, cols - n, cols); break; }
        case 'L': if (cy >= top && cy <= bot) { ScrollDown(P(0, 1), cy, bot); cx = 0; } break;
        case 'M': if (cy >= top && cy <= bot) { ScrollUp2(P(0, 1), cy, bot); cx = 0; } break;
        case 'S': if (!priv) ScrollUp(P(0, 1), top, bot); break;
        case 'T': if (!priv && par.size() <= 1) ScrollDown(P(0, 1), top, bot); break;
        case 'b': for (int k = std::min(P(0, 1), 4096); k > 0; --k) Put(lastPrinted); break;
        case 'm': if (!priv) DoSgr(); break;
        case 'h': for (size_t i = 0; i < std::max<size_t>(1, par.size()); ++i) SetMode(priv, P0(i, 0), true); break;
        case 'l': for (size_t i = 0; i < std::max<size_t>(1, par.size()); ++i) SetMode(priv, P0(i, 0), false); break;
        case 'r': {
            if (priv) break;
            int t = P(0, 1) - 1, b = P(1, rows) - 1;
            if (t < b && b < rows) { top = t; bot = b; } else { top = 0; bot = rows - 1; }
            MoveTo(0, 0);
            break;
        }
        case 's': if (!priv) SaveCursor(); break;
        case 'u': if (!priv) RestoreCursor(); break;
        case 'g': { int m = P0(0, 0); if (m == 0) tabs[cx] = false; else if (m == 3) tabs.assign(cols, false); break; }
        case 'n':
            if (P0(0, 0) == 6) reply += "\x1b[" + std::to_string((origin ? cy - top : cy) + 1) + ";" + std::to_string(cx + 1) + (priv ? ";1R" : "R");
            else if (P0(0, 0) == 5) reply += "\x1b[0n";
            break;
        case 'c': if (P0(0, 0) == 0) reply += "\x1b[?62;22c"; break;
        case 't': {
            int m = P0(0, 0);
            if (m == 18) reply += "\x1b[8;" + std::to_string(rows) + ";" + std::to_string(cols) + "t";
            break;
        }
        }
    }
    void ScrollUp2(int n, int t, int b) {   // DL: borra líneas sin mandarlas al historial
        n = std::min(n, b - t + 1);
        for (int k = 0; k < n; ++k) {
            for (int y = t; y < b; ++y) scr[y] = std::move(scr[y + 1]);
            scr[b] = Line();
            scr[b].c.assign(cols, Blank());
        }
    }
    void DoOsc() {
        size_t sc = osc.find(L';');
        int code = _wtoi(osc.substr(0, sc).c_str());
        std::wstring arg = sc == std::wstring::npos ? L"" : osc.substr(sc + 1);
        if (code == 0 || code == 2) { title = arg; titleChanged = true; }
        else if (code == 9 && arg.size() > 2 && arg[0] == L'9' && arg[1] == L';') {   // ConEmu/Windows Terminal: carpeta actual
            std::wstring d = arg.substr(2);
            if (d.size() >= 2 && d.front() == L'"' && d.back() == L'"') d = d.substr(1, d.size() - 2);
            if (d != cwd) { cwd = d; cwdChanged = true; }
        } else if (code == 7) {   // file://host/ruta
            std::wstring u = arg;
            size_t p = u.find(L"://");
            if (p != std::wstring::npos) {
                size_t s = u.find(L'/', p + 3);
                if (s != std::wstring::npos) {
                    std::wstring path = u.substr(s);
                    if (path.size() > 3 && path[0] == L'/' && path[2] == L':') path = path.substr(1);
                    for (auto& ch : path) if (ch == L'/') ch = L'\\';
                    if (path != cwd) { cwd = path; cwdChanged = true; }
                }
            }
        }
    }
};
