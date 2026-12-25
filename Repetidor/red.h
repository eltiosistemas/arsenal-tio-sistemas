// =====================================================================
//  red.h - Motor del Repetidor
//  - Conexión TCP (IPv4/IPv6) con tiempo límite y cancelación.
//  - TLS con SChannel (el TLS de Windows), validando el certificado a mano
//    para poder explicar el error o ignorarlo (sitios de prueba).
//  - Envía la petición EXACTAMENTE como se escribió y lee la respuesta:
//    Content-Length, chunked o hasta que cierre. Descomprime gzip/deflate.
//  - Medición de tiempos: DNS, TCP, TLS, espera, descarga.
//  - URL y "curl" -> petición; petición -> curl.
// =====================================================================
#pragma once
#include "comun.h"
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#include <thread>
#include <mutex>
#include <chrono>

enum { WM_APP_RESP = WM_APP + 20 };

static double NowMs() {
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static std::string LowerA(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static std::string TrimA(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
static std::wstring SockErr(int e) {
    switch (e) {
    case WSAECONNREFUSED: return L"Conexión rechazada (el puerto está cerrado)";
    case WSAETIMEDOUT: return L"Tiempo agotado: el servidor no responde";
    case WSAEHOSTUNREACH: case WSAENETUNREACH: return L"No hay ruta hasta el servidor";
    case WSAECONNRESET: return L"El servidor cortó la conexión (reset)";
    case WSAHOST_NOT_FOUND: case WSANO_DATA: return L"No existe ese dominio (DNS)";
    case WSATRY_AGAIN: return L"Fallo temporal de DNS";
    }
    return Fmt(L"Error de red %d", e);
}

// ---------------------------------------------------------------------
//  Inflate (deflate de RFC 1951) para gzip / deflate
// ---------------------------------------------------------------------
struct Inflater {
    const uint8_t* in;
    size_t n, pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    std::string* out;
    bool err = false;
    size_t maxOut;
    struct Huff { uint16_t count[16]; uint16_t sym[320]; };

    int Bits(int need) {
        uint32_t v = bitbuf;
        while (bitcnt < need) {
            if (pos >= n) { err = true; return 0; }
            v |= (uint32_t)in[pos++] << bitcnt;
            bitcnt += 8;
        }
        bitbuf = v >> need;
        bitcnt -= need;
        return (int)(v & ((1u << need) - 1));
    }
    static bool Build(Huff& h, const uint8_t* len, int nsym) {
        uint16_t offs[16];
        memset(h.count, 0, sizeof(h.count));
        for (int i = 0; i < nsym; ++i) h.count[len[i]]++;
        if (h.count[0] == nsym) return true;
        int left = 1;
        for (int l = 1; l < 16; ++l) { left <<= 1; left -= h.count[l]; if (left < 0) return false; }
        offs[1] = 0;
        for (int l = 1; l < 15; ++l) offs[l + 1] = (uint16_t)(offs[l] + h.count[l]);
        for (int i = 0; i < nsym; ++i) if (len[i]) h.sym[offs[len[i]]++] = (uint16_t)i;
        return true;
    }
    int Decode(const Huff& h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= Bits(1);
            if (err) return -1;
            int count = h.count[l];
            if (code - count < first) return h.sym[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        err = true;
        return -1;
    }
    bool Codes(const Huff& lc, const Huff& dc) {
        static const uint16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
        static const uint8_t lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
        static const uint16_t dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
        static const uint8_t dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
        for (;;) {
            int s = Decode(lc);
            if (s < 0 || err) return false;
            if (s < 256) { out->push_back((char)s); if (out->size() > maxOut) return false; }
            else if (s == 256) return true;
            else {
                s -= 257;
                if (s >= 29) return false;
                int len = lbase[s] + Bits(lext[s]);
                int d = Decode(dc);
                if (d < 0 || d >= 30) return false;
                size_t dist = dbase[d] + Bits(dext[d]);
                if (err || dist > out->size()) return false;
                size_t from = out->size() - dist;
                for (int i = 0; i < len; ++i) out->push_back((*out)[from + i]);
                if (out->size() > maxOut) return false;
            }
        }
    }
    bool Run() {
        int last;
        do {
            last = Bits(1);
            int type = Bits(2);
            if (err) return false;
            if (type == 0) {   // sin comprimir
                bitbuf = 0;
                bitcnt = 0;
                if (pos + 4 > n) return false;
                unsigned len = in[pos] | (in[pos + 1] << 8);
                unsigned nlen = in[pos + 2] | (in[pos + 3] << 8);
                pos += 4;
                if (len != (~nlen & 0xFFFF) || pos + len > n) return false;
                out->append((const char*)in + pos, len);
                pos += len;
            } else if (type == 1) {   // Huffman fijo
                static Huff lc, dc;
                static bool built = false;
                if (!built) {
                    uint8_t l[288];
                    int i = 0;
                    for (; i < 144; ++i) l[i] = 8;
                    for (; i < 256; ++i) l[i] = 9;
                    for (; i < 280; ++i) l[i] = 7;
                    for (; i < 288; ++i) l[i] = 8;
                    Build(lc, l, 288);
                    for (i = 0; i < 30; ++i) l[i] = 5;
                    Build(dc, l, 30);
                    built = true;
                }
                if (!Codes(lc, dc)) return false;
            } else if (type == 2) {   // Huffman dinámico
                static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
                int nlen = Bits(5) + 257, ndist = Bits(5) + 1, ncode = Bits(4) + 4;
                if (err || nlen > 286 || ndist > 30) return false;
                uint8_t l[320] = {};
                for (int i = 0; i < ncode; ++i) l[order[i]] = (uint8_t)Bits(3);
                Huff hc, lc, dc;
                if (!Build(hc, l, 19)) return false;
                int idx = 0;
                uint8_t ll[320] = {};
                while (idx < nlen + ndist) {
                    int s = Decode(hc);
                    if (s < 0 || err) return false;
                    if (s < 16) ll[idx++] = (uint8_t)s;
                    else {
                        int rep, val = 0;
                        if (s == 16) { if (!idx) return false; val = ll[idx - 1]; rep = 3 + Bits(2); }
                        else if (s == 17) rep = 3 + Bits(3);
                        else rep = 11 + Bits(7);
                        if (idx + rep > nlen + ndist) return false;
                        while (rep--) ll[idx++] = (uint8_t)val;
                    }
                }
                if (!Build(lc, ll, nlen) || !Build(dc, ll + nlen, ndist)) return false;
                if (!Codes(lc, dc)) return false;
            } else return false;
        } while (!last);
        return !err;
    }
};

// gzip, zlib o deflate crudo -> texto. false si no se pudo.
static bool Decompress(const std::string& src, const std::string& enc, std::string& out, size_t maxOut = 256u << 20) {
    const uint8_t* p = (const uint8_t*)src.data();
    size_t n = src.size(), start = 0;
    if (enc == "gzip" || enc == "x-gzip") {
        if (n < 18 || p[0] != 0x1F || p[1] != 0x8B || p[2] != 8) return false;
        int fl = p[3];
        start = 10;
        if (fl & 4) { if (start + 2 > n) return false; start += 2 + (p[start] | (p[start + 1] << 8)); }
        if (fl & 8) { while (start < n && p[start]) start++; start++; }
        if (fl & 16) { while (start < n && p[start]) start++; start++; }
        if (fl & 2) start += 2;
        if (start >= n) return false;
    } else if (enc == "deflate") {
        if (n >= 2 && (p[0] & 0x0F) == 8 && ((p[0] << 8) | p[1]) % 31 == 0) start = 2;   // envoltorio zlib
    } else return false;
    Inflater f;
    f.in = p + start;
    f.n = n - start;
    f.out = &out;
    f.maxOut = maxOut;
    out.clear();
    return f.Run();
}

// ---------------------------------------------------------------------
//  TLS con SChannel
// ---------------------------------------------------------------------
struct Tls {
    CredHandle cred{};
    CtxtHandle ctx{};
    bool haveCred = false, haveCtx = false, server = false, closed = false;
    SecPkgContext_StreamSizes sizes{};
    std::string enc;     // datos cifrados recibidos aún sin procesar
    std::string plain;   // datos ya descifrados aún sin entregar
    ~Tls() {
        if (haveCtx) DeleteSecurityContext(&ctx);
        if (haveCred) FreeCredentialsHandle(&cred);
    }
};

struct Conn {
    SOCKET s = INVALID_SOCKET;
    bool tls = false;
    Tls t;
    std::atomic<bool>* cancel = nullptr;
    ~Conn() { if (s != INVALID_SOCKET) closesocket(s); }

    bool SendRaw(const char* d, size_t n) {
        while (n) {
            int k = send(s, d, (int)std::min<size_t>(n, 1 << 20), 0);
            if (k <= 0) return false;
            d += k;
            n -= (size_t)k;
        }
        return true;
    }
    int RecvRaw(char* b, int n) { return recv(s, b, n, 0); }

    bool Send(const std::string& d) {
        if (!tls) return SendRaw(d.data(), d.size());
        size_t off = 0;
        std::vector<char> buf(t.sizes.cbHeader + t.sizes.cbMaximumMessage + t.sizes.cbTrailer);
        while (off < d.size()) {
            size_t k = std::min<size_t>(d.size() - off, t.sizes.cbMaximumMessage);
            memcpy(buf.data() + t.sizes.cbHeader, d.data() + off, k);
            SecBuffer b[4] = {
                { t.sizes.cbHeader, SECBUFFER_STREAM_HEADER, buf.data() },
                { (ULONG)k, SECBUFFER_DATA, buf.data() + t.sizes.cbHeader },
                { t.sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, buf.data() + t.sizes.cbHeader + k },
                { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc desc = { SECBUFFER_VERSION, 4, b };
            if (EncryptMessage(&t.ctx, 0, &desc, 0) != SEC_E_OK) return false;
            if (!SendRaw(buf.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer)) return false;
            off += k;
        }
        return true;
    }

    // Descifra todos los registros TLS completos que ya hay en t.enc (sin leer del socket).
    // Así, cuando vuelve, en t.enc solo queda un registro a medias y select() es fiable.
    // Devuelve false si hubo un error de TLS.
    bool DecryptPending() {
        while (!t.enc.empty() && !t.closed) {
            SecBuffer b[4] = { { (ULONG)t.enc.size(), SECBUFFER_DATA, &t.enc[0] }, { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc desc = { SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS st = DecryptMessage(&t.ctx, &desc, 0, nullptr);
            if (st == SEC_E_INCOMPLETE_MESSAGE) return true;
            if (st != SEC_E_OK && st != SEC_I_RENEGOTIATE && st != SEC_I_CONTEXT_EXPIRED) return false;
            std::string extra;
            for (auto& x : b) {
                if (x.BufferType == SECBUFFER_DATA && x.cbBuffer) t.plain.append((char*)x.pvBuffer, x.cbBuffer);
                if (x.BufferType == SECBUFFER_EXTRA && x.cbBuffer) extra.assign((char*)x.pvBuffer, x.cbBuffer);
            }
            t.enc.swap(extra);
            if (st == SEC_I_CONTEXT_EXPIRED) { t.closed = true; return true; }   // close_notify
            if (st == SEC_I_RENEGOTIATE && !t.server) {   // mensajes post-handshake (tickets de TLS 1.3)
                SecBuffer ib[2] = { { (ULONG)t.enc.size(), SECBUFFER_TOKEN, t.enc.empty() ? nullptr : &t.enc[0] }, { 0, SECBUFFER_EMPTY, nullptr } };
                SecBufferDesc idesc = { SECBUFFER_VERSION, 2, ib };
                SecBuffer ob[1] = { { 0, SECBUFFER_TOKEN, nullptr } };
                SecBufferDesc odesc = { SECBUFFER_VERSION, 1, ob };
                DWORD fl = 0;
                InitializeSecurityContextW(&t.cred, &t.ctx, nullptr, ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM,
                                           0, 0, &idesc, 0, nullptr, &odesc, &fl, nullptr);
                if (ob[0].pvBuffer) { if (ob[0].cbBuffer) SendRaw((char*)ob[0].pvBuffer, ob[0].cbBuffer); FreeContextBuffer(ob[0].pvBuffer); }
                t.enc = ib[1].BufferType == SECBUFFER_EXTRA ? t.enc.substr(t.enc.size() - ib[1].cbBuffer) : std::string();
            }
        }
        return true;
    }

    // Añade a out los bytes recibidos (descifrados). Devuelve cuántos (0 = cerró, <0 = error)
    int Recv(std::string& out) {
        char b[65536];
        if (!tls) {
            int k = RecvRaw(b, sizeof(b));
            if (k > 0) out.append(b, k);
            return k;
        }
        for (;;) {
            if (!DecryptPending()) return -1;
            if (!t.plain.empty()) { int k = (int)t.plain.size(); out += t.plain; t.plain.clear(); return k; }
            if (t.closed) return 0;
            int k = RecvRaw(b, sizeof(b));
            if (k <= 0) return k;
            t.enc.append(b, k);
        }
    }
    // ¿Hay datos ya descifrados esperando? (para no quedarse bloqueado en select)
    bool HasBuffered() { return tls && (!t.plain.empty() || t.closed); }
};
struct TlsInfo { std::wstring proto, cipher, subject, issuer, expiry, status, altNames; bool valid = true; };

static std::wstring CertErrText(DWORD e) {
    switch (e) {
    case (DWORD)CERT_E_UNTRUSTEDROOT: return L"autoridad (CA) no confiable o autofirmado";
    case (DWORD)CERT_E_EXPIRED: return L"certificado CADUCADO";
    case (DWORD)CERT_E_CN_NO_MATCH: return L"el certificado es de otro dominio";
    case (DWORD)CERT_E_UNTRUSTEDCA: return L"cadena no confiable";
    case (DWORD)CERT_E_REVOKED: return L"certificado REVOCADO";
    case (DWORD)CERT_E_WRONG_USAGE: return L"uso no permitido";
    case (DWORD)TRUST_E_CERT_SIGNATURE: return L"firma no válida";
    case (DWORD)CERT_E_CHAINING: return L"no se pudo construir la cadena";
    }
    return Fmt(L"error 0x%08X", e);
}

static bool TlsHandshake(Conn& c, const std::wstring& host, bool ignoreCert, TlsInfo& info, std::wstring& err) {
    Tls& t = c.t;
    SCHANNEL_CRED sc = {};
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    TimeStamp ts;
    if (AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, nullptr, &sc, nullptr, nullptr, &t.cred, &ts) != SEC_E_OK) {
        err = L"No se pudo iniciar TLS (SChannel)";
        return false;
    }
    t.haveCred = true;
    DWORD req = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;
    bool sni = true;
    for (wchar_t ch : host) if (!(iswdigit(ch) || ch == L'.' || ch == L':')) sni = true;
    std::string in;
    bool first = true;
    for (int round = 0; round < 64; ++round) {
        if (c.cancel && *c.cancel) { err = L"Cancelado"; return false; }
        SecBuffer ib[2] = { { (ULONG)in.size(), SECBUFFER_TOKEN, in.empty() ? nullptr : &in[0] }, { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc idesc = { SECBUFFER_VERSION, 2, ib };
        SecBuffer ob[1] = { { 0, SECBUFFER_TOKEN, nullptr } };
        SecBufferDesc odesc = { SECBUFFER_VERSION, 1, ob };
        DWORD fl = 0;
        SECURITY_STATUS st = InitializeSecurityContextW(&t.cred, first ? nullptr : &t.ctx, sni ? (LPWSTR)host.c_str() : nullptr, req, 0, 0,
                                                        first ? nullptr : &idesc, 0, first ? &t.ctx : nullptr, &odesc, &fl, nullptr);
        if (first) { t.haveCtx = true; first = false; }
        if (ob[0].pvBuffer) {
            bool ok = !ob[0].cbBuffer || c.SendRaw((char*)ob[0].pvBuffer, ob[0].cbBuffer);
            FreeContextBuffer(ob[0].pvBuffer);
            if (!ok) { err = L"Se cortó la conexión durante el TLS"; return false; }
        }
        if (st == SEC_E_INCOMPLETE_MESSAGE) {
            char b[16384];
            int k = c.RecvRaw(b, sizeof(b));
            if (k <= 0) { err = L"El servidor cerró la conexión durante el TLS (¿no es HTTPS?)"; return false; }
            in.append(b, k);
            continue;
        }
        std::string extra = (ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer) ? in.substr(in.size() - ib[1].cbBuffer) : std::string();
        if (st == SEC_E_OK) { t.enc = extra; break; }
        if (st == SEC_I_INCOMPLETE_CREDENTIALS) { in = extra; continue; }   // pide certificado de cliente: seguimos sin él
        if (st != SEC_I_CONTINUE_NEEDED) {
            err = st == SEC_E_ILLEGAL_MESSAGE ? L"El servidor rechazó el saludo TLS (versión o cifrado no soportado)"
                : st == SEC_E_ALGORITHM_MISMATCH ? L"No hay cifrado TLS en común con el servidor"
                : st == SEC_E_WRONG_PRINCIPAL ? L"El nombre del servidor no coincide"
                : Fmt(L"Fallo TLS 0x%08X", (unsigned)st);
            return false;
        }
        in = extra;
        if (in.empty()) {
            char b[16384];
            int k = c.RecvRaw(b, sizeof(b));
            if (k <= 0) { err = L"El servidor cerró la conexión durante el TLS (¿no es HTTPS?)"; return false; }
            in.append(b, k);
        }
    }
    QueryContextAttributesW(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &t.sizes);
    SecPkgContext_ConnectionInfo ci = {};
    if (QueryContextAttributesW(&t.ctx, SECPKG_ATTR_CONNECTION_INFO, &ci) == SEC_E_OK) {
        DWORD p = ci.dwProtocol;
        info.proto = (p & 0x3000) ? L"TLS 1.3" : (p & 0xC00) ? L"TLS 1.2" : (p & 0x300) ? L"TLS 1.1" : (p & 0xC0) ? L"TLS 1.0" : (p & 0x30) ? L"SSL 3.0" : Fmt(L"0x%X", p);
        std::wstring alg = ci.aiCipher == CALG_AES_128 ? L"AES-128" : ci.aiCipher == CALG_AES_256 ? L"AES-256" : ci.aiCipher == CALG_3DES ? L"3DES" : ci.aiCipher == CALG_RC4 ? L"RC4"
                         : ci.aiCipher == 0x6809 /*CHACHA20*/ ? L"ChaCha20" : Fmt(L"cifrado 0x%X", ci.aiCipher);
        info.cipher = alg + Fmt(L" (%u bits)", ci.dwCipherStrength);
    }
    PCCERT_CONTEXT cert = nullptr;
    if (QueryContextAttributesW(&t.ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) == SEC_E_OK && cert) {
        wchar_t b[512];
        CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, b, 512);
        info.subject = b;
        CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, nullptr, b, 512);
        info.issuer = b;
        SYSTEMTIME st;
        FileTimeToSystemTime(&cert->pCertInfo->NotAfter, &st);
        info.expiry = Fmt(L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
        // Validación: cadena + nombre del servidor
        CERT_CHAIN_PARA cp = { sizeof(cp) };
        PCCERT_CHAIN_CONTEXT chain = nullptr;
        if (CertGetCertificateChain(nullptr, cert, nullptr, cert->hCertStore, &cp, 0, nullptr, &chain)) {
            HTTPSPolicyCallbackData pd = {};
            pd.cbStruct = sizeof(pd);
            pd.dwAuthType = AUTHTYPE_SERVER;
            pd.pwszServerName = (WCHAR*)host.c_str();
            CERT_CHAIN_POLICY_PARA pp = { sizeof(pp) };
            pp.pvExtraPolicyPara = &pd;
            CERT_CHAIN_POLICY_STATUS ps = { sizeof(ps) };
            if (CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &pp, &ps)) {
                info.valid = ps.dwError == 0;
                info.status = info.valid ? L"válido" : L"NO válido: " + CertErrText(ps.dwError);
            }
            CertFreeCertificateChain(chain);
        }
        CertFreeCertificateContext(cert);
    } else { info.valid = false; info.status = L"sin certificado"; }
    if (!info.valid && !ignoreCert) {
        err = L"Certificado " + info.status + L"\n(marca «Ignorar certificado» si es un sitio de pruebas)";
        return false;
    }
    c.tls = true;
    return true;
}

// TLS del lado SERVIDOR: el proxy se hace pasar por el sitio ante el navegador
// con un certificado firmado por la CA propia. 'pre' = bytes ya leídos del navegador.
static bool TlsAccept(Conn& c, CredHandle cred, std::string pre, std::wstring& err) {
    Tls& t = c.t;
    t.cred = cred;          // compartida (la caché de certificados es su dueña)
    t.haveCred = false;
    t.server = true;
    DWORD req = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT | ASC_REQ_CONFIDENTIALITY | ASC_REQ_EXTENDED_ERROR | ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM;
    std::string in = std::move(pre);
    bool first = true;
    for (int round = 0; round < 64; ++round) {
        if (in.empty()) {
            char b[16384];
            int k = c.RecvRaw(b, sizeof(b));
            if (k <= 0) { err = L"El navegador cortó el saludo TLS (¿no confía en la CA del Repetidor?)"; return false; }
            in.append(b, k);
        }
        SecBuffer ib[2] = { { (ULONG)in.size(), SECBUFFER_TOKEN, &in[0] }, { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc idesc = { SECBUFFER_VERSION, 2, ib };
        SecBuffer ob[1] = { { 0, SECBUFFER_TOKEN, nullptr } };
        SecBufferDesc odesc = { SECBUFFER_VERSION, 1, ob };
        DWORD fl = 0;
        SECURITY_STATUS st = AcceptSecurityContext(&t.cred, first ? nullptr : &t.ctx, &idesc, req, 0, first ? &t.ctx : nullptr, &odesc, &fl, nullptr);
        if (st == SEC_E_INCOMPLETE_MESSAGE) {
            char b[16384];
            int k = c.RecvRaw(b, sizeof(b));
            if (k <= 0) { err = L"El navegador cortó el saludo TLS"; return false; }
            in.append(b, k);
            continue;
        }
        if (first && (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED || ob[0].pvBuffer)) { t.haveCtx = true; first = false; }
        if (ob[0].pvBuffer) {
            if (ob[0].cbBuffer) c.SendRaw((char*)ob[0].pvBuffer, ob[0].cbBuffer);
            FreeContextBuffer(ob[0].pvBuffer);
        }
        std::string extra = (ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer) ? in.substr(in.size() - ib[1].cbBuffer) : std::string();
        if (st == SEC_E_OK) { t.enc = extra; break; }
        if (st != SEC_I_CONTINUE_NEEDED) {
            err = st == SEC_E_NO_CREDENTIALS ? L"Windows no pudo usar la clave del certificado (SEC_E_NO_CREDENTIALS)"
                : st == SEC_E_ALGORITHM_MISMATCH ? L"El navegador y el proxy no tienen cifrado en común"
                : Fmt(L"Fallo del saludo TLS con el navegador 0x%08X", (unsigned)st);
            return false;
        }
        in = extra;
    }
    if (!t.haveCtx) { err = L"Saludo TLS incompleto"; return false; }
    QueryContextAttributesW(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &t.sizes);
    c.tls = true;
    return true;
}

// ---------------------------------------------------------------------
//  HTTP
// ---------------------------------------------------------------------
struct Timing { double dns = 0, tcp = 0, tls = 0, wait = 0, down = 0, total = 0; };

struct HttpResult {
    bool ok = false;
    std::wstring err;
    std::string raw;                 // respuesta tal cual llegó (cabeceras + cuerpo sin decodificar)
    std::string sent;                // petición enviada
    int status = 0;
    std::string version, reason;
    std::vector<std::pair<std::string, std::string>> headers;
    size_t headLen = 0;
    std::string body;                // cuerpo ya sin chunked y descomprimido
    std::wstring bodyNote;
    Timing t;
    std::wstring host, ip;
    int port = 0;
    bool https = false;
    TlsInfo tls;
    std::vector<std::wstring> redirects;
    bool truncated = false;
    std::string Header(const std::string& name) const {
        std::string n = LowerA(name);
        for (auto& h : headers) if (LowerA(h.first) == n) return h.second;
        return "";
    }
};

struct ReqSpec {
    std::wstring host;
    int port = 443;
    bool https = true, ignoreCert = false, follow = false;
    std::string raw;
    std::string method;
};

static std::atomic<bool> g_netCancel{ false };
static std::atomic<SOCKET> g_netSock{ INVALID_SOCKET };
// Cada hilo usa su propia bandera de cancelación y su "socket actual" (para cortarlo):
// el Repetidor usa las globales; el proxy y el spider ponen las suyas.
static thread_local std::atomic<bool>* t_cancel = &g_netCancel;
static thread_local std::atomic<SOCKET>* t_slot = &g_netSock;
static const size_t kMaxResp = 64u << 20;

static bool ConnectTo(Conn& c, const std::wstring& host, int port, HttpResult& r) {
    double t0 = NowMs();
    ADDRINFOW hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    ADDRINFOW* res = nullptr;
    std::wstring h = host;
    if (h.size() > 2 && h.front() == L'[' && h.back() == L']') h = h.substr(1, h.size() - 2);
    int e = GetAddrInfoW(h.c_str(), std::to_wstring(port).c_str(), &hints, &res);
    r.t.dns = NowMs() - t0;
    if (e || !res) { r.err = SockErr(e ? e : WSAHOST_NOT_FOUND) + L": " + host; return false; }
    double t1 = NowMs();
    int lastErr = 0;
    for (ADDRINFOW* a = res; a && !(*t_cancel); a = a->ai_next) {
        SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        connect(s, a->ai_addr, (int)a->ai_addrlen);
        *t_slot = s;
        fd_set w, x;
        FD_ZERO(&w);
        FD_ZERO(&x);
        FD_SET(s, &w);
        FD_SET(s, &x);
        timeval tv = { 10, 0 };
        int sel = select(0, nullptr, &w, &x, &tv);
        int soerr = 0, len = sizeof(soerr);
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &len);
        if (sel == 1 && FD_ISSET(s, &w) && !soerr) {
            nb = 0;
            ioctlsocket(s, FIONBIO, &nb);
            DWORD to = 30000;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&to, sizeof(to));
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&to, sizeof(to));
            BOOL nd = TRUE;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&nd, sizeof(nd));
            wchar_t ip[64] = {};
            DWORD il = 64;
            sockaddr_storage sa = {};
            memcpy(&sa, a->ai_addr, std::min(sizeof(sa), (size_t)a->ai_addrlen));
            if (sa.ss_family == AF_INET6) ((sockaddr_in6*)&sa)->sin6_port = 0; else ((sockaddr_in*)&sa)->sin_port = 0;   // solo la IP
            WSAAddressToStringW((sockaddr*)&sa, (DWORD)a->ai_addrlen, nullptr, ip, &il);
            r.ip = ip;
            c.s = s;
            break;
        }
        lastErr = sel == 0 ? WSAETIMEDOUT : (soerr ? soerr : WSAGetLastError());
        *t_slot = INVALID_SOCKET;
        closesocket(s);
    }
    FreeAddrInfoW(res);
    r.t.tcp = NowMs() - t1;
    if (c.s == INVALID_SOCKET) { r.err = (*t_cancel) ? L"Cancelado" : SockErr(lastErr) + Fmt(L" (%s:%d)", host.c_str(), port); return false; }
    return true;
}

static bool ParseHead(HttpResult& r, const std::string& head) {
    size_t e = head.find("\r\n");
    std::string line = head.substr(0, e);
    if (line.compare(0, 5, "HTTP/") != 0) return false;
    size_t a = line.find(' ');
    r.version = line.substr(0, a);
    r.status = a == std::string::npos ? 0 : atoi(line.c_str() + a + 1);
    size_t b = a == std::string::npos ? std::string::npos : line.find(' ', a + 1);
    r.reason = b == std::string::npos ? "" : line.substr(b + 1);
    r.headers.clear();
    size_t p = e == std::string::npos ? head.size() : e + 2;
    while (p < head.size()) {
        size_t q = head.find("\r\n", p);
        if (q == std::string::npos) q = head.size();
        std::string l = head.substr(p, q - p);
        size_t c = l.find(':');
        if (c != std::string::npos) r.headers.push_back({ TrimA(l.substr(0, c)), TrimA(l.substr(c + 1)) });
        p = q + 2;
    }
    return true;
}

// Una petición/respuesta
static void Exchange(const ReqSpec& q, HttpResult& r) {
    double t0 = NowMs();
    r.host = q.host;
    r.port = q.port;
    r.https = q.https;
    r.sent = q.raw;
    Conn c;
    c.cancel = t_cancel;
    if (!ConnectTo(c, q.host, q.port, r)) { r.t.total = NowMs() - t0; return; }
    if (q.https) {
        double t1 = NowMs();
        std::wstring h = q.host;
        if (h.size() > 2 && h.front() == L'[') h = h.substr(1, h.size() - 2);
        bool ok = TlsHandshake(c, h, q.ignoreCert, r.tls, r.err);
        r.t.tls = NowMs() - t1;
        if (!ok) { if ((*t_cancel)) r.err = L"Cancelado"; r.t.total = NowMs() - t0; *t_slot = INVALID_SOCKET; return; }
    }
    double ts = NowMs();
    if (!c.Send(q.raw)) { r.err = (*t_cancel) ? L"Cancelado" : L"No se pudo enviar la petición"; *t_slot = INVALID_SOCKET; r.t.total = NowMs() - t0; return; }
    double tFirst = 0;
    std::string& raw = r.raw;
    size_t hend = std::string::npos;
    bool closed = false;
    auto more = [&]() -> bool {
        int k = c.Recv(raw);
        if (k > 0 && !tFirst) tFirst = NowMs();
        if (k <= 0) { closed = true; return false; }
        if (raw.size() > kMaxResp) { r.truncated = true; closed = true; return false; }
        return true;
    };
    // Cabeceras (saltando respuestas 100 Continue)
    for (;;) {
        hend = raw.find("\r\n\r\n");
        if (hend != std::string::npos) {
            HttpResult tmp;
            if (ParseHead(tmp, raw.substr(0, hend)) && tmp.status >= 100 && tmp.status < 200 && tmp.status != 101) { raw.erase(0, hend + 4); continue; }
            break;
        }
        if (!more()) break;
    }
    r.t.wait = (tFirst ? tFirst : NowMs()) - ts;
    if (hend == std::string::npos) {
        *t_slot = INVALID_SOCKET;
        r.t.total = NowMs() - t0;
        if ((*t_cancel)) r.err = L"Cancelado";
        else if (raw.empty()) r.err = L"El servidor cerró la conexión sin responder";
        else { r.err = L"Respuesta sin cabeceras HTTP válidas (¿protocolo distinto?)"; r.ok = true; r.headLen = raw.size(); }
        return;
    }
    if (!ParseHead(r, raw.substr(0, hend))) { r.err = L"La respuesta no empieza por HTTP/"; }
    r.headLen = hend + 4;
    bool noBody = LowerA(q.method) == "head" || (r.status >= 100 && r.status < 200) || r.status == 204 || r.status == 304;
    std::string te = LowerA(r.Header("Transfer-Encoding")), cl = r.Header("Content-Length");
    std::string body;
    if (noBody) {}
    else if (te.find("chunked") != std::string::npos) {
        size_t p = r.headLen;
        for (;;) {
            size_t le = raw.find("\r\n", p);
            while (le == std::string::npos && more()) le = raw.find("\r\n", p);
            if (le == std::string::npos) { r.bodyNote = L"chunked incompleto (se cortó)"; break; }
            unsigned long long sz = strtoull(raw.substr(p, le - p).c_str(), nullptr, 16);
            p = le + 2;
            if (!sz) {   // fin; puede haber cabeceras finales (trailers)
                while (raw.size() < p + 2 && more()) {}
                if (raw.compare(p, 2, "\r\n") != 0) { size_t te2 = raw.find("\r\n\r\n", p); while (te2 == std::string::npos && more()) te2 = raw.find("\r\n\r\n", p); }
                break;
            }
            while (raw.size() < p + sz + 2 && more()) {}
            if (raw.size() < p + sz) { body.append(raw, p, std::string::npos); r.bodyNote = L"chunked incompleto (se cortó)"; break; }
            body.append(raw, p, (size_t)sz);
            p += (size_t)sz + 2;
        }
    } else if (!cl.empty()) {
        unsigned long long n = strtoull(cl.c_str(), nullptr, 10);
        while (raw.size() < r.headLen + n && more()) {}
        body = raw.substr(r.headLen, (size_t)std::min<unsigned long long>(n, raw.size() - r.headLen));
        if (body.size() < n) r.bodyNote = Fmt(L"llegaron %s de %s bytes", std::to_wstring(body.size()).c_str(), std::to_wstring(n).c_str());
    } else {
        while (more()) {}
        body = raw.substr(r.headLen);
    }
    double tEnd = NowMs();
    r.t.down = tEnd - (tFirst ? tFirst : tEnd);
    *t_slot = INVALID_SOCKET;
    // Descomprimir
    std::string ce = LowerA(r.Header("Content-Encoding"));
    if (!ce.empty() && ce != "identity" && !body.empty()) {
        std::string dec;
        if (Decompress(body, ce, dec)) { r.bodyNote = Fmt(L"%s: %s \u2192 %s bytes", Utf8ToW(ce).c_str(), std::to_wstring(body.size()).c_str(), std::to_wstring(dec.size()).c_str()); body.swap(dec); }
        else r.bodyNote = (ce == "br" ? L"Brotli (br) no soportado: se muestra comprimido. Quita «br» de Accept-Encoding" : L"No se pudo descomprimir " + Utf8ToW(ce));
    }
    r.body.swap(body);
    r.ok = true;
    if ((*t_cancel)) { r.err = L"Cancelado (respuesta parcial)"; }
    r.t.total = NowMs() - t0;
}

// ---------------------------------------------------------------------
//  URL, petición, curl
// ---------------------------------------------------------------------
struct Url { bool https = false; std::wstring host; int port = 80; std::string path = "/"; bool ok = false; };

static Url ParseUrl(std::wstring u) {
    Url r;
    u = TrimSpaces(u);
    if (StartsWithI(u, L"https://")) { r.https = true; r.port = 443; u = u.substr(8); }
    else if (StartsWithI(u, L"http://")) u = u.substr(7);
    else if (u.find(L"://") != std::wstring::npos) return r;
    size_t sl = u.find_first_of(L"/?#");
    std::wstring hp = u.substr(0, sl);
    std::string path = sl == std::wstring::npos ? "/" : WToUtf8(u.substr(sl));
    size_t hash = path.find('#');
    if (hash != std::string::npos) path.resize(hash);
    if (path.empty() || path[0] == '?') path = "/" + path;
    size_t at = hp.rfind(L'@');
    if (at != std::wstring::npos) hp = hp.substr(at + 1);
    if (!hp.empty() && hp[0] == L'[') {
        size_t e = hp.find(L']');
        if (e == std::wstring::npos) return r;
        r.host = hp.substr(0, e + 1);
        if (e + 1 < hp.size() && hp[e + 1] == L':') r.port = _wtoi(hp.c_str() + e + 2);
    } else {
        size_t c = hp.rfind(L':');
        if (c != std::wstring::npos) { r.port = _wtoi(hp.c_str() + c + 1); hp = hp.substr(0, c); }
        r.host = hp;
    }
    // Espacios y caracteres no ASCII en la ruta: se codifican
    std::string enc;
    for (unsigned char ch : path) { if (ch <= 0x20 || ch >= 0x7F) { char b[4]; sprintf(b, "%%%02X", ch); enc += b; } else enc += (char)ch; }
    r.path = enc;
    r.ok = !r.host.empty() && r.port > 0 && r.port < 65536;
    return r;
}

static std::wstring HostHeader(const Url& u) {
    bool def = (u.https && u.port == 443) || (!u.https && u.port == 80);
    return def ? u.host : u.host + L":" + std::to_wstring(u.port);
}

static const char* kUA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36";

static std::wstring RequestFromUrl(const Url& u, const std::string& method = "GET") {
    std::string s = method + " " + u.path + " HTTP/1.1\r\nHost: " + WToUtf8(HostHeader(u)) + "\r\nUser-Agent: " + kUA +
                    "\r\nAccept: */*\r\nAccept-Encoding: gzip, deflate\r\nAccept-Language: es-ES,es;q=0.9\r\nConnection: close\r\n\r\n";
    return Utf8ToW(s);
}

static std::string B64Enc(const std::string& d) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string r;
    size_t i = 0;
    for (; i + 2 < d.size(); i += 3) {
        uint32_t v = ((uint8_t)d[i] << 16) | ((uint8_t)d[i + 1] << 8) | (uint8_t)d[i + 2];
        r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += t[v & 63];
    }
    if (d.size() - i == 1) { uint32_t v = (uint8_t)d[i] << 16; r += t[v >> 18]; r += t[(v >> 12) & 63]; r += "=="; }
    else if (d.size() - i == 2) { uint32_t v = ((uint8_t)d[i] << 16) | ((uint8_t)d[i + 1] << 8); r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += '='; }
    return r;
}

// Trocea una línea de comandos estilo bash/cmd respetando comillas
static std::vector<std::wstring> ShellSplit(std::wstring s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    bool have = false;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if ((c == L'\\' || c == L'^' || c == L'`') && i + 1 < s.size() && (s[i + 1] == L'\n' || s[i + 1] == L'\r')) {   // continuación de línea
            while (i + 1 < s.size() && (s[i + 1] == L'\n' || s[i + 1] == L'\r')) ++i;
            continue;
        }
        if (c == L' ' || c == L'\t' || c == L'\n' || c == L'\r') { if (have) { out.push_back(cur); cur.clear(); have = false; } continue; }
        have = true;
        if (c == L'\'') { size_t e = s.find(L'\'', i + 1); if (e == std::wstring::npos) e = s.size(); cur += s.substr(i + 1, e - i - 1); i = e; }
        else if (c == L'"') {
            for (++i; i < s.size() && s[i] != L'"'; ++i) {
                if (s[i] == L'\\' && i + 1 < s.size() && (s[i + 1] == L'"' || s[i + 1] == L'\\' || s[i + 1] == L'$' || s[i + 1] == L'`')) ++i;
                cur += s[i];
            }
        } else if (c == L'$' && i + 1 < s.size() && s[i + 1] == L'\'') {   // $'...' de bash
            for (i += 2; i < s.size() && s[i] != L'\''; ++i) {
                if (s[i] == L'\\' && i + 1 < s.size()) { ++i; cur += s[i] == L'n' ? L'\n' : s[i] == L'r' ? L'\r' : s[i] == L't' ? L'\t' : s[i]; }
                else cur += s[i];
            }
        } else if (c == L'\\' && i + 1 < s.size()) { cur += s[++i]; }
        else cur += c;
    }
    if (have) out.push_back(cur);
    return out;
}

struct Imported { bool ok = false; std::wstring req, err; Url url; bool insecure = false, follow = false; };

static Imported ImportText(const std::wstring& text) {
    Imported im;
    std::wstring t = TrimSpaces(text);
    if (StartsWithI(t, L"curl")) {
        auto a = ShellSplit(t);
        std::wstring url, method;
        std::vector<std::wstring> hdrs;
        std::string data;
        bool hasData = false, head = false;
        for (size_t i = 1; i < a.size(); ++i) {
            const std::wstring& o = a[i];
            auto next = [&]() -> std::wstring { return i + 1 < a.size() ? a[++i] : L""; };
            if (o == L"-X" || o == L"--request") method = next();
            else if (o == L"-H" || o == L"--header") hdrs.push_back(next());
            else if (o == L"-d" || o == L"--data" || o == L"--data-raw" || o == L"--data-binary" || o == L"--data-ascii" || o == L"--data-urlencode") {
                std::string d = WToUtf8(next());
                if (!data.empty()) data += "&";
                data += d;
                hasData = true;
            } else if (o == L"-b" || o == L"--cookie") hdrs.push_back(L"Cookie: " + next());
            else if (o == L"-A" || o == L"--user-agent") hdrs.push_back(L"User-Agent: " + next());
            else if (o == L"-e" || o == L"--referer") hdrs.push_back(L"Referer: " + next());
            else if (o == L"-u" || o == L"--user") hdrs.push_back(L"Authorization: Basic " + Utf8ToW(B64Enc(WToUtf8(next()))));
            else if (o == L"-k" || o == L"--insecure") im.insecure = true;
            else if (o == L"-L" || o == L"--location") im.follow = true;
            else if (o == L"-I" || o == L"--head") head = true;
            else if (o == L"--url") url = next();
            else if (o == L"-o" || o == L"--output" || o == L"-m" || o == L"--max-time" || o == L"--connect-timeout" || o == L"-x" || o == L"--proxy" || o == L"-w") next();
            else if (!o.empty() && o[0] != L'-' && url.empty()) url = o;
        }
        im.url = ParseUrl(url);
        if (!im.url.ok) { im.err = L"No encontré una URL válida en el curl"; return im; }
        if (method.empty()) method = head ? L"HEAD" : hasData ? L"POST" : L"GET";
        std::string s = WToUtf8(method) + " " + im.url.path + " HTTP/1.1\r\nHost: " + WToUtf8(HostHeader(im.url)) + "\r\n";
        bool hasUA = false, hasCT = false, hasAccept = false;
        for (auto& h : hdrs) {
            std::string hl = LowerA(WToUtf8(h));
            if (hl.compare(0, 5, "host:") == 0) continue;
            if (hl.compare(0, 11, "user-agent:") == 0) hasUA = true;
            if (hl.compare(0, 13, "content-type:") == 0) hasCT = true;
            if (hl.compare(0, 7, "accept:") == 0) hasAccept = true;
            s += WToUtf8(h) + "\r\n";
        }
        if (!hasUA) s += std::string("User-Agent: ") + kUA + "\r\n";
        if (!hasAccept) s += "Accept: */*\r\n";
        if (hasData && !hasCT) s += "Content-Type: application/x-www-form-urlencoded\r\n";
        if (hasData) s += "Content-Length: " + std::to_string(data.size()) + "\r\n";
        s += "Connection: close\r\n\r\n" + data;
        im.req = Utf8ToW(s);
        im.ok = true;
        return im;
    }
    im.url = ParseUrl(StartsWithI(t, L"http") ? t : L"http://" + t);
    if (!im.url.ok) { im.err = L"No es una URL válida (ej.: https://ejemplo.com/api?x=1)"; return im; }
    im.req = RequestFromUrl(im.url);
    im.ok = true;
    return im;
}

// Petición -> curl (comillas simples de bash)
static std::wstring ToCurl(const std::string& req, const std::wstring& host, int port, bool https, bool insecure) {
    auto q = [](const std::string& s) { std::string r = "'"; for (char c : s) { if (c == '\'') r += "'\\''"; else r += c; } return r + "'"; };
    size_t he = req.find("\r\n\r\n");
    std::string head = req.substr(0, he), body = he == std::string::npos ? "" : req.substr(he + 4);
    std::vector<std::string> lines;
    size_t p = 0;
    while (p <= head.size()) { size_t e = head.find("\r\n", p); if (e == std::string::npos) e = head.size(); lines.push_back(head.substr(p, e - p)); p = e + 2; }
    std::string first = lines.empty() ? "" : lines[0];
    size_t a = first.find(' '), b = first.find(' ', a + 1);
    std::string method = first.substr(0, a), path = a == std::string::npos ? "/" : first.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
    bool def = (https && port == 443) || (!https && port == 80);
    std::string url = std::string(https ? "https://" : "http://") + WToUtf8(host) + (def ? "" : ":" + std::to_string(port)) + path;
    std::string s = "curl -i -s" + std::string(insecure ? " -k" : "") + (method != "GET" ? " -X " + method : "") + " " + q(url);
    for (size_t i = 1; i < lines.size(); ++i) {
        std::string l = LowerA(lines[i]);
        if (l.empty() || l.compare(0, 5, "host:") == 0 || l.compare(0, 15, "content-length:") == 0 || l.compare(0, 11, "connection:") == 0) continue;
        s += " \\\n  -H " + q(lines[i]);
    }
    if (!body.empty()) s += " \\\n  --data-binary " + q(body);
    return Utf8ToW(s);
}

// Ajusta la petición: saltos de línea CRLF en las cabeceras, Content-Length correcto
static std::string PrepareRequest(const std::wstring& text, bool fixCL, std::string& method, std::string& hostHdr) {
    std::string s = WToUtf8(text);
    size_t p = s.find("\r\n\r\n"), sep = 4;
    if (p == std::string::npos) { p = s.find("\n\n"); sep = 2; }
    std::string head = p == std::string::npos ? s : s.substr(0, p), body = p == std::string::npos ? "" : s.substr(p + sep);
    std::vector<std::string> lines;
    size_t a = 0;
    while (a <= head.size()) {
        size_t e = head.find('\n', a);
        if (e == std::string::npos) e = head.size();
        std::string l = head.substr(a, e - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!(lines.empty() && TrimA(l).empty())) lines.push_back(l);
        a = e + 1;
    }
    while (!lines.empty() && TrimA(lines.back()).empty()) lines.pop_back();
    method = lines.empty() ? "" : lines[0].substr(0, lines[0].find(' '));
    hostHdr.clear();
    bool chunked = false;
    for (auto& l : lines) {
        std::string ll = LowerA(l);
        if (ll.compare(0, 5, "host:") == 0) hostHdr = TrimA(l.substr(5));
        if (ll.compare(0, 18, "transfer-encoding:") == 0 && ll.find("chunked") != std::string::npos) chunked = true;
    }
    if (fixCL && !chunked) {
        bool had = false;
        std::vector<std::string> keep;
        std::string cl = "Content-Length: " + std::to_string(body.size());
        for (auto& l : lines) {
            if (LowerA(l).compare(0, 15, "content-length:") == 0) {   // se corrige en su sitio (y se quitan duplicados)
                if (!had) keep.push_back(l.substr(0, 15) + " " + std::to_string(body.size()));
                had = true;
                continue;
            }
            keep.push_back(l);
        }
        std::string m = LowerA(method);
        if (!had && (!body.empty() || m == "post" || m == "put" || m == "patch")) {
            // nueva: antes de Connection si existe, si no al final
            size_t pos = keep.size();
            for (size_t i = 1; i < keep.size(); ++i) if (LowerA(keep[i]).compare(0, 11, "connection:") == 0) { pos = i; break; }
            keep.insert(keep.begin() + (ptrdiff_t)pos, cl);
        }
        lines.swap(keep);
    }
    std::string out;
    for (auto& l : lines) out += l + "\r\n";
    out += "\r\n" + body;
    return out;
}

// Petición completa con redirecciones opcionales
static void RunRequest(ReqSpec q, HttpResult& final) {
    std::vector<std::wstring> chain;
    for (int hop = 0; hop < 10; ++hop) {
        HttpResult r;
        Exchange(q, r);
        final = std::move(r);
        final.redirects = chain;
        if (!q.follow || !final.ok || final.status < 300 || final.status > 399 || (*t_cancel)) return;
        std::string loc = final.Header("Location");
        if (loc.empty()) return;
        std::wstring wl = Utf8ToW(loc);
        Url u;
        if (StartsWithI(wl, L"http://") || StartsWithI(wl, L"https://")) u = ParseUrl(wl);
        else if (loc.compare(0, 2, "//") == 0) u = ParseUrl((q.https ? L"https:" : L"http:") + wl);
        else {
            u.https = q.https; u.host = q.host; u.port = q.port; u.ok = true;
            if (!loc.empty() && loc[0] == '/') u.path = loc;
            else {   // relativa a la ruta actual
                size_t a = q.raw.find(' '), b = q.raw.find(' ', a + 1);
                std::string cur = q.raw.substr(a + 1, b - a - 1);
                size_t qm = cur.find('?');
                if (qm != std::string::npos) cur.resize(qm);
                u.path = cur.substr(0, cur.rfind('/') + 1) + loc;
            }
        }
        if (!u.ok) return;
        chain.push_back(Fmt(L"%d  %s:%d  \u2192  %s", final.status, q.host.c_str(), q.port, wl.c_str()));
        final.redirects = chain;
        std::string m = q.method;
        bool keepBody = final.status == 307 || final.status == 308;
        if (!keepBody && m != "HEAD") m = "GET";
        // Misma petición con la nueva ruta y Host
        size_t he = q.raw.find("\r\n\r\n");
        std::string head = q.raw.substr(0, he), body = keepBody && he != std::string::npos ? q.raw.substr(he + 4) : "";
        std::string out = m + " " + u.path + " HTTP/1.1\r\nHost: " + WToUtf8(HostHeader(u)) + "\r\n";
        size_t p = head.find("\r\n");
        while (p != std::string::npos && p < head.size()) {
            size_t e = head.find("\r\n", p + 2);
            std::string l = head.substr(p + 2, (e == std::string::npos ? head.size() : e) - p - 2);
            std::string ll = LowerA(l);
            bool drop = ll.compare(0, 5, "host:") == 0 || (!keepBody && (ll.compare(0, 15, "content-length:") == 0 || ll.compare(0, 13, "content-type:") == 0)) ||
                        (u.host != q.host && (ll.compare(0, 7, "cookie:") == 0 || ll.compare(0, 14, "authorization:") == 0));
            if (!drop && !l.empty()) out += l + "\r\n";
            p = e;
        }
        q.raw = out + "\r\n" + body;
        q.method = m;
        q.host = u.host;
        q.port = u.port;
        q.https = u.https;
    }
}
