// =====================================================================
//  deflate.h - Compresor DEFLATE propio (RFC 1951) y CRC-32
//
//  - LZ77 con cadenas de hash (ventana de 32 KB) + Huffman dinámico.
//  - Cada bloque elige lo más pequeño: Huffman dinámico, fijo o sin comprimir.
//  - Se comprime por trozos de 1 MB que pueden ir en hilos distintos (como pigz):
//    cada trozo recibe los últimos 32 KB del anterior como diccionario y termina
//    alineado a byte, así que pegar los trozos da un flujo DEFLATE válido.
// =====================================================================
#pragma once
#include "comun.h"

// ---------------------------------------------------------------------
//  CRC-32 (polinomio de ZIP), "slicing by 8"
// ---------------------------------------------------------------------
static uint32_t g_crcT[8][256];

static void CrcInit() {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crcT[0][i] = c;
    }
    for (uint32_t i = 0; i < 256; ++i)
        for (int t = 1; t < 8; ++t) g_crcT[t][i] = (g_crcT[t - 1][i] >> 8) ^ g_crcT[0][g_crcT[t - 1][i] & 0xFF];
}

static uint32_t Crc32(uint32_t crc, const uint8_t* p, size_t n) {
    crc = ~crc;
    while (n >= 8) {
        uint32_t a, b;
        memcpy(&a, p, 4);
        memcpy(&b, p + 4, 4);
        a ^= crc;
        crc = g_crcT[7][a & 0xFF] ^ g_crcT[6][(a >> 8) & 0xFF] ^ g_crcT[5][(a >> 16) & 0xFF] ^ g_crcT[4][a >> 24] ^
              g_crcT[3][b & 0xFF] ^ g_crcT[2][(b >> 8) & 0xFF] ^ g_crcT[1][(b >> 16) & 0xFF] ^ g_crcT[0][b >> 24];
        p += 8;
        n -= 8;
    }
    while (n--) crc = g_crcT[0][(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// ---------------------------------------------------------------------
//  Tablas de longitudes y distancias
// ---------------------------------------------------------------------
static const uint16_t kLenBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const uint8_t kClOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static uint8_t g_lenCode[259];     // longitud (3..258) -> índice 0..28
static uint8_t g_distCode[32769];  // distancia (1..32768) -> código 0..29

static void DeflateInit() {
    for (int c = 0; c < 29; ++c) {
        int top = c == 28 ? 258 : kLenBase[c] + (1 << kLenExtra[c]) - 1;
        if (c == 27) top = 257;
        for (int l = kLenBase[c]; l <= top && l <= 258; ++l) g_lenCode[l] = (uint8_t)c;
    }
    g_lenCode[258] = 28;
    for (int c = 0; c < 30; ++c)
        for (int d = kDistBase[c]; d < kDistBase[c] + (1 << kDistExtra[c]) && d <= 32768; ++d) g_distCode[d] = (uint8_t)c;
    CrcInit();
}

// ---------------------------------------------------------------------
//  Escritura de bits (LSB primero, como pide DEFLATE)
// ---------------------------------------------------------------------
struct BitWriter {
    std::vector<uint8_t>& out;
    uint64_t acc = 0;
    int n = 0;
    explicit BitWriter(std::vector<uint8_t>& o) : out(o) {}
    void put(uint32_t bits, int len) {
        acc |= (uint64_t)bits << n;
        n += len;
        if (n >= 32) {
            uint8_t b[4] = { (uint8_t)acc, (uint8_t)(acc >> 8), (uint8_t)(acc >> 16), (uint8_t)(acc >> 24) };
            out.insert(out.end(), b, b + 4);
            acc >>= 32;
            n -= 32;
        }
    }
    void align() {
        while (n > 0) { out.push_back((uint8_t)acc); acc >>= 8; n -= 8; }
        acc = 0;
        n = 0;
    }
};

// ---------------------------------------------------------------------
//  Huffman: longitudes limitadas y códigos canónicos
// ---------------------------------------------------------------------
static void BuildLengths(const uint32_t* freqIn, int n, int maxLen, uint8_t* lens) {
    std::vector<uint32_t> f(freqIn, freqIn + n);
    // DEFLATE (y zlib) quieren al menos dos códigos con longitud > 0
    int nz = 0;
    for (int i = 0; i < n; ++i) if (f[i]) nz++;
    for (int i = 0; nz < 2 && i < n; ++i) if (!f[i]) { f[i] = 1; nz++; }
    struct Node { uint32_t w; int l, r; };
    for (;;) {
        std::vector<Node> nodes;
        nodes.reserve(2 * n);
        for (int i = 0; i < n; ++i)
            if (f[i]) { nodes.push_back({ f[i], -1, i }); }
        int leaves = (int)nodes.size();
        auto cmp = [&](int a, int b) { return nodes[a].w > nodes[b].w || (nodes[a].w == nodes[b].w && a > b); };
        std::vector<int> heap(leaves);
        for (int i = 0; i < leaves; ++i) heap[i] = i;
        std::make_heap(heap.begin(), heap.end(), cmp);
        while (heap.size() > 1) {
            std::pop_heap(heap.begin(), heap.end(), cmp);
            int a = heap.back(); heap.pop_back();
            std::pop_heap(heap.begin(), heap.end(), cmp);
            int b = heap.back(); heap.pop_back();
            nodes.push_back({ nodes[a].w + nodes[b].w, a, b });
            heap.push_back((int)nodes.size() - 1);
            std::push_heap(heap.begin(), heap.end(), cmp);
        }
        // Profundidades (los nodos internos se crearon después de sus hijos)
        std::vector<int> depth(nodes.size(), 0);
        int maxD = 0;
        for (int i = (int)nodes.size() - 1; i >= leaves; --i) {
            depth[nodes[i].l] = depth[i] + 1;
            depth[nodes[i].r] = depth[i] + 1;
        }
        memset(lens, 0, n);
        for (int i = 0; i < leaves; ++i) { lens[nodes[i].r] = (uint8_t)depth[i]; maxD = std::max(maxD, depth[i]); }
        if (maxD <= maxLen) return;
        for (int i = 0; i < n; ++i) if (f[i]) f[i] = (f[i] >> 1) | 1;   // aplanar y repetir
    }
}

static void MakeCodes(const uint8_t* lens, int n, uint16_t* codes) {
    int blCount[16] = {}, next[16] = {};
    for (int i = 0; i < n; ++i) blCount[lens[i]]++;
    blCount[0] = 0;
    int code = 0;
    for (int b = 1; b < 16; ++b) { code = (code + blCount[b - 1]) << 1; next[b] = code; }
    for (int i = 0; i < n; ++i) {
        int l = lens[i];
        if (!l) { codes[i] = 0; continue; }
        uint32_t c = (uint32_t)next[l]++, r = 0;
        for (int k = 0; k < l; ++k) { r = (r << 1) | (c & 1); c >>= 1; }
        codes[i] = (uint16_t)r;
    }
}

// ---------------------------------------------------------------------
//  Compresión de un trozo
// ---------------------------------------------------------------------
struct LzSym { uint16_t v; uint16_t dist; };   // dist = 0: literal v; si no: longitud v

struct DeflateLevel { int chain, nice, lazy; bool useLazy; };
static DeflateLevel LevelParams(int level) {
    switch (level) {
    case 1: return { 6, 32, 0, false };       // rápido
    case 3: return { 1024, 258, 258, true };  // máximo
    default: return { 96, 128, 32, true };    // normal
    }
}

static void EmitStored(BitWriter& bw, const uint8_t* p, size_t len, bool final) {
    do {
        size_t n = std::min<size_t>(len, 65535);
        bool last = final && n == len;
        bw.put(last ? 1 : 0, 1);
        bw.put(0, 2);
        bw.align();
        uint16_t L = (uint16_t)n, NL = (uint16_t)~L;
        uint8_t h[4] = { (uint8_t)L, (uint8_t)(L >> 8), (uint8_t)NL, (uint8_t)(NL >> 8) };
        bw.out.insert(bw.out.end(), h, h + 4);
        bw.out.insert(bw.out.end(), p, p + n);
        p += n;
        len -= n;
    } while (len);
}

static void EmitBlock(BitWriter& bw, const LzSym* s, size_t ns, const uint8_t* raw, size_t rawLen, bool final) {
    uint32_t lf[286] = {}, df[30] = {};
    for (size_t i = 0; i < ns; ++i) {
        if (!s[i].dist) lf[s[i].v]++;
        else { lf[257 + g_lenCode[s[i].v]]++; df[g_distCode[s[i].dist]]++; }
    }
    lf[256] = 1;
    uint8_t ll[286], dl[30];
    BuildLengths(lf, 286, 15, ll);
    BuildLengths(df, 30, 15, dl);
    int hlit = 286; while (hlit > 257 && !ll[hlit - 1]) hlit--;
    int hdist = 30; while (hdist > 1 && !dl[hdist - 1]) hdist--;

    // Longitudes juntas, codificadas con repeticiones (16, 17, 18)
    std::vector<uint8_t> all(ll, ll + hlit);
    all.insert(all.end(), dl, dl + hdist);
    struct Cl { uint8_t sym, extra; };
    std::vector<Cl> rle;
    for (size_t i = 0; i < all.size();) {
        uint8_t v = all[i];
        size_t run = 1;
        while (i + run < all.size() && all[i + run] == v) run++;
        size_t r = run;
        if (v == 0) {
            while (r >= 11) { size_t k = std::min<size_t>(r, 138); rle.push_back({ 18, (uint8_t)(k - 11) }); r -= k; }
            if (r >= 3) { rle.push_back({ 17, (uint8_t)(r - 3) }); r = 0; }
            while (r--) rle.push_back({ 0, 0 });
        } else {
            rle.push_back({ v, 0 });
            r--;
            while (r >= 3) { size_t k = std::min<size_t>(r, 6); rle.push_back({ 16, (uint8_t)(k - 3) }); r -= k; }
            while (r--) rle.push_back({ v, 0 });
        }
        i += run;
    }
    uint32_t cf[19] = {};
    for (auto& c : rle) cf[c.sym]++;
    uint8_t cl[19];
    BuildLengths(cf, 19, 7, cl);
    int hclen = 19; while (hclen > 4 && !cl[kClOrder[hclen - 1]]) hclen--;

    // Coste de cada opción (en bits)
    uint64_t body = 0, fixedBody = 0;
    for (int i = 0; i < 286; ++i) {
        if (!lf[i]) continue;
        int extra = i > 256 ? kLenExtra[i - 257] : 0;
        body += (uint64_t)lf[i] * (ll[i] + extra);
        int fl = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        fixedBody += (uint64_t)lf[i] * (fl + extra);
    }
    for (int i = 0; i < 30; ++i) if (df[i]) { body += (uint64_t)df[i] * (dl[i] + kDistExtra[i]); fixedBody += (uint64_t)df[i] * (5 + kDistExtra[i]); }
    uint64_t hdr = 3 + 5 + 5 + 4 + 3 * hclen;
    for (auto& c : rle) hdr += cl[c.sym] + (c.sym == 16 ? 2 : c.sym == 17 ? 3 : c.sym == 18 ? 7 : 0);
    uint64_t dynCost = hdr + body, fixCost = 3 + fixedBody;
    uint64_t storedCost = (rawLen + 5 * (rawLen / 65535 + 1)) * 8 + 8;

    if (storedCost <= dynCost && storedCost <= fixCost) { EmitStored(bw, raw, rawLen, final); return; }

    uint8_t useL[286], useD[30];
    bool fixed = fixCost < dynCost;
    if (fixed) {
        for (int i = 0; i < 286; ++i) useL[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        for (int i = 0; i < 30; ++i) useD[i] = 5;
        bw.put(final ? 1 : 0, 1);
        bw.put(1, 2);
    } else {
        memcpy(useL, ll, 286);
        memcpy(useD, dl, 30);
        bw.put(final ? 1 : 0, 1);
        bw.put(2, 2);
        bw.put(hlit - 257, 5);
        bw.put(hdist - 1, 5);
        bw.put(hclen - 4, 4);
        for (int i = 0; i < hclen; ++i) bw.put(cl[kClOrder[i]], 3);
        uint16_t cc[19];
        MakeCodes(cl, 19, cc);
        for (auto& c : rle) {
            bw.put(cc[c.sym], cl[c.sym]);
            if (c.sym == 16) bw.put(c.extra, 2);
            else if (c.sym == 17) bw.put(c.extra, 3);
            else if (c.sym == 18) bw.put(c.extra, 7);
        }
    }
    uint16_t lc[286], dc[30];
    MakeCodes(useL, 286, lc);
    MakeCodes(useD, 30, dc);
    for (size_t i = 0; i < ns; ++i) {
        if (!s[i].dist) { bw.put(lc[s[i].v], useL[s[i].v]); continue; }
        int li = g_lenCode[s[i].v];
        bw.put(lc[257 + li], useL[257 + li]);
        if (kLenExtra[li]) bw.put(s[i].v - kLenBase[li], kLenExtra[li]);
        int di = g_distCode[s[i].dist];
        bw.put(dc[di], useD[di]);
        if (kDistExtra[di]) bw.put(s[i].dist - kDistBase[di], kDistExtra[di]);
    }
    bw.put(lc[256], useL[256]);
}

// buf = [diccionario (dictLen bytes) | datos]. Añade a "out" los bytes DEFLATE de los datos.
// final = último trozo del archivo (marca BFINAL); si no, termina con un bloque vacío alineado.
static void DeflateChunk(const uint8_t* buf, size_t dictLen, size_t total, bool final, int level, std::vector<uint8_t>& out) {
    BitWriter bw(out);
    const int WBITS = 15, WSIZE = 1 << WBITS, WMASK = WSIZE - 1, HBITS = 16;
    const int n = (int)total, start = (int)dictLen;
    if (n == start) {   // sin datos
        if (final) { bw.put(1, 1); bw.put(1, 2); bw.put(0, 7); }
        else { bw.put(0, 1); bw.put(0, 2); bw.align(); uint8_t e[4] = { 0, 0, 0xFF, 0xFF }; out.insert(out.end(), e, e + 4); }
        bw.align();
        return;
    }
    std::vector<LzSym> syms;
    syms.reserve((n - start) / 2 + 16);
    std::vector<size_t> blockRaw;   // posición de inicio en bytes de cada bloque de símbolos
    std::vector<size_t> blockSym;

    if (level > 0) {
        DeflateLevel P = LevelParams(level);
        std::vector<int> head(1 << HBITS, -1), prev(WSIZE, -1);
        auto H = [&](int p) -> uint32_t {
            uint32_t v = (uint32_t)buf[p] | ((uint32_t)buf[p + 1] << 8) | ((uint32_t)buf[p + 2] << 16);
            return (v * 2654435761u) >> (32 - HBITS);
        };
        auto insert = [&](int p) {
            if (p + 3 > n) return;
            uint32_t h = H(p);
            prev[p & WMASK] = head[h];
            head[h] = p;
        };
        auto find = [&](int p, int& bestLen, int& bestDist) {
            bestLen = 0;
            bestDist = 0;
            if (p + 3 > n) return;
            int maxLen = std::min(258, n - p);
            int cand = head[H(p)];
            int chain = P.chain;
            const uint8_t* s = buf + p;
            while (cand >= 0 && p - cand <= WSIZE && chain-- > 0) {
                const uint8_t* c = buf + cand;
                if (c[bestLen] == s[bestLen] && c[0] == s[0] && c[1] == s[1] && c[2] == s[2]) {
                    int l = 3;
                    while (l < maxLen && c[l] == s[l]) l++;
                    if (l > bestLen) {
                        bestLen = l;
                        bestDist = p - cand;
                        if (l >= P.nice || l == maxLen) break;
                    }
                }
                int nx = prev[cand & WMASK];
                if (nx >= cand) break;
                cand = nx;
            }
            if (bestLen < 3) bestLen = 0;
        };
        // El diccionario entra en las tablas de hash, pero no se emite
        for (int p = std::max(0, start - WSIZE); p < start; ++p) insert(p);

        int pos = start;
        // Corta un bloque nuevo cada ~48K símbolos (rawPos = byte que corresponde al próximo símbolo)
        auto markBlock = [&](int rawPos) {
            if (blockSym.empty() || syms.size() - blockSym.back() >= 49152) {
                blockSym.push_back(syms.size());
                blockRaw.push_back((size_t)rawPos);
            }
        };
        if (!P.useLazy) {
            while (pos < n) {
                markBlock(pos);
                int len, dist;
                find(pos, len, dist);
                insert(pos);
                if (len) {
                    syms.push_back({ (uint16_t)len, (uint16_t)dist });
                    int end = pos + len;
                    if (len <= 32) for (int k = pos + 1; k < end; ++k) insert(k);
                    pos = end;
                } else {
                    syms.push_back({ buf[pos], 0 });
                    pos++;
                }
            }
        } else {
            bool avail = false;
            int pLen = 0, pDist = 0;
            while (pos < n) {
                if (!avail) markBlock(pos);
                else if (pLen < 3) markBlock(pos - 1);   // el pendiente será un literal
                int cLen = 0, cDist = 0;
                if (!(avail && pLen >= P.lazy)) find(pos, cLen, cDist);
                insert(pos);
                if (avail && pLen >= 3 && cLen <= pLen) {
                    syms.push_back({ (uint16_t)pLen, (uint16_t)pDist });
                    int end = pos - 1 + pLen;
                    for (int k = pos + 1; k < end; ++k) insert(k);
                    pos = end;
                    avail = false;
                    pLen = 0;
                    continue;
                }
                if (avail) syms.push_back({ buf[pos - 1], 0 });
                avail = true;
                pLen = cLen;
                pDist = cDist;
                pos++;
            }
            if (avail) syms.push_back({ buf[n - 1], 0 });
        }
    }

    if (syms.empty()) {   // nivel 0: todo sin comprimir
        EmitStored(bw, buf + start, n - start, final);
    } else {
        for (size_t b = 0; b < blockSym.size(); ++b) {
            size_t s0 = blockSym[b], s1 = b + 1 < blockSym.size() ? blockSym[b + 1] : syms.size();
            size_t r0 = blockRaw[b], r1 = b + 1 < blockRaw.size() ? blockRaw[b + 1] : (size_t)n;
            bool last = final && b + 1 == blockSym.size();
            EmitBlock(bw, syms.data() + s0, s1 - s0, buf + r0, r1 - r0, last);
        }
    }
    if (!final) {   // bloque vacío sin comprimir = alinea a byte (como Z_SYNC_FLUSH)
        bw.put(0, 1);
        bw.put(0, 2);
        bw.align();
        uint8_t e[4] = { 0, 0, 0xFF, 0xFF };
        out.insert(out.end(), e, e + 4);
    }
    bw.align();
}
