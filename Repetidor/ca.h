// =====================================================================
//  ca.h - Autoridad certificadora propia (para ver el HTTPS del navegador)
//  - Dos claves RSA-2048 guardadas por Windows (almacén de claves del usuario):
//      CA    firma los certificados
//      hoja  la misma para todos los sitios (así basta UNA huella para Chrome)
//  - El certificado de la CA se guarda en %LOCALAPPDATA%\tio.sistemas\Repetidor\ca.cer
//  - Para cada sitio se crea al vuelo un certificado (SAN = el dominio o IP)
//    firmado por la CA, y se guarda en memoria con su credencial SChannel.
// =====================================================================
#pragma once
#include "red.h"
#include <ncrypt.h>
#include <mutex>

static const wchar_t* kCaKeyName = L"tio.sistemas-Repetidor-CA-v1";
static const wchar_t* kLeafKeyName = L"tio.sistemas-Repetidor-Hoja-v1";
static const wchar_t* kCaSubject = L"CN=Repetidor CA (tio.sistemas), O=tio.sistemas, OU=Solo para pruebas en tu propia PC";

struct CertAuth {
    std::mutex m;
    bool ok = false;
    std::wstring err;
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE caKey = 0, leafKey = 0;
    PCCERT_CONTEXT caCert = nullptr;
    std::vector<BYTE> caDer;
    std::vector<BYTE> leafPub;          // CERT_PUBLIC_KEY_INFO (estructura en memoria)
    std::wstring spkiB64;               // sha256(SPKI de la hoja) en base64 (para Chrome)
    std::wstring caSha1;                // huella de la CA (para mostrar)
    std::string caSki;                  // identificador de la clave de la CA
    struct Leaf { PCCERT_CONTEXT cert; CredHandle cred; };
    std::map<std::wstring, Leaf> cache;
};
static CertAuth g_ca;

static std::wstring CaDir() {
    PWSTR p = nullptr;
    std::wstring r;
    if (SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p) == S_OK) r = std::wstring(p) + L"\\tio.sistemas\\Repetidor";
    if (p) CoTaskMemFree(p);
    return r;
}

static NCRYPT_KEY_HANDLE CaOpenOrCreateKey(NCRYPT_PROV_HANDLE prov, const wchar_t* name, bool& created) {
    NCRYPT_KEY_HANDLE k = 0;
    created = false;
    if (NCryptOpenKey(prov, &k, name, 0, 0) == ERROR_SUCCESS) return k;
    if (NCryptCreatePersistedKey(prov, &k, BCRYPT_RSA_ALGORITHM, name, 0, 0) != ERROR_SUCCESS) return 0;
    DWORD len = 2048, usage = NCRYPT_ALLOW_ALL_USAGES;
    NCryptSetProperty(k, NCRYPT_LENGTH_PROPERTY, (PBYTE)&len, sizeof(len), 0);
    NCryptSetProperty(k, NCRYPT_KEY_USAGE_PROPERTY, (PBYTE)&usage, sizeof(usage), 0);
    if (NCryptFinalizeKey(k, 0) != ERROR_SUCCESS) { NCryptFreeObject(k); NCryptDeleteKey(k, 0); return 0; }
    created = true;
    return k;
}

static std::vector<BYTE> CaExportPub(NCRYPT_KEY_HANDLE k) {
    std::vector<BYTE> v;
    DWORD cb = 0;
    if (!CryptExportPublicKeyInfo(k, 0, X509_ASN_ENCODING, nullptr, &cb)) return v;
    v.resize(cb);
    if (!CryptExportPublicKeyInfo(k, 0, X509_ASN_ENCODING, (PCERT_PUBLIC_KEY_INFO)v.data(), &cb)) v.clear();
    return v;
}

static std::vector<BYTE> CaEncode(LPCSTR type, const void* s) {
    std::vector<BYTE> v;
    DWORD cb = 0;
    if (!CryptEncodeObject(X509_ASN_ENCODING, type, s, nullptr, &cb)) return v;
    v.resize(cb);
    if (!CryptEncodeObject(X509_ASN_ENCODING, type, s, v.data(), &cb)) v.clear();
    else v.resize(cb);
    return v;
}

static std::vector<BYTE> CaName(const std::wstring& x500) {
    std::vector<BYTE> v;
    DWORD cb = 0;
    if (!CertStrToNameW(X509_ASN_ENCODING, x500.c_str(), CERT_X500_NAME_STR | CERT_NAME_STR_COMMA_FLAG, nullptr, nullptr, &cb, nullptr)) return v;
    v.resize(cb);
    if (!CertStrToNameW(X509_ASN_ENCODING, x500.c_str(), CERT_X500_NAME_STR | CERT_NAME_STR_COMMA_FLAG, nullptr, v.data(), &cb, nullptr)) v.clear();
    return v;
}

static std::wstring CaHexHash(LPCWSTR alg, const BYTE* d, size_t n, bool colon) {
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    BYTE out[64];
    DWORD dl = 0, cb = 0;
    std::wstring s;
    if (BCryptOpenAlgorithmProvider(&a, alg, nullptr, 0) != 0) return s;
    BCryptGetProperty(a, BCRYPT_HASH_LENGTH, (PUCHAR)&dl, sizeof(dl), &cb, 0);
    BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0);
    BCryptHashData(h, (PUCHAR)d, (ULONG)n, 0);
    BCryptFinishHash(h, out, dl, 0);
    BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(a, 0);
    for (DWORD i = 0; i < dl; ++i) { if (colon && i) s += L':'; s += Fmt(L"%02X", out[i]); }
    return s;
}
static std::string CaRawHash(LPCWSTR alg, const BYTE* d, size_t n) {
    std::wstring hx = CaHexHash(alg, d, n, false);
    std::string r;
    for (size_t i = 0; i + 1 < hx.size(); i += 2) r += (char)wcstoul(hx.substr(i, 2).c_str(), nullptr, 16);
    return r;
}

// Crea y firma un certificado X.509 v3 (DER)
static std::vector<BYTE> CaMakeCert(const std::wstring& subject, const std::vector<BYTE>& issuer, PCERT_PUBLIC_KEY_INFO pub,
                                    NCRYPT_KEY_HANDLE signer, bool isCA, const std::wstring& host, int days, const std::string& aki = std::string()) {
    std::vector<BYTE> out;
    std::vector<BYTE> subj = CaName(subject);
    if (subj.empty() || issuer.empty()) return out;
    BYTE serial[16];
    BCryptGenRandom(nullptr, serial, sizeof(serial), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    serial[15] = (BYTE)((serial[15] & 0x7F) | 0x10);   // positivo y de 16 bytes (va al revés: little-endian)
    CRYPT_ALGORITHM_IDENTIFIER alg = { (LPSTR)szOID_RSA_SHA256RSA, { 0, nullptr } };
    CERT_INFO ci = {};
    ci.dwVersion = CERT_V3;
    ci.SerialNumber = { sizeof(serial), serial };
    ci.SignatureAlgorithm = alg;
    ci.Issuer = { (DWORD)issuer.size(), (BYTE*)issuer.data() };
    ci.Subject = { (DWORD)subj.size(), subj.data() };
    ci.SubjectPublicKeyInfo = *pub;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER u = { { now.dwLowDateTime, now.dwHighDateTime } };
    ULARGE_INTEGER a = u, b = u;
    a.QuadPart -= 2ULL * 86400 * 10000000ULL;                   // válido desde hace 2 días (relojes desajustados)
    b.QuadPart += (ULONGLONG)days * 86400 * 10000000ULL;
    ci.NotBefore = { a.LowPart, a.HighPart };
    ci.NotAfter = { b.LowPart, b.HighPart };

    std::vector<std::vector<BYTE>> blobs;
    std::vector<CERT_EXTENSION> ext;
    auto add = [&](LPCSTR oid, BOOL critical, std::vector<BYTE> v) {
        if (v.empty()) return;
        blobs.push_back(std::move(v));
        CERT_EXTENSION e = { (LPSTR)oid, critical, { (DWORD)blobs.back().size(), blobs.back().data() } };
        ext.push_back(e);
    };
    blobs.reserve(8);
    CERT_BASIC_CONSTRAINTS2_INFO bc = { isCA ? TRUE : FALSE, FALSE, 0 };
    add(szOID_BASIC_CONSTRAINTS2, TRUE, CaEncode(X509_BASIC_CONSTRAINTS2, &bc));
    BYTE ku = isCA ? (BYTE)(CERT_KEY_CERT_SIGN_KEY_USAGE | CERT_CRL_SIGN_KEY_USAGE | CERT_DIGITAL_SIGNATURE_KEY_USAGE)
                   : (BYTE)(CERT_DIGITAL_SIGNATURE_KEY_USAGE | CERT_KEY_ENCIPHERMENT_KEY_USAGE);
    CRYPT_BIT_BLOB kub = { 1, &ku, 0 };
    add(szOID_KEY_USAGE, TRUE, CaEncode(X509_KEY_USAGE, &kub));
    // Identificador de clave (ayuda a Windows/Firefox a encadenar)
    std::string ski = CaRawHash(BCRYPT_SHA1_ALGORITHM, pub->PublicKey.pbData, pub->PublicKey.cbData);
    CRYPT_DATA_BLOB skiBlob = { (DWORD)ski.size(), (BYTE*)ski.data() };
    add(szOID_SUBJECT_KEY_IDENTIFIER, FALSE, CaEncode(szOID_SUBJECT_KEY_IDENTIFIER, &skiBlob));
    CERT_AUTHORITY_KEY_ID2_INFO ak = {};
    if (!aki.empty()) {   // identificador de la clave de la CA que firma (lo exigen los clientes estrictos)
        ak.KeyId = { (DWORD)aki.size(), (BYTE*)aki.data() };
        add(szOID_AUTHORITY_KEY_IDENTIFIER2, FALSE, CaEncode(X509_AUTHORITY_KEY_ID2, &ak));
    }
    BYTE ip[16];
    if (!isCA) {
        LPSTR eku[] = { (LPSTR)szOID_PKIX_KP_SERVER_AUTH };
        CERT_ENHKEY_USAGE eu = { 1, eku };
        add(szOID_ENHANCED_KEY_USAGE, FALSE, CaEncode(X509_ENHANCED_KEY_USAGE, &eu));
        CERT_ALT_NAME_ENTRY an = {};
        std::wstring h = host;
        if (h.size() > 2 && h.front() == L'[') h = h.substr(1, h.size() - 2);
        if (InetPtonW(AF_INET, h.c_str(), ip) == 1) { an.dwAltNameChoice = CERT_ALT_NAME_IP_ADDRESS; an.IPAddress = { 4, ip }; }
        else if (InetPtonW(AF_INET6, h.c_str(), ip) == 1) { an.dwAltNameChoice = CERT_ALT_NAME_IP_ADDRESS; an.IPAddress = { 16, ip }; }
        else { an.dwAltNameChoice = CERT_ALT_NAME_DNS_NAME; an.pwszDNSName = (LPWSTR)h.c_str(); }
        CERT_ALT_NAME_INFO ani = { 1, &an };
        add(szOID_SUBJECT_ALT_NAME2, FALSE, CaEncode(X509_ALTERNATE_NAME, &ani));
    }
    ci.cExtension = (DWORD)ext.size();
    ci.rgExtension = ext.data();
    DWORD cb = 0;
    if (!CryptSignAndEncodeCertificate(signer, AT_SIGNATURE, X509_ASN_ENCODING, X509_CERT_TO_BE_SIGNED, &ci, &alg, nullptr, nullptr, &cb)) return out;
    out.resize(cb);
    if (!CryptSignAndEncodeCertificate(signer, AT_SIGNATURE, X509_ASN_ENCODING, X509_CERT_TO_BE_SIGNED, &ci, &alg, nullptr, out.data(), &cb)) out.clear();
    else out.resize(cb);
    return out;
}

static void CaFreeCache() {
    for (auto& kv : g_ca.cache) { FreeCredentialsHandle(&kv.second.cred); CertFreeCertificateContext(kv.second.cert); }
    g_ca.cache.clear();
}

// Carga (o crea la primera vez) la CA. Llamar con g_ca.m bloqueado o al inicio.
static bool CaInitLocked(bool regenerate = false) {
    CaFreeCache();
    if (g_ca.caCert) { CertFreeCertificateContext(g_ca.caCert); g_ca.caCert = nullptr; }
    if (g_ca.caKey) { NCryptFreeObject(g_ca.caKey); g_ca.caKey = 0; }
    if (g_ca.leafKey) { NCryptFreeObject(g_ca.leafKey); g_ca.leafKey = 0; }
    g_ca.ok = false;
    if (!g_ca.prov && NCryptOpenStorageProvider(&g_ca.prov, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS) { g_ca.err = L"No se pudo abrir el almacén de claves de Windows"; return false; }
    std::wstring dir = CaDir(), cerPath = dir + L"\\ca.cer";
    if (regenerate) {
        NCRYPT_KEY_HANDLE k = 0;
        if (NCryptOpenKey(g_ca.prov, &k, kCaKeyName, 0, 0) == ERROR_SUCCESS) NCryptDeleteKey(k, 0);
        if (NCryptOpenKey(g_ca.prov, &k, kLeafKeyName, 0, 0) == ERROR_SUCCESS) NCryptDeleteKey(k, 0);
        DeleteFileW(cerPath.c_str());
    }
    bool newCa = false, newLeaf = false;
    g_ca.caKey = CaOpenOrCreateKey(g_ca.prov, kCaKeyName, newCa);
    g_ca.leafKey = CaOpenOrCreateKey(g_ca.prov, kLeafKeyName, newLeaf);
    if (!g_ca.caKey || !g_ca.leafKey) { g_ca.err = L"No se pudieron crear las claves RSA"; return false; }
    std::vector<BYTE> caPub = CaExportPub(g_ca.caKey);
    g_ca.leafPub = CaExportPub(g_ca.leafKey);
    if (caPub.empty() || g_ca.leafPub.empty()) { g_ca.err = L"No se pudo leer la clave pública"; return false; }
    // Certificado de la CA: el guardado, si corresponde a la clave
    std::vector<BYTE> der;
    HANDLE f = CreateFileW(cerPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD sz = GetFileSize(f, nullptr), rd = 0;
        if (sz > 0 && sz < 65536) { der.resize(sz); ReadFile(f, der.data(), sz, &rd, nullptr); der.resize(rd); }
        CloseHandle(f);
    }
    PCCERT_CONTEXT cc = der.empty() ? nullptr : CertCreateCertificateContext(X509_ASN_ENCODING, der.data(), (DWORD)der.size());
    if (cc && (newCa || !CertComparePublicKeyInfo(X509_ASN_ENCODING, &cc->pCertInfo->SubjectPublicKeyInfo, (PCERT_PUBLIC_KEY_INFO)caPub.data()))) {
        CertFreeCertificateContext(cc);
        cc = nullptr;
    }
    if (!cc) {
        std::vector<BYTE> issuer = CaName(kCaSubject);
        der = CaMakeCert(kCaSubject, issuer, (PCERT_PUBLIC_KEY_INFO)caPub.data(), g_ca.caKey, true, L"", 3650);
        if (der.empty()) { g_ca.err = Fmt(L"No se pudo firmar el certificado de la CA (error %u)", GetLastError()); return false; }
        cc = CertCreateCertificateContext(X509_ASN_ENCODING, der.data(), (DWORD)der.size());
        if (!cc) { g_ca.err = L"Certificado de la CA inválido"; return false; }
        SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        f = CreateFileW(cerPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, der.data(), (DWORD)der.size(), &w, nullptr); CloseHandle(f); }
    }
    g_ca.caCert = cc;
    g_ca.caSki = CaRawHash(BCRYPT_SHA1_ALGORITHM, cc->pCertInfo->SubjectPublicKeyInfo.PublicKey.pbData, cc->pCertInfo->SubjectPublicKeyInfo.PublicKey.cbData);
    g_ca.caDer.assign(cc->pbCertEncoded, cc->pbCertEncoded + cc->cbCertEncoded);
    g_ca.caSha1 = CaHexHash(BCRYPT_SHA1_ALGORITHM, g_ca.caDer.data(), g_ca.caDer.size(), true);
    // Huella SPKI de la hoja (Chrome/Edge: --ignore-certificate-errors-spki-list)
    std::vector<BYTE> spki = CaEncode(X509_PUBLIC_KEY_INFO, g_ca.leafPub.data());
    std::string h = CaRawHash(BCRYPT_SHA256_ALGORITHM, spki.data(), spki.size());
    g_ca.spkiB64 = Utf8ToW(B64Enc(h));
    g_ca.ok = true;
    g_ca.err.clear();
    return true;
}
static bool CaInit(bool regenerate = false) { std::lock_guard<std::mutex> lk(g_ca.m); return CaInitLocked(regenerate); }

// Credencial SChannel de servidor para 'host' (la crea la primera vez)
static bool CaCredFor(const std::wstring& hostIn, CredHandle& out, std::wstring& err) {
    std::wstring host = Lower(hostIn);
    std::lock_guard<std::mutex> lk(g_ca.m);
    if (!g_ca.ok) { err = L"CA no disponible: " + g_ca.err; return false; }
    auto it = g_ca.cache.find(host);
    if (it != g_ca.cache.end()) { out = it->second.cred; return true; }
    std::wstring cn = host;
    if (cn.size() > 60) cn = cn.substr(0, 60);
    for (auto& ch : cn) if (ch == L',' || ch == L'"' || ch == L'+' || ch == L'=' || ch == L'<' || ch == L'>' || ch == L';') ch = L'_';
    std::vector<BYTE> issuer(g_ca.caCert->pCertInfo->Subject.pbData, g_ca.caCert->pCertInfo->Subject.pbData + g_ca.caCert->pCertInfo->Subject.cbData);
    std::vector<BYTE> der = CaMakeCert(L"CN=" + cn + L", O=Repetidor (tio.sistemas)", issuer, (PCERT_PUBLIC_KEY_INFO)g_ca.leafPub.data(), g_ca.caKey, false, host, 390, g_ca.caSki);
    if (der.empty()) { err = L"No se pudo firmar el certificado de " + host; return false; }
    PCCERT_CONTEXT cc = CertCreateCertificateContext(X509_ASN_ENCODING, der.data(), (DWORD)der.size());
    if (!cc) { err = L"Certificado inválido"; return false; }
    CRYPT_KEY_PROV_INFO kpi = {};
    kpi.pwszContainerName = (LPWSTR)kLeafKeyName;
    kpi.pwszProvName = (LPWSTR)MS_KEY_STORAGE_PROVIDER;
    kpi.dwProvType = 0;
    kpi.dwKeySpec = AT_KEYEXCHANGE;
    CertSetCertificateContextProperty(cc, CERT_KEY_PROV_INFO_PROP_ID, 0, &kpi);
    SCHANNEL_CRED sc = {};
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.cCreds = 1;
    sc.paCred = &cc;
    sc.dwFlags = SCH_CRED_NO_SYSTEM_MAPPER;
    CredHandle cred;
    TimeStamp ts;
    SECURITY_STATUS st = AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_INBOUND, nullptr, &sc, nullptr, nullptr, &cred, &ts);
    if (st != SEC_E_OK) { CertFreeCertificateContext(cc); err = Fmt(L"SChannel rechazó el certificado (0x%08X)", (unsigned)st); return false; }
    g_ca.cache[host] = { cc, cred };
    out = cred;
    return true;
}

// ¿Está la CA en "Entidades de certificación raíz de confianza" del usuario?
static bool CaInstalled() {
    std::lock_guard<std::mutex> lk(g_ca.m);
    if (!g_ca.caCert) return false;
    HCERTSTORE st = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG, L"Root");
    if (!st) return false;
    BYTE hash[20];
    DWORD cb = sizeof(hash);
    CertGetCertificateContextProperty(g_ca.caCert, CERT_SHA1_HASH_PROP_ID, hash, &cb);
    CRYPT_HASH_BLOB hb = { cb, hash };
    PCCERT_CONTEXT f = CertFindCertificateInStore(st, X509_ASN_ENCODING, 0, CERT_FIND_SHA1_HASH, &hb, nullptr);
    bool r = f != nullptr;
    if (f) CertFreeCertificateContext(f);
    CertCloseStore(st, 0);
    return r;
}
// Instala / quita la CA (Windows muestra su propio aviso para que el usuario confirme)
static bool CaInstall(bool install, std::wstring& err) {
    std::lock_guard<std::mutex> lk(g_ca.m);
    if (!g_ca.caCert) { err = L"No hay CA"; return false; }
    HCERTSTORE st = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER, L"Root");
    if (!st) { err = L"No se pudo abrir el almacén Root"; return false; }
    bool ok;
    if (install) ok = CertAddCertificateContextToStore(st, g_ca.caCert, CERT_STORE_ADD_REPLACE_EXISTING, nullptr) != FALSE;
    else {
        ok = true;
        // Todas las CA del Repetidor (también las de regeneraciones anteriores)
        PCCERT_CONTEXT c = nullptr;
        std::vector<PCCERT_CONTEXT> del;
        while ((c = CertFindCertificateInStore(st, X509_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, L"Repetidor CA (tio.sistemas)", c)) != nullptr)
            del.push_back(CertDuplicateCertificateContext(c));
        for (auto d : del) if (!CertDeleteCertificateFromStore(d)) ok = false;
    }
    if (!ok) err = GetLastError() == ERROR_CANCELLED ? L"Cancelado por el usuario" : Fmt(L"Error %u", GetLastError());
    CertCloseStore(st, 0);
    return ok;
}
