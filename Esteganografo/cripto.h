// =====================================================================
//  cripto.h - Cifrado con la criptografía de Windows (CNG / bcrypt)
//    · AES-256-GCM con contraseña (PBKDF2-SHA256)
//    · RSA (2048/3072/4096) llave pública / privada: RSA-OAEP + AES-256-GCM
//    · Firmas RSA-PSS SHA-256
//    · Llaves públicas en PEM estándar (compatibles con OpenSSL)
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <bcrypt.h>
#include <functional>
#ifndef NT_SUCCESS
#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#endif

typedef std::vector<uint8_t> Bytes;
static const uint32_t kPbkdfIters = 310000;

static bool RandomBytes(void* p, size_t n) { return NT_SUCCESS(BCryptGenRandom(nullptr, (PUCHAR)p, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)); }
static void PutU16(Bytes& b, uint32_t v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); }
static void PutU32(Bytes& b, uint32_t v) { for (int i = 3; i >= 0; --i) b.push_back((uint8_t)(v >> (i * 8))); }
static void PutU64(Bytes& b, uint64_t v) { for (int i = 7; i >= 0; --i) b.push_back((uint8_t)(v >> (i * 8))); }
static uint32_t GetU16(const uint8_t* p) { return ((uint32_t)p[0] << 8) | p[1]; }
static uint32_t GetU32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint64_t GetU64(const uint8_t* p) { return ((uint64_t)GetU32(p) << 32) | GetU32(p + 4); }
static void Append(Bytes& b, const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); }
static void Wipe(void* p, size_t n) { SecureZeroMemory(p, n); }
static std::wstring HexOf(const uint8_t* p, size_t n, bool groups = false) {
    std::wstring s;
    for (size_t i = 0; i < n; ++i) { if (groups && i && i % 2 == 0) s += L':'; s += Fmt(L"%02X", p[i]); }
    return s;
}

// ---------------------------------------------------------------------
//  Proveedores
// ---------------------------------------------------------------------
static BCRYPT_ALG_HANDLE AesGcmAlg() {
    static BCRYPT_ALG_HANDLE h = []() {
        BCRYPT_ALG_HANDLE a = nullptr;
        if (NT_SUCCESS(BCryptOpenAlgorithmProvider(&a, BCRYPT_AES_ALGORITHM, nullptr, 0)))
            BCryptSetProperty(a, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
        return a;
    }();
    return h;
}
static BCRYPT_ALG_HANDLE Sha256Alg(bool hmac) {
    static BCRYPT_ALG_HANDLE plain = nullptr, mac = nullptr;
    static std::once_flag o1, o2;
    if (hmac) { std::call_once(o2, [] { BCryptOpenAlgorithmProvider(&mac, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG); }); return mac; }
    std::call_once(o1, [] { BCryptOpenAlgorithmProvider(&plain, BCRYPT_SHA256_ALGORITHM, nullptr, 0); });
    return plain;
}
static BCRYPT_ALG_HANDLE RsaAlg() {
    static BCRYPT_ALG_HANDLE h = []() { BCRYPT_ALG_HANDLE a = nullptr; BCryptOpenAlgorithmProvider(&a, BCRYPT_RSA_ALGORITHM, nullptr, 0); return a; }();
    return h;
}

// ---------------------------------------------------------------------
//  SHA-256 (por partes, para archivos grandes)
// ---------------------------------------------------------------------
struct Sha256 {
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha256() { BCryptCreateHash(Sha256Alg(false), &h, nullptr, 0, nullptr, 0, 0); }
    ~Sha256() { if (h) BCryptDestroyHash(h); }
    void Add(const void* p, size_t n) { if (n) BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0); }
    Bytes Done() { Bytes o(32); BCryptFinishHash(h, o.data(), 32, 0); return o; }
};
static Bytes Sha256Of(const void* p, size_t n) { Sha256 s; s.Add(p, n); return s.Done(); }

static bool Pbkdf2(const std::wstring& pw, const uint8_t* salt, size_t saltLen, uint32_t iters, uint8_t* out, size_t outLen) {
    std::string u = WToUtf8(pw);
    u.push_back('\0');   // el puntero nunca es nulo; la longitud no cuenta el cero
    NTSTATUS s = BCryptDeriveKeyPBKDF2(Sha256Alg(true), (PUCHAR)u.data(), (ULONG)(u.size() - 1), (PUCHAR)salt, (ULONG)saltLen, iters, out, (ULONG)outLen, 0);
    Wipe(&u[0], u.size());
    return NT_SUCCESS(s);
}

// ---------------------------------------------------------------------
//  AES-256-GCM
// ---------------------------------------------------------------------
struct GcmKey {
    BCRYPT_KEY_HANDLE k = nullptr;
    explicit GcmKey(const uint8_t key[32]) { BCryptGenerateSymmetricKey(AesGcmAlg(), &k, nullptr, 0, (PUCHAR)key, 32, 0); }
    ~GcmKey() { if (k) BCryptDestroyKey(k); }
    bool Run(bool enc, const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out, uint8_t tag[16]) const {
        if (!k) return false;
        static uint8_t dummy[16];
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO ai;
        BCRYPT_INIT_AUTH_MODE_INFO(ai);
        ai.pbNonce = (PUCHAR)nonce;
        ai.cbNonce = 12;
        ai.pbAuthData = (PUCHAR)(aadLen ? aad : dummy);
        ai.cbAuthData = (ULONG)aadLen;
        ai.pbTag = tag;
        ai.cbTag = 16;
        ULONG got = 0;
        PUCHAR pin = (PUCHAR)(n ? in : dummy), pout = n ? out : dummy;
        NTSTATUS s = enc ? BCryptEncrypt(k, pin, (ULONG)n, &ai, nullptr, 0, pout, (ULONG)n, &got, 0)
                         : BCryptDecrypt(k, pin, (ULONG)n, &ai, nullptr, 0, pout, (ULONG)n, &got, 0);
        return NT_SUCCESS(s);
    }
};

// ---------------------------------------------------------------------
//  RSA
// ---------------------------------------------------------------------
struct RsaKey {
    std::wstring name, file, created;
    bool mine = false;          // tengo la privada
    bool locked = true;         // la privada sigue cifrada con su contraseña
    Bytes spki;                 // llave pública (DER SubjectPublicKeyInfo)
    Bytes sealedPriv;           // privada cifrada (ver SealBytes)
    BCRYPT_KEY_HANDLE pub = nullptr, priv = nullptr;
    int bits = 0;
    uint8_t fp[32] = {};        // huella = SHA-256 de la pública
    std::wstring FpText() const { return HexOf(fp, 10, true); }
};
static void FreeKey(RsaKey& k) {
    if (k.pub) BCryptDestroyKey(k.pub);
    if (k.priv) BCryptDestroyKey(k.priv);
    k.pub = k.priv = nullptr;
}
static int KeyBits(BCRYPT_KEY_HANDLE h) {
    DWORD v = 0;
    ULONG got = 0;
    BCryptGetProperty(h, BCRYPT_KEY_LENGTH, (PUCHAR)&v, sizeof(v), &got, 0);
    return (int)v;
}
static Bytes ExportBlob(BCRYPT_KEY_HANDLE h, LPCWSTR type) {
    ULONG n = 0;
    if (!NT_SUCCESS(BCryptExportKey(h, nullptr, type, nullptr, 0, &n, 0))) return {};
    Bytes b(n);
    if (!NT_SUCCESS(BCryptExportKey(h, nullptr, type, b.data(), n, &n, 0))) return {};
    b.resize(n);
    return b;
}
static BCRYPT_KEY_HANDLE ImportBlob(LPCWSTR type, const Bytes& b) {
    BCRYPT_KEY_HANDLE h = nullptr;
    if (!NT_SUCCESS(BCryptImportKeyPair(RsaAlg(), nullptr, type, &h, (PUCHAR)b.data(), (ULONG)b.size(), 0))) return nullptr;
    return h;
}
// Pública -> DER SubjectPublicKeyInfo (lo que va dentro de "BEGIN PUBLIC KEY")
static Bytes SpkiOf(BCRYPT_KEY_HANDLE h) {
    DWORD cb = 0;
    if (!CryptExportPublicKeyInfoFromBCryptKeyHandle(h, X509_ASN_ENCODING, (LPSTR)szOID_RSA_RSA, 0, nullptr, nullptr, &cb)) return {};
    std::vector<uint8_t> buf(cb);
    auto* info = (CERT_PUBLIC_KEY_INFO*)buf.data();
    if (!CryptExportPublicKeyInfoFromBCryptKeyHandle(h, X509_ASN_ENCODING, (LPSTR)szOID_RSA_RSA, 0, nullptr, info, &cb)) return {};
    BYTE* der = nullptr;
    DWORD derLen = 0;
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, info, CRYPT_ENCODE_ALLOC_FLAG, nullptr, &der, &derLen)) return {};
    Bytes r(der, der + derLen);
    LocalFree(der);
    return r;
}
static BCRYPT_KEY_HANDLE PubFromSpki(const Bytes& der) {
    CERT_PUBLIC_KEY_INFO* info = nullptr;
    DWORD cb = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der.data(), (DWORD)der.size(), CRYPT_DECODE_ALLOC_FLAG, nullptr, &info, &cb)) return nullptr;
    BCRYPT_KEY_HANDLE h = nullptr;
    if (strcmp(info->Algorithm.pszObjId, szOID_RSA_RSA) != 0 || !CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &h)) h = nullptr;
    LocalFree(info);
    return h;
}
static std::string Base64(const Bytes& b, bool lines) {
    DWORD n = 0;
    DWORD fl = CRYPT_STRING_BASE64 | (lines ? 0 : CRYPT_STRING_NOCRLF);
    CryptBinaryToStringA(b.data(), (DWORD)b.size(), fl, nullptr, &n);
    std::string s(n, '\0');
    CryptBinaryToStringA(b.data(), (DWORD)b.size(), fl, &s[0], &n);
    s.resize(n);
    while (!s.empty() && (s.back() == '\0' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}
static Bytes Unbase64(const std::string& s) {
    DWORD n = 0;
    if (!CryptStringToBinaryA(s.c_str(), (DWORD)s.size(), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return {};
    Bytes b(n);
    if (!CryptStringToBinaryA(s.c_str(), (DWORD)s.size(), CRYPT_STRING_BASE64, b.data(), &n, nullptr, nullptr)) return {};
    b.resize(n);
    return b;
}
// Saca el contenido de un bloque "-----BEGIN <tag>-----"
static Bytes PemBlock(const std::string& text, const char* tag) {
    std::string b = std::string("-----BEGIN ") + tag + "-----", e = std::string("-----END ") + tag + "-----";
    size_t p = text.find(b);
    if (p == std::string::npos) return {};
    p += b.size();
    size_t q = text.find(e, p);
    if (q == std::string::npos) return {};
    return Unbase64(text.substr(p, q - p));
}
static std::string Pem(const Bytes& der, const char* tag) {
    std::string s = Base64(der, true), out = std::string("-----BEGIN ") + tag + "-----\r\n";
    for (char c : s) if (c != '\r') out += c == '\n' ? std::string("\r\n") : std::string(1, c);
    return out + "\r\n-----END " + tag + "-----\r\n";
}
static bool FillPublic(RsaKey& k) {
    if (k.spki.empty()) return false;
    if (!k.pub) k.pub = PubFromSpki(k.spki);
    if (!k.pub) return false;
    k.bits = KeyBits(k.pub);
    Bytes h = Sha256Of(k.spki.data(), k.spki.size());
    memcpy(k.fp, h.data(), 32);
    return true;
}
static bool RsaWrap(BCRYPT_KEY_HANDLE pub, const uint8_t* in, size_t n, Bytes& out) {
    BCRYPT_OAEP_PADDING_INFO pi = { BCRYPT_SHA256_ALGORITHM, nullptr, 0 };
    ULONG len = 0;
    if (!NT_SUCCESS(BCryptEncrypt(pub, (PUCHAR)in, (ULONG)n, &pi, nullptr, 0, nullptr, 0, &len, BCRYPT_PAD_OAEP))) return false;
    out.resize(len);
    return NT_SUCCESS(BCryptEncrypt(pub, (PUCHAR)in, (ULONG)n, &pi, nullptr, 0, out.data(), len, &len, BCRYPT_PAD_OAEP));
}
static bool RsaUnwrap(BCRYPT_KEY_HANDLE priv, const uint8_t* in, size_t n, Bytes& out) {
    BCRYPT_OAEP_PADDING_INFO pi = { BCRYPT_SHA256_ALGORITHM, nullptr, 0 };
    ULONG len = 0;
    out.assign(n, 0);
    if (!NT_SUCCESS(BCryptDecrypt(priv, (PUCHAR)in, (ULONG)n, &pi, nullptr, 0, out.data(), (ULONG)n, &len, BCRYPT_PAD_OAEP))) return false;
    out.resize(len);
    return true;
}
static bool RsaSign(BCRYPT_KEY_HANDLE priv, const Bytes& hash, Bytes& sig) {
    BCRYPT_PSS_PADDING_INFO pi = { BCRYPT_SHA256_ALGORITHM, 32 };
    ULONG len = 0;
    if (!NT_SUCCESS(BCryptSignHash(priv, &pi, (PUCHAR)hash.data(), 32, nullptr, 0, &len, BCRYPT_PAD_PSS))) return false;
    sig.resize(len);
    return NT_SUCCESS(BCryptSignHash(priv, &pi, (PUCHAR)hash.data(), 32, sig.data(), len, &len, BCRYPT_PAD_PSS));
}
static bool RsaVerify(BCRYPT_KEY_HANDLE pub, const Bytes& hash, const Bytes& sig) {
    BCRYPT_PSS_PADDING_INFO pi = { BCRYPT_SHA256_ALGORITHM, 32 };
    return NT_SUCCESS(BCryptVerifySignature(pub, &pi, (PUCHAR)hash.data(), 32, (PUCHAR)sig.data(), (ULONG)sig.size(), BCRYPT_PAD_PSS));
}

// ---------------------------------------------------------------------
//  Llavero: %APPDATA%\Esteganografo\llaves
//    mías:      <nombre>.tiokey  (pública PEM + privada cifrada)
//    contactos: <nombre>.pem     (solo pública, PEM estándar)
// ---------------------------------------------------------------------
static std::vector<RsaKey> g_keys;
static std::mutex g_keysMx;
static std::wstring g_keysDirOverride;   // la prueba automática usa otra carpeta
static std::wstring KeysDir() {
    if (!g_keysDirOverride.empty()) { CreateDirectoryW(g_keysDirOverride.c_str(), nullptr); return g_keysDirOverride; }
    std::wstring d = ExpandEnv(L"%APPDATA%\\Esteganografo");
    CreateDirectoryW(d.c_str(), nullptr);
    d += L"\\llaves";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static std::string ReadAllA(const std::wstring& path, size_t maxLen = 1 << 20) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    std::string s((size_t)std::min<LONGLONG>(sz.QuadPart, (LONGLONG)maxLen), '\0');
    DWORD rd = 0;
    if (!s.empty()) ReadFile(f, &s[0], (DWORD)s.size(), &rd, nullptr);
    CloseHandle(f);
    s.resize(rd);
    return s;
}
static bool WriteAllA(const std::wstring& path, const void* p, size_t n) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(f, p, (DWORD)n, &w, nullptr) && w == n;
    CloseHandle(f);
    return ok;
}
static std::string LineValue(const std::string& text, const char* key) {
    size_t p = text.find(key);
    if (p == std::string::npos) return "";
    p += strlen(key);
    size_t e = text.find_first_of("\r\n", p);
    std::string v = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
    while (!v.empty() && v[0] == ' ') v.erase(0, 1);
    return v;
}
static std::wstring SafeName(std::wstring n) {
    for (auto& c : n) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_';
    n = TrimSpaces(n);
    return n.empty() ? L"llave" : n.substr(0, 60);
}

// ---------------------------------------------------------------------
//  "Sellar" un bloque en memoria
//    modo 0: sin cifrar         [0][datos]
//    modo 1: contraseña         [1][sal 16][iter 4][nonce 12][tag 16][cifrado]
//    modo 2: llave pública RSA  [2][huella 8][len 2][llave envuelta][nonce 12][tag 16][cifrado]
// ---------------------------------------------------------------------
enum { SEAL_NONE = 0, SEAL_PASS = 1, SEAL_RSA = 2 };
static bool SealBytes(int mode, const std::wstring& pw, const RsaKey* to, const Bytes& in, Bytes& out, std::wstring& err, uint32_t iters = kPbkdfIters) {
    out.clear();
    out.push_back((uint8_t)mode);
    if (mode == SEAL_NONE) { Append(out, in.data(), in.size()); return true; }
    uint8_t key[32], nonce[12], tag[16];
    if (mode == SEAL_PASS) {
        uint8_t salt[16];
        RandomBytes(salt, 16);
        if (!Pbkdf2(pw, salt, 16, iters, key, 32)) { err = L"PBKDF2 fall\u00f3"; return false; }
        Append(out, salt, 16);
        PutU32(out, iters);
    } else {
        if (!to || !to->pub) { err = L"Falta la llave p\u00fablica del destinatario"; return false; }
        RandomBytes(key, 32);
        Bytes wrapped;
        if (!RsaWrap(to->pub, key, 32, wrapped)) { Wipe(key, 32); err = L"RSA no pudo envolver la llave"; return false; }
        Append(out, to->fp, 8);
        PutU16(out, (uint32_t)wrapped.size());
        Append(out, wrapped.data(), wrapped.size());
    }
    RandomBytes(nonce, 12);
    Bytes aad = out;   // la cabecera queda protegida por la etiqueta
    Append(out, nonce, 12);
    size_t tagAt = out.size();
    out.resize(out.size() + 16 + in.size());
    GcmKey k(key);
    Wipe(key, 32);
    if (!k.Run(true, nonce, aad.data(), aad.size(), in.data(), in.size(), out.data() + tagAt + 16, tag)) { err = L"AES-GCM fall\u00f3"; return false; }
    memcpy(out.data() + tagAt, tag, 16);
    return true;
}
// Desbloquea la privada de una llave mía (la guarda abierta en memoria)
static bool UnlockKey(RsaKey& k, const std::wstring& pw, std::wstring& err);
static bool OpenSealed(const Bytes& in, const std::wstring& pw, Bytes& out, std::wstring& err, std::wstring* how = nullptr) {
    out.clear();
    if (in.empty()) { err = L"Vac\u00edo"; return false; }
    int mode = in[0];
    if (mode == SEAL_NONE) { out.assign(in.begin() + 1, in.end()); if (how) *how = L"sin cifrar"; return true; }
    uint8_t key[32];
    size_t p = 1;
    if (mode == SEAL_PASS) {
        if (in.size() < 1 + 16 + 4 + 12 + 16) { err = L"Datos da\u00f1ados"; return false; }
        uint32_t iters = GetU32(&in[17]);
        if (iters < 1000 || iters > 50000000) { err = L"Datos da\u00f1ados"; return false; }
        if (!Pbkdf2(pw, &in[1], 16, iters, key, 32)) { err = L"PBKDF2 fall\u00f3"; return false; }
        p = 21;
        if (how) *how = L"AES-256-GCM con contrase\u00f1a";
    } else if (mode == SEAL_RSA) {
        if (in.size() < 1 + 8 + 2) { err = L"Datos da\u00f1ados"; return false; }
        size_t wl = GetU16(&in[9]);
        if (in.size() < 11 + wl + 28) { err = L"Datos da\u00f1ados"; return false; }
        std::lock_guard<std::mutex> l(g_keysMx);
        RsaKey* mine = nullptr;
        for (auto& k : g_keys) if (k.mine && memcmp(k.fp, &in[1], 8) == 0) { mine = &k; break; }
        if (!mine) { err = L"Est\u00e1 cifrado para la llave " + HexOf(&in[1], 8, true) + L", y esa llave privada no est\u00e1 en tu llavero"; return false; }
        if (mine->locked && !UnlockKey(*mine, pw, err)) { err = L"Es para tu llave \u00ab" + mine->name + L"\u00bb: " + err; return false; }
        Bytes k32;
        if (!RsaUnwrap(mine->priv, &in[11], wl, k32) || k32.size() != 32) { err = L"La llave privada no abre estos datos"; return false; }
        memcpy(key, k32.data(), 32);
        Wipe(k32.data(), 32);
        p = 11 + wl;
        if (how) *how = L"RSA-" + std::to_wstring(mine->bits) + L" (llave \u00ab" + mine->name + L"\u00bb) + AES-256-GCM";
    } else { err = L"Formato desconocido"; return false; }
    if (in.size() < p + 28) { Wipe(key, 32); err = L"Datos da\u00f1ados"; return false; }
    const uint8_t* nonce = &in[p];
    uint8_t tag[16];
    memcpy(tag, &in[p + 12], 16);
    size_t n = in.size() - p - 28;
    out.resize(n);
    GcmKey k(key);
    Wipe(key, 32);
    if (!k.Run(false, nonce, in.data(), p, in.data() + p + 28, n, out.data(), tag)) {
        out.clear();
        err = mode == SEAL_PASS ? L"Contrase\u00f1a incorrecta (o los datos fueron modificados)" : L"Los datos fueron modificados";
        return false;
    }
    return true;
}

static bool UnlockKey(RsaKey& k, const std::wstring& pw, std::wstring& err) {
    if (!k.mine) { err = L"No tienes la privada"; return false; }
    if (!k.locked && k.priv) return true;
    Bytes blob;
    if (k.sealedPriv.empty() || k.sealedPriv[0] == SEAL_RSA) { err = L"Llave da\u00f1ada"; return false; }
    if (k.sealedPriv[0] == SEAL_PASS && pw.empty()) { err = L"la llave privada tiene contrase\u00f1a: escr\u00edbela"; return false; }
    if (!OpenSealed(k.sealedPriv, pw, blob, err)) { err = L"contrase\u00f1a de la llave privada incorrecta"; return false; }
    k.priv = ImportBlob(BCRYPT_RSAFULLPRIVATE_BLOB, blob);
    Wipe(blob.data(), blob.size());
    if (!k.priv) { err = L"No se pudo importar la llave privada"; return false; }
    k.locked = false;
    return true;
}

static void LoadKeys() {
    std::lock_guard<std::mutex> l(g_keysMx);
    for (auto& k : g_keys) FreeKey(k);
    g_keys.clear();
    std::wstring dir = KeysDir();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring fn = fd.cFileName, ext = Lower(fn.substr(fn.find_last_of(L'.') == std::wstring::npos ? fn.size() : fn.find_last_of(L'.')));
        if (ext != L".tiokey" && ext != L".pem") continue;
        std::string t = ReadAllA(dir + L"\\" + fn);
        RsaKey k;
        k.file = dir + L"\\" + fn;
        k.name = Utf8ToW(LineValue(t, "Nombre:"));
        if (k.name.empty()) k.name = fn.substr(0, fn.find_last_of(L'.'));
        k.created = Utf8ToW(LineValue(t, "Creada:"));
        k.spki = PemBlock(t, "PUBLIC KEY");
        if (ext == L".tiokey") { k.sealedPriv = PemBlock(t, "TIO PRIVATE KEY"); k.mine = !k.sealedPriv.empty(); }
        if (!FillPublic(k)) continue;
        bool dup = false;
        for (auto& o : g_keys) if (!memcmp(o.fp, k.fp, 32)) { dup = true; if (k.mine && !o.mine) { FreeKey(o); o = k; k.pub = nullptr; } break; }
        if (dup) { FreeKey(k); continue; }
        g_keys.push_back(k);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_keys.begin(), g_keys.end(), [](const RsaKey& a, const RsaKey& b) { if (a.mine != b.mine) return a.mine; return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0; });
}
static std::string KeyFileText(const std::wstring& name, const Bytes& spki, const Bytes* sealed) {
    std::string s = "Nombre: " + WToUtf8(name) + "\r\nCreada: " + WToUtf8(NowStamp()) + "\r\nPrograma: Esteganografo - Created by @tio.sistemas (TikTok)\r\n\r\n";
    s += Pem(spki, "PUBLIC KEY");
    if (sealed) s += "\r\n" + Pem(*sealed, "TIO PRIVATE KEY");
    return s;
}
// Crea un par de llaves y lo guarda en el llavero
static bool CreateKeyPair(const std::wstring& name, int bits, const std::wstring& pw, std::wstring& err) {
    BCRYPT_KEY_HANDLE h = nullptr;
    if (!NT_SUCCESS(BCryptGenerateKeyPair(RsaAlg(), &h, (ULONG)bits, 0)) || !NT_SUCCESS(BCryptFinalizeKeyPair(h, 0))) { err = L"Windows no pudo generar la llave RSA"; return false; }
    Bytes priv = ExportBlob(h, BCRYPT_RSAFULLPRIVATE_BLOB), spki = SpkiOf(h);
    BCryptDestroyKey(h);
    if (priv.empty() || spki.empty()) { err = L"No se pudo exportar la llave"; return false; }
    Bytes sealed;
    bool ok = SealBytes(pw.empty() ? SEAL_NONE : SEAL_PASS, pw, nullptr, priv, sealed, err);
    Wipe(priv.data(), priv.size());
    if (!ok) return false;
    std::wstring path = KeysDir() + L"\\" + SafeName(name) + L".tiokey";
    for (int i = 2; FileExists(path); ++i) path = KeysDir() + L"\\" + SafeName(name) + Fmt(L" (%d).tiokey", i);
    std::string t = KeyFileText(name, spki, &sealed);
    if (!WriteAllA(path, t.data(), t.size())) { err = L"No se pudo guardar " + path; return false; }
    LoadKeys();
    return true;
}
// Importa una llave pública PEM (de un amigo) o una .tiokey completa
static bool ImportKeyText(const std::string& text, std::wstring name, std::wstring& err, std::wstring* outName = nullptr) {
    Bytes spki = PemBlock(text, "PUBLIC KEY");
    if (spki.empty()) { err = L"No hay ning\u00fan bloque \u00ab-----BEGIN PUBLIC KEY-----\u00bb"; return false; }
    RsaKey k;
    k.spki = spki;
    if (!FillPublic(k)) { err = L"No es una llave RSA v\u00e1lida"; return false; }
    FreeKey(k);
    Bytes sealed = PemBlock(text, "TIO PRIVATE KEY");
    std::string nm = LineValue(text, "Nombre:");
    if (name.empty()) name = nm.empty() ? L"contacto" : Utf8ToW(nm);
    {
        std::lock_guard<std::mutex> l(g_keysMx);
        for (auto& o : g_keys)
            if (!memcmp(o.fp, k.fp, 32) && (o.mine || sealed.empty())) { err = L"Esa llave ya est\u00e1 en tu llavero como \u00ab" + o.name + L"\u00bb"; return false; }
    }
    std::wstring ext = sealed.empty() ? L".pem" : L".tiokey";
    std::wstring path = KeysDir() + L"\\" + SafeName(name) + ext;
    for (int i = 2; FileExists(path); ++i) path = KeysDir() + L"\\" + SafeName(name) + Fmt(L" (%d)", i) + ext;
    std::string t = KeyFileText(name, spki, sealed.empty() ? nullptr : &sealed);
    if (!WriteAllA(path, t.data(), t.size())) { err = L"No se pudo guardar la llave"; return false; }
    if (outName) *outName = name;
    LoadKeys();
    return true;
}

// ---------------------------------------------------------------------
//  Cifrado de archivos (por bloques de 1 MiB, cualquier tamaño)
//    "TIOCRYP1" [modo] (contraseña: sal 16, iter 4 | RSA: huella 8, len 2, envuelta)
//    [tamaño de bloque 4][nonce base 12]
//    bloques: [len 4 (bit alto = último)][cifrado][tag 16]
//    bloque 0 = nombre original y tamaño; luego los datos.
//    AAD = SHA-256(cabecera) + número de bloque + "último": no se puede
//    cortar, reordenar ni cambiar nada sin que se note.
// ---------------------------------------------------------------------
static const char kFileMagic[8] = { 'T', 'I', 'O', 'C', 'R', 'Y', 'P', '1' };
typedef std::function<bool(uint64_t done, uint64_t total)> Progress;   // false = cancelar

static void ChunkNonce(const uint8_t base[12], uint64_t idx, uint8_t out[12]) {
    memcpy(out, base, 12);
    for (int i = 0; i < 8; ++i) out[4 + i] ^= (uint8_t)(idx >> (56 - 8 * i));
}
static void ChunkAad(const Bytes& hh, uint64_t idx, bool last, uint8_t aad[41]) {
    memcpy(aad, hh.data(), 32);
    for (int i = 0; i < 8; ++i) aad[32 + i] = (uint8_t)(idx >> (56 - 8 * i));
    aad[40] = last ? 1 : 0;
}
static bool EncryptFile(const std::wstring& src, const std::wstring& dst, int mode, const std::wstring& pw, const RsaKey* to, const Progress& prog, std::wstring& err) {
    HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) { err = L"No se pudo abrir " + FileNameOf(src); return false; }
    LARGE_INTEGER sz = {};
    GetFileSizeEx(in, &sz);
    FILETIME mt = {};
    GetFileTime(in, nullptr, nullptr, &mt);
    uint8_t key[32];
    Bytes hdr(kFileMagic, kFileMagic + 8);
    hdr.push_back((uint8_t)mode);
    if (mode == SEAL_PASS) {
        uint8_t salt[16];
        RandomBytes(salt, 16);
        if (!Pbkdf2(pw, salt, 16, kPbkdfIters, key, 32)) { CloseHandle(in); err = L"PBKDF2 fall\u00f3"; return false; }
        Append(hdr, salt, 16);
        PutU32(hdr, kPbkdfIters);
    } else {
        if (!to || !to->pub) { CloseHandle(in); err = L"Elige la llave p\u00fablica del destinatario"; return false; }
        RandomBytes(key, 32);
        Bytes w;
        if (!RsaWrap(to->pub, key, 32, w)) { CloseHandle(in); err = L"RSA fall\u00f3"; return false; }
        Append(hdr, to->fp, 8);
        PutU16(hdr, (uint32_t)w.size());
        Append(hdr, w.data(), w.size());
    }
    const uint32_t chunk = 1 << 20;
    PutU32(hdr, chunk);
    uint8_t base[12];
    RandomBytes(base, 12);
    Append(hdr, base, 12);
    Bytes hh = Sha256Of(hdr.data(), hdr.size());
    HANDLE out = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); Wipe(key, 32); err = L"No se pudo crear " + FileNameOf(dst); return false; }
    GcmKey gk(key);
    Wipe(key, 32);
    DWORD w = 0;
    bool ok = WriteFile(out, hdr.data(), (DWORD)hdr.size(), &w, nullptr) != FALSE;
    auto writeChunk = [&](uint64_t idx, const uint8_t* p, size_t n, bool last) {
        uint8_t nonce[12], aad[41], tag[16];
        ChunkNonce(base, idx, nonce);
        ChunkAad(hh, idx, last, aad);
        Bytes ct(n + 4);
        uint32_t l = (uint32_t)n | (last ? 0x80000000u : 0);
        ct[0] = (uint8_t)(l >> 24); ct[1] = (uint8_t)(l >> 16); ct[2] = (uint8_t)(l >> 8); ct[3] = (uint8_t)l;
        if (!gk.Run(true, nonce, aad, 41, p, n, ct.data() + 4, tag)) return false;
        Append(ct, tag, 16);
        DWORD ww = 0;
        return WriteFile(out, ct.data(), (DWORD)ct.size(), &ww, nullptr) && ww == ct.size();
    };
    Bytes meta;
    std::string nm = WToUtf8(FileNameOf(src));
    PutU16(meta, (uint32_t)nm.size());
    Append(meta, nm.data(), nm.size());
    PutU64(meta, (uint64_t)sz.QuadPart);
    PutU64(meta, ((uint64_t)mt.dwHighDateTime << 32) | mt.dwLowDateTime);
    ok = ok && writeChunk(0, meta.data(), meta.size(), false);
    Bytes buf(chunk);
    uint64_t done = 0, idx = 1;
    for (;;) {
        if (!ok) break;
        DWORD rd = 0;
        size_t got = 0;
        while (got < chunk) {   // bloque completo (salvo el final)
            if (!ReadFile(in, buf.data() + got, (DWORD)(chunk - got), &rd, nullptr)) { ok = false; break; }
            if (!rd) break;
            got += rd;
        }
        if (!ok) break;
        done += got;
        bool last = done >= (uint64_t)sz.QuadPart || got < chunk;
        ok = writeChunk(idx++, buf.data(), got, last);
        if (prog && !prog(done, (uint64_t)sz.QuadPart)) { ok = false; err = L"Cancelado"; }
        if (last) break;
    }
    Wipe(buf.data(), buf.size());
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) { DeleteFileW(dst.c_str()); if (err.empty()) err = L"Error al escribir"; }
    return ok;
}
// Lee la cabecera: modo y, si es RSA, para qué llave está
struct FileHead { bool ok = false; int mode = 0; uint8_t fp[8] = {}; size_t len = 0; };
static FileHead PeekEncrypted(const std::wstring& path) {
    FileHead fh;
    std::string s = ReadAllA(path, 4096);
    if (s.size() < 9 + 16 || memcmp(s.data(), kFileMagic, 8) != 0) return fh;
    fh.mode = (uint8_t)s[8];
    if (fh.mode == SEAL_RSA && s.size() >= 17) memcpy(fh.fp, s.data() + 9, 8);
    fh.ok = fh.mode == SEAL_PASS || fh.mode == SEAL_RSA;
    return fh;
}
static bool DecryptFile(const std::wstring& src, const std::wstring& outDir, const std::wstring& pw, const Progress& prog, std::wstring& outPath, std::wstring& err) {
    HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) { err = L"No se pudo abrir"; return false; }
    LARGE_INTEGER total = {};
    GetFileSizeEx(in, &total);
    auto readN = [&](void* p, size_t n) { DWORD rd = 0; size_t got = 0; while (got < n) { if (!ReadFile(in, (uint8_t*)p + got, (DWORD)(n - got), &rd, nullptr) || !rd) return false; got += rd; } return true; };
    Bytes hdr(9);
    if (!readN(hdr.data(), 9) || memcmp(hdr.data(), kFileMagic, 8) != 0) { CloseHandle(in); err = L"No es un archivo cifrado por este programa (.tio)"; return false; }
    int mode = hdr[8];
    uint8_t key[32];
    if (mode == SEAL_PASS) {
        hdr.resize(9 + 20);
        if (!readN(&hdr[9], 20)) { CloseHandle(in); err = L"Archivo da\u00f1ado"; return false; }
        uint32_t it = GetU32(&hdr[25]);
        if (it < 1000 || it > 50000000 || !Pbkdf2(pw, &hdr[9], 16, it, key, 32)) { CloseHandle(in); err = L"Archivo da\u00f1ado"; return false; }
    } else if (mode == SEAL_RSA) {
        hdr.resize(9 + 10);
        if (!readN(&hdr[9], 10)) { CloseHandle(in); err = L"Archivo da\u00f1ado"; return false; }
        size_t wl = GetU16(&hdr[17]);
        hdr.resize(19 + wl);
        if (wl > 2048 || !readN(&hdr[19], wl)) { CloseHandle(in); err = L"Archivo da\u00f1ado"; return false; }
        std::lock_guard<std::mutex> l(g_keysMx);
        RsaKey* mine = nullptr;
        for (auto& k : g_keys) if (k.mine && !memcmp(k.fp, &hdr[9], 8)) { mine = &k; break; }
        if (!mine) { CloseHandle(in); err = L"Est\u00e1 cifrado para la llave " + HexOf(&hdr[9], 8, true) + L" y no tienes esa llave privada"; return false; }
        if (mine->locked && !UnlockKey(*mine, pw, err)) { CloseHandle(in); err = L"Para tu llave \u00ab" + mine->name + L"\u00bb: " + err; return false; }
        Bytes k32;
        if (!RsaUnwrap(mine->priv, &hdr[19], wl, k32) || k32.size() != 32) { CloseHandle(in); err = L"Tu llave privada no abre este archivo"; return false; }
        memcpy(key, k32.data(), 32);
        Wipe(k32.data(), 32);
    } else { CloseHandle(in); err = L"Modo desconocido"; return false; }
    size_t at = hdr.size();
    hdr.resize(at + 16);
    if (!readN(&hdr[at], 16)) { CloseHandle(in); Wipe(key, 32); err = L"Archivo da\u00f1ado"; return false; }
    uint32_t chunk = GetU32(&hdr[at]);
    uint8_t base[12];
    memcpy(base, &hdr[at + 4], 12);
    if (chunk == 0 || chunk > (64u << 20)) { CloseHandle(in); Wipe(key, 32); err = L"Archivo da\u00f1ado"; return false; }
    Bytes hh = Sha256Of(hdr.data(), hdr.size());
    GcmKey gk(key);
    Wipe(key, 32);
    Bytes ct, pt;
    auto readChunk = [&](uint64_t idx, bool& last) -> bool {
        uint8_t lb[4];
        if (!readN(lb, 4)) { err = L"El archivo est\u00e1 cortado (incompleto)"; return false; }
        uint32_t l = GetU32(lb);
        last = (l & 0x80000000u) != 0;
        l &= 0x7FFFFFFF;
        if (l > chunk && idx > 0) { err = L"Archivo da\u00f1ado"; return false; }
        if (l > (1u << 16) && idx == 0) { err = L"Archivo da\u00f1ado"; return false; }
        ct.resize(l + 16);
        if (!readN(ct.data(), ct.size())) { err = L"El archivo est\u00e1 cortado (incompleto)"; return false; }
        uint8_t nonce[12], aad[41], tag[16];
        ChunkNonce(base, idx, nonce);
        ChunkAad(hh, idx, last, aad);
        memcpy(tag, ct.data() + l, 16);
        pt.resize(l);
        if (!gk.Run(false, nonce, aad, 41, ct.data(), l, pt.data(), tag)) {
            err = idx == 0 && mode == SEAL_PASS ? L"Contrase\u00f1a incorrecta" : L"El archivo fue modificado o est\u00e1 da\u00f1ado (bloque " + std::to_wstring(idx) + L")";
            return false;
        }
        return true;
    };
    bool last = false;
    if (!readChunk(0, last) || pt.size() < 18) { CloseHandle(in); if (err.empty()) err = L"Archivo da\u00f1ado"; return false; }
    size_t nl = GetU16(pt.data());
    if (2 + nl + 16 > pt.size()) { CloseHandle(in); err = L"Archivo da\u00f1ado"; return false; }
    std::wstring name = SafeName(Utf8ToW(std::string((const char*)&pt[2], nl)));
    uint64_t origSize = GetU64(&pt[2 + nl]), mtime = GetU64(&pt[2 + nl + 8]);
    outPath = outDir + L"\\" + name;
    if (FileExists(outPath)) {
        std::wstring stem = name, ext;
        size_t d = name.find_last_of(L'.');
        if (d != std::wstring::npos && d > 0) { stem = name.substr(0, d); ext = name.substr(d); }
        outPath = outDir + L"\\" + stem + L" (descifrado)" + ext;
        for (int i = 2; FileExists(outPath); ++i) outPath = outDir + L"\\" + stem + Fmt(L" (descifrado %d)", i) + ext;
    }
    std::wstring tmp = outPath + L".parcial";
    HANDLE out = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); err = L"No se pudo crear el archivo de salida"; return false; }
    bool ok = !last;
    if (last) err = L"Archivo da\u00f1ado";
    uint64_t idx = 1, done = 0;
    while (ok) {
        if (!readChunk(idx++, last)) { ok = false; break; }
        DWORD w = 0;
        if (!pt.empty() && (!WriteFile(out, pt.data(), (DWORD)pt.size(), &w, nullptr) || w != pt.size())) { ok = false; err = L"Error al escribir (\u00bfdisco lleno?)"; break; }
        done += pt.size();
        if (prog && !prog(done, origSize)) { ok = false; err = L"Cancelado"; break; }
        if (last) break;
    }
    if (ok && done != origSize) { ok = false; err = L"El tama\u00f1o no coincide: archivo da\u00f1ado"; }
    if (ok) { FILETIME ft = { (DWORD)mtime, (DWORD)(mtime >> 32) }; SetFileTime(out, nullptr, nullptr, &ft); }
    Wipe(pt.data(), pt.size());
    CloseHandle(out);
    CloseHandle(in);
    if (!ok) { DeleteFileW(tmp.c_str()); outPath.clear(); return false; }
    if (!MoveFileExW(tmp.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp.c_str()); err = L"No se pudo renombrar la salida"; return false; }
    return true;
}

// ---------------------------------------------------------------------
//  Firmas: archivo.sig (texto) con la huella del firmante y la firma PSS
// ---------------------------------------------------------------------
static bool HashFile(const std::wstring& path, Bytes& h, const Progress& prog) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    Sha256 s;
    Bytes buf(1 << 20);
    DWORD rd = 0;
    uint64_t done = 0;
    while (ReadFile(f, buf.data(), (DWORD)buf.size(), &rd, nullptr) && rd) { s.Add(buf.data(), rd); done += rd; if (prog && !prog(done, (uint64_t)sz.QuadPart)) { CloseHandle(f); return false; } }
    CloseHandle(f);
    h = s.Done();
    return true;
}
static bool SignFile(const std::wstring& path, RsaKey& k, const std::wstring& pw, std::wstring& sigPath, std::wstring& err) {
    if (k.locked && !UnlockKey(k, pw, err)) return false;
    Bytes h, sig;
    if (!HashFile(path, h, nullptr)) { err = L"No se pudo leer el archivo"; return false; }
    if (!RsaSign(k.priv, h, sig)) { err = L"No se pudo firmar"; return false; }
    std::string t = "Archivo: " + WToUtf8(FileNameOf(path)) + "\r\nFirmante: " + WToUtf8(k.name) + "\r\nHuella: " + WToUtf8(HexOf(k.fp, 32)) + "\r\nSHA-256: " +
                    WToUtf8(HexOf(h.data(), 32)) + "\r\nFecha: " + WToUtf8(NowStamp()) + "\r\n\r\n" + Pem(sig, "TIO SIGNATURE") + "\r\n" + Pem(k.spki, "PUBLIC KEY");
    sigPath = path + L".sig";
    if (!WriteAllA(sigPath, t.data(), t.size())) { err = L"No se pudo guardar la firma"; return false; }
    return true;
}
// Devuelve texto con el resultado. ok = firma válida
static bool VerifyFile(const std::wstring& path, const std::wstring& sigPath, std::wstring& report) {
    std::string t = ReadAllA(sigPath);
    Bytes sig = PemBlock(t, "TIO SIGNATURE"), spki = PemBlock(t, "PUBLIC KEY");
    if (sig.empty() || spki.empty()) { report = L"No es un archivo de firma v\u00e1lido (.sig)"; return false; }
    RsaKey k;
    k.spki = spki;
    if (!FillPublic(k)) { report = L"La llave de la firma no es v\u00e1lida"; return false; }
    Bytes h;
    if (!HashFile(path, h, nullptr)) { FreeKey(k); report = L"No se pudo leer el archivo"; return false; }
    bool ok = RsaVerify(k.pub, h, sig);
    std::wstring who = Utf8ToW(LineValue(t, "Firmante:")), known;
    {
        std::lock_guard<std::mutex> l(g_keysMx);
        for (auto& o : g_keys) if (!memcmp(o.fp, k.fp, 32)) { known = o.name; break; }
    }
    if (!ok) report = L"\u2716 FIRMA INV\u00c1LIDA: el archivo fue modificado despu\u00e9s de firmarse, o la firma es de otro archivo.";
    else if (!known.empty()) report = L"\u2714 FIRMA V\u00c1LIDA de \u00ab" + known + L"\u00bb (llave de tu llavero). El archivo no fue modificado.";
    else report = L"\u2714 La firma es correcta, PERO la llave no est\u00e1 en tu llavero (dice ser \u00ab" + who + L"\u00bb). Comprueba la huella con esa persona:\r\n" + k.FpText();
    report += L"\r\nHuella del firmante: " + HexOf(k.fp, 32, true) + L"\r\nSHA-256 del archivo: " + HexOf(h.data(), 32);
    FreeKey(k);
    return ok;
}
