// LocalBox for Switch — HTTPS/WSS for the games on a PC. The PC already trusts the LocalBox CA
// (Windows ROOT or the Steam launch line), so the Switch signs its own certificate for its IP
// with that CA (copied once to the SD card) and serves TLS with mbedtls in non-blocking mode.
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace lbx {

// Issues (or reuses) a server certificate for `host` signed by the CA. Files in `dir`:
// server.pem / server-key.pem. Reused while it covers `host` and is valid for 30+ more days.
bool ensureServerCertificate(const std::string& caCertFile, const std::string& caKeyFile, const std::string& dir,
                             const std::string& host, std::string& certFile, std::string& keyFile, std::string& error);

// Makes the console's own LocalBox CA (RSA-2048, 10 years) when neither file exists — for Jackbox
// games on the Switch itself. A CA copied from the PC is kept as is.
bool ensureCertificateAuthority(const std::string& certFile, const std::string& keyFile, std::string& error);

class TlsServer;

// One TLS connection over a non-blocking socket.
class TlsSession {
public:
    ~TlsSession();
    // 1 = handshake finished, 0 = needs more I/O, -1 = failed.
    int handshake();
    // >0 bytes, 0 = would block, -1 = closed or failed.
    long read(char* buffer, size_t size);
    // >0 bytes accepted, 0 = would block, -1 = failed.
    long write(const char* data, size_t size);
    bool wantsWrite() const { return wantWrite_; }
    bool established() const { return done_; }
    // Bytes already decrypted and waiting inside the TLS layer.
    size_t buffered() const;
    std::string lastError;

private:
    friend class TlsServer;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool done_ = false;
    bool wantWrite_ = false;
};

class TlsServer {
public:
    TlsServer();
    ~TlsServer();
    bool load(const std::string& certFile, const std::string& keyFile, std::string& error);
    std::unique_ptr<TlsSession> accept(int fd);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace lbx
