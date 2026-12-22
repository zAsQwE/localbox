#include "tls.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/socket.h>
#include <sys/stat.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace lbx {

namespace {

// Names the home LocalBox certificate also covers (games with DNS redirected to LocalBox).
const char* kJackboxNames[] = {
    "localhost", "ecast.jackboxgames.com", "ecast-prod-use2.jackboxgames.com", "api.jackbox.tv", "jackbox.tv", "www.jackbox.tv",
    "bundles.jackbox.tv", "cdn.jackboxgames.com", "jackbox.fun", "www.jackbox.fun", "jb-ecast.klucva.ru", "server.rujackbox.loamfy.com",
    // Jackbox games on this Switch reach the server under their own names (Atmosphère hosts → 127.0.0.1).
    "blobcast.jackboxgames.com", "blobcast-test.jackboxgames.com",
};
// Bumped when the names above change, so existing certificates are made again.
const char* kNamesVersion = "names2";

std::string describe(int code) {
    char text[200] = {0};
    mbedtls_strerror(code, text, sizeof(text));
    return std::string(text) + " (-0x" + [&] { char h[16]; std::snprintf(h, sizeof(h), "%04x", -code); return std::string(h); }() + ")";
}

struct Random {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    bool ok = false;
    Random() {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        const char* label = "localbox-switch";
        ok = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, reinterpret_cast<const unsigned char*>(label), std::strlen(label)) == 0;
    }
    ~Random() { mbedtls_ctr_drbg_free(&drbg); mbedtls_entropy_free(&entropy); }
};

bool readFile(const std::string& file, std::string& out) {
    FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buffer[8192];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0) out.append(buffer, n);
    std::fclose(f);
    return true;
}

bool writeFile(const std::string& file, const std::string& data) {
    std::string temporary = file + ".tmp";
    FILE* f = std::fopen(temporary.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok) { std::remove(temporary.c_str()); return false; }
    std::remove(file.c_str());
    return std::rename(temporary.c_str(), file.c_str()) == 0;
}

std::string hex(const unsigned char* bytes, size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; i++) { out += digits[bytes[i] >> 4]; out += digits[bytes[i] & 15]; }
    return out;
}

// DER: tag + length + value.
std::string der(unsigned char tag, const std::string& value) {
    std::string out(1, char(tag));
    size_t n = value.size();
    if (n < 0x80) out += char(n);
    else if (n < 0x100) { out += char(0x81); out += char(n); }
    else { out += char(0x82); out += char(n >> 8); out += char(n & 0xff); }
    return out + value;
}

std::string timeText(time_t when) {
    std::tm parts{};
    gmtime_r(&when, &parts);
    char text[16];
    std::strftime(text, sizeof(text), "%Y%m%d%H%M%S", &parts);
    return text;
}

std::string hostOnly(const std::string& host) {
    if (!host.empty() && host[0] == '[') return host.substr(1, host.find(']') - 1);
    size_t colon = host.find(':');
    return colon != std::string::npos && host.find(':', colon + 1) == std::string::npos ? host.substr(0, colon) : host;
}

}  // namespace

bool ensureServerCertificate(const std::string& caCertFile, const std::string& caKeyFile, const std::string& dir,
                             const std::string& hostWithPort, std::string& certFile, std::string& keyFile, std::string& error) {
    const std::string host = hostOnly(hostWithPort);
    certFile = dir + "/server.pem";
    keyFile = dir + "/server-key.pem";
    std::string caPem;
    if (!readFile(caCertFile, caPem)) { error = "нет сертификата CA: " + caCertFile; return false; }
    unsigned char caHash[32];
    mbedtls_sha256_ret(reinterpret_cast<const unsigned char*>(caPem.data()), caPem.size(), caHash, 0);
    // What the current certificate was made for: host, CA and expiry. Reuse it if nothing changed.
    std::string stamp = std::string(kNamesVersion) + "|" + host + "|" + hex(caHash, 32);
    std::string meta, existing;
    time_t now = std::time(nullptr);
    if (readFile(dir + "/server.meta", meta) && readFile(certFile, existing)) {
        size_t bar = meta.rfind('|');
        long long expires = bar == std::string::npos ? 0 : std::atoll(meta.c_str() + bar + 1);
        if (meta.compare(0, bar, stamp) == 0 && expires - 30LL * 86400 > static_cast<long long>(now)) return true;
    }

    Random random;
    if (!random.ok) { error = "нет источника случайных чисел"; return false; }
    mbedtls_x509_crt ca;
    mbedtls_pk_context caKey, key;
    mbedtls_x509write_cert crt;
    mbedtls_mpi serial;
    mbedtls_x509_crt_init(&ca);
    mbedtls_pk_init(&caKey);
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);
    mbedtls_mpi_init(&serial);
    auto finish = [&](bool ok) {
        mbedtls_mpi_free(&serial);
        mbedtls_x509write_crt_free(&crt);
        mbedtls_pk_free(&key);
        mbedtls_pk_free(&caKey);
        mbedtls_x509_crt_free(&ca);
        return ok;
    };
    int r;
    if ((r = mbedtls_x509_crt_parse(&ca, reinterpret_cast<const unsigned char*>(caPem.c_str()), caPem.size() + 1)) != 0) {
        error = "сертификат CA не читается: " + describe(r);
        return finish(false);
    }
    if ((r = mbedtls_pk_parse_keyfile(&caKey, caKeyFile.c_str(), nullptr)) != 0) { error = "ключ CA не читается: " + describe(r); return finish(false); }
    if (mbedtls_pk_check_pair(&ca.pk, &caKey) != 0) { error = "ключ CA не подходит к сертификату CA"; return finish(false); }
    // A fresh RSA-2048 key, like the home LocalBox certificate (every game's TLS stack accepts it).
    if ((r = mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA))) != 0 ||
        (r = mbedtls_rsa_gen_key(mbedtls_pk_rsa(key), mbedtls_ctr_drbg_random, &random.drbg, 2048, 65537)) != 0) {
        error = "не удалось создать ключ: " + describe(r);
        return finish(false);
    }
    char issuer[512] = {0};
    if (mbedtls_x509_dn_gets(issuer, sizeof(issuer), &ca.subject) < 0) { error = "имя CA не читается"; return finish(false); }
    unsigned char serialBytes[16];
    mbedtls_ctr_drbg_random(&random.drbg, serialBytes, sizeof(serialBytes));
    serialBytes[0] &= 0x7f;   // positive
    mbedtls_mpi_read_binary(&serial, serialBytes, sizeof(serialBytes));

    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &key);
    mbedtls_x509write_crt_set_issuer_key(&crt, &caKey);
    std::string subject = "O=LocalBox,CN=" + host;
    time_t expires = now + 730LL * 86400;
    if ((r = mbedtls_x509write_crt_set_subject_name(&crt, subject.c_str())) != 0 ||
        (r = mbedtls_x509write_crt_set_issuer_name(&crt, issuer)) != 0 ||
        (r = mbedtls_x509write_crt_set_serial(&crt, &serial)) != 0 ||
        (r = mbedtls_x509write_crt_set_validity(&crt, timeText(now - 86400).c_str(), timeText(expires).c_str())) != 0 ||
        (r = mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1)) != 0 ||
        (r = mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE | MBEDTLS_X509_KU_KEY_ENCIPHERMENT)) != 0 ||
        (r = mbedtls_x509write_crt_set_subject_key_identifier(&crt)) != 0 ||
        (r = mbedtls_x509write_crt_set_authority_key_identifier(&crt)) != 0) {
        error = "не удалось заполнить сертификат: " + describe(r);
        return finish(false);
    }
    // subjectAltName: this IP (or name), 127.0.0.1 and the Jackbox names.
    std::string names;
    in_addr ip{};
    if (::inet_pton(AF_INET, host.c_str(), &ip) == 1) names += der(0x87, std::string(reinterpret_cast<const char*>(&ip), 4));
    else if (!host.empty()) names += der(0x82, host);
    ::inet_pton(AF_INET, "127.0.0.1", &ip);
    names += der(0x87, std::string(reinterpret_cast<const char*>(&ip), 4));
    for (const char* name : kJackboxNames) if (host != name) names += der(0x82, name);
    std::string san = der(0x30, names);
    std::string serverAuth = der(0x30, der(0x06, std::string("\x2b\x06\x01\x05\x05\x07\x03\x01", 8)));
    if ((r = mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_SUBJECT_ALT_NAME, MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0,
                                                 reinterpret_cast<const unsigned char*>(san.data()), san.size())) != 0 ||
        (r = mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_EXTENDED_KEY_USAGE, MBEDTLS_OID_SIZE(MBEDTLS_OID_EXTENDED_KEY_USAGE), 0,
                                                 reinterpret_cast<const unsigned char*>(serverAuth.data()), serverAuth.size())) != 0) {
        error = "не удалось записать имена сертификата: " + describe(r);
        return finish(false);
    }
    std::vector<unsigned char> pem(16384);
    if ((r = mbedtls_x509write_crt_pem(&crt, pem.data(), pem.size(), mbedtls_ctr_drbg_random, &random.drbg)) != 0) {
        error = "не удалось подписать сертификат: " + describe(r);
        return finish(false);
    }
    std::string chain = reinterpret_cast<const char*>(pem.data());
    chain += caPem;   // the chain up to the CA the games trust
    std::vector<unsigned char> keyPem(16384);
    if ((r = mbedtls_pk_write_key_pem(&key, keyPem.data(), keyPem.size())) != 0) { error = "не удалось записать ключ: " + describe(r); return finish(false); }
    ::mkdir(dir.c_str(), 0700);
    if (!writeFile(keyFile, reinterpret_cast<const char*>(keyPem.data())) || !writeFile(certFile, chain) ||
        !writeFile(dir + "/server.meta", stamp + "|" + std::to_string(static_cast<long long>(expires)))) {
        error = "не удалось сохранить сертификат в " + dir;
        return finish(false);
    }
    return finish(true);
}

bool ensureCertificateAuthority(const std::string& certFile, const std::string& keyFile, std::string& error) {
    struct stat info{};
    bool haveCert = ::stat(certFile.c_str(), &info) == 0, haveKey = ::stat(keyFile.c_str(), &info) == 0;
    if (haveCert && haveKey) return true;
    if (haveCert != haveKey) { error = "есть только один из файлов CA (" + (haveCert ? keyFile : certFile) + " отсутствует)"; return false; }
    Random random;
    if (!random.ok) { error = "нет источника случайных чисел"; return false; }
    mbedtls_pk_context key;
    mbedtls_x509write_cert crt;
    mbedtls_mpi serial;
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);
    mbedtls_mpi_init(&serial);
    auto finish = [&](bool ok) { mbedtls_mpi_free(&serial); mbedtls_x509write_crt_free(&crt); mbedtls_pk_free(&key); return ok; };
    int r;
    if ((r = mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA))) != 0 ||
        (r = mbedtls_rsa_gen_key(mbedtls_pk_rsa(key), mbedtls_ctr_drbg_random, &random.drbg, 2048, 65537)) != 0) {
        error = "не удалось создать ключ CA: " + describe(r);
        return finish(false);
    }
    unsigned char serialBytes[16];
    mbedtls_ctr_drbg_random(&random.drbg, serialBytes, sizeof(serialBytes));
    serialBytes[0] &= 0x7f;
    mbedtls_mpi_read_binary(&serial, serialBytes, sizeof(serialBytes));
    time_t now = std::time(nullptr);
    const char* name = "O=LocalBox,CN=LocalBox Switch CA";
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &key);
    mbedtls_x509write_crt_set_issuer_key(&crt, &key);
    if ((r = mbedtls_x509write_crt_set_subject_name(&crt, name)) != 0 || (r = mbedtls_x509write_crt_set_issuer_name(&crt, name)) != 0 ||
        (r = mbedtls_x509write_crt_set_serial(&crt, &serial)) != 0 ||
        (r = mbedtls_x509write_crt_set_validity(&crt, timeText(now - 86400).c_str(), timeText(now + 3650LL * 86400).c_str())) != 0 ||
        (r = mbedtls_x509write_crt_set_basic_constraints(&crt, 1, 0)) != 0 ||
        (r = mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_KEY_CERT_SIGN | MBEDTLS_X509_KU_CRL_SIGN)) != 0 ||
        (r = mbedtls_x509write_crt_set_subject_key_identifier(&crt)) != 0 ||
        (r = mbedtls_x509write_crt_set_authority_key_identifier(&crt)) != 0) {
        error = "не удалось заполнить сертификат CA: " + describe(r);
        return finish(false);
    }
    std::vector<unsigned char> pem(8192), keyPem(16384);
    if ((r = mbedtls_x509write_crt_pem(&crt, pem.data(), pem.size(), mbedtls_ctr_drbg_random, &random.drbg)) != 0 ||
        (r = mbedtls_pk_write_key_pem(&key, keyPem.data(), keyPem.size())) != 0) {
        error = "не удалось записать CA: " + describe(r);
        return finish(false);
    }
    // The key first: a certificate without its key would block making a new pair.
    if (!writeFile(keyFile, reinterpret_cast<const char*>(keyPem.data())) || !writeFile(certFile, reinterpret_cast<const char*>(pem.data()))) {
        std::remove(keyFile.c_str());
        error = "не удалось сохранить CA в " + certFile;
        return finish(false);
    }
    return finish(true);
}

// ---------------- sessions ----------------

struct TlsServer::Impl {
    Random random;
    mbedtls_ssl_config config;
    mbedtls_x509_crt chain;
    mbedtls_pk_context key;
    bool ready = false;
    Impl() { mbedtls_ssl_config_init(&config); mbedtls_x509_crt_init(&chain); mbedtls_pk_init(&key); }
    ~Impl() { mbedtls_ssl_config_free(&config); mbedtls_x509_crt_free(&chain); mbedtls_pk_free(&key); }
};

struct TlsSession::Impl {
    mbedtls_ssl_context ssl;
    int fd = -1;
    Impl() { mbedtls_ssl_init(&ssl); }
    ~Impl() { mbedtls_ssl_free(&ssl); }
};

namespace {

int sendTo(void* context, const unsigned char* data, size_t size) {
    int fd = *static_cast<int*>(context);
    long n = ::send(fd, data, size, MSG_NOSIGNAL);
    if (n >= 0) return int(n);
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_NET_SEND_FAILED;
}

int receiveFrom(void* context, unsigned char* buffer, size_t size) {
    int fd = *static_cast<int*>(context);
    long n = ::recv(fd, buffer, size, 0);
    if (n >= 0) return int(n);   // 0: the peer closed
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

}  // namespace

TlsServer::TlsServer() : impl_(new Impl) {}
TlsServer::~TlsServer() = default;

bool TlsServer::load(const std::string& certFile, const std::string& keyFile, std::string& error) {
    int r;
    if (!impl_->random.ok) { error = "нет источника случайных чисел"; return false; }
    if ((r = mbedtls_x509_crt_parse_file(&impl_->chain, certFile.c_str())) != 0) { error = "сертификат не читается: " + describe(r); return false; }
    if ((r = mbedtls_pk_parse_keyfile(&impl_->key, keyFile.c_str(), nullptr)) != 0) { error = "ключ не читается: " + describe(r); return false; }
    if ((r = mbedtls_ssl_config_defaults(&impl_->config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) != 0 ||
        (r = mbedtls_ssl_conf_own_cert(&impl_->config, &impl_->chain, &impl_->key)) != 0) {
        error = "TLS: " + describe(r);
        return false;
    }
    mbedtls_ssl_conf_rng(&impl_->config, mbedtls_ctr_drbg_random, &impl_->random.drbg);
    mbedtls_ssl_conf_min_version(&impl_->config, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);   // TLS 1.2
    impl_->ready = true;
    return true;
}

std::unique_ptr<TlsSession> TlsServer::accept(int fd) {
    if (!impl_->ready) return nullptr;
    auto session = std::unique_ptr<TlsSession>(new TlsSession);
    session->impl_.reset(new TlsSession::Impl);
    session->impl_->fd = fd;
    if (mbedtls_ssl_setup(&session->impl_->ssl, &impl_->config) != 0) return nullptr;
    mbedtls_ssl_set_bio(&session->impl_->ssl, &session->impl_->fd, sendTo, receiveFrom, nullptr);
    return session;
}

TlsSession::~TlsSession() = default;

int TlsSession::handshake() {
    if (done_) return 1;
    int r = mbedtls_ssl_handshake(&impl_->ssl);
    if (r == 0) { done_ = true; wantWrite_ = false; return 1; }
    if (r == MBEDTLS_ERR_SSL_WANT_READ) { wantWrite_ = false; return 0; }
    if (r == MBEDTLS_ERR_SSL_WANT_WRITE) { wantWrite_ = true; return 0; }
    lastError = describe(r);
    return -1;
}

long TlsSession::read(char* buffer, size_t size) {
    int r = mbedtls_ssl_read(&impl_->ssl, reinterpret_cast<unsigned char*>(buffer), size);
    if (r > 0) { wantWrite_ = false; return r; }
    if (r == MBEDTLS_ERR_SSL_WANT_READ) { wantWrite_ = false; return 0; }
    if (r == MBEDTLS_ERR_SSL_WANT_WRITE) { wantWrite_ = true; return 0; }
    if (r != 0 && r != MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) lastError = describe(r);
    return -1;
}

long TlsSession::write(const char* data, size_t size) {
    int r = mbedtls_ssl_write(&impl_->ssl, reinterpret_cast<const unsigned char*>(data), size);
    if (r > 0) { wantWrite_ = false; return r; }
    if (r == MBEDTLS_ERR_SSL_WANT_WRITE) { wantWrite_ = true; return 0; }
    if (r == MBEDTLS_ERR_SSL_WANT_READ) { wantWrite_ = false; return 0; }
    lastError = describe(r);
    return -1;
}

size_t TlsSession::buffered() const { return mbedtls_ssl_get_bytes_avail(&impl_->ssl); }

}  // namespace lbx
