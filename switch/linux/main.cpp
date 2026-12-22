// LocalBox for Switch — the same server core built for Linux, to test it on a PC.
//   localbox-switch-test --port 9999 --client ~/localbox/client-ru --url 192.168.1.108:9999
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

#include "../core/server.hpp"

static volatile std::sig_atomic_t stopRequested = 0;

int main(int argc, char** argv) {
    lbx::ServerOptions options;
    options.httpPorts.clear();
    options.tlsPorts.clear();
    std::string gamesFile;
    bool makeCa = false;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--port") options.httpPorts.push_back(std::atoi(next().c_str()));
        else if (arg == "--tls-port") options.tlsPorts.push_back(std::atoi(next().c_str()));
        else if (arg == "--ca-cert") options.caCert = next();
        else if (arg == "--ca-key") options.caKey = next();
        else if (arg == "--cert-dir") options.certDir = next();
        else if (arg == "--client") options.clientDir = next();
        else if (arg == "--storage") options.storageDir = next();
        else if (arg == "--url") options.serverUrl = next();
        else if (arg == "--games") gamesFile = next();
        else if (arg == "--make-ca") makeCa = true;
        else { std::fprintf(stderr, "usage: %s [--port N]... [--tls-port N]... [--ca-cert PEM --ca-key PEM [--cert-dir DIR]] [--client DIR] [--storage DIR] [--url HOST[:PORT]] [--games games.json] [--make-ca]\n", argv[0]); return 2; }
    }
    if (options.httpPorts.empty()) options.httpPorts.push_back(9999);
    if (!gamesFile.empty()) {
        std::ifstream in(gamesFile);
        std::stringstream text;
        text << in.rdbuf();
        options.gamesJson = text.str();
    }
    options.log = [](const std::string& line) { std::cout << line << std::endl; };
    std::signal(SIGINT, [](int) { stopRequested = 1; });
    std::signal(SIGTERM, [](int) { stopRequested = 1; });
    std::signal(SIGPIPE, SIG_IGN);
    lbx::Server server;
    std::string error;
    // As the Switch module does: no CA copied from a PC -> the device makes its own.
    if (makeCa && !lbx::ensureCertificateAuthority(options.caCert, options.caKey, error)) { std::cerr << "CA: " << error << std::endl; return 1; }
    if (!server.start(options, error)) { std::cerr << "Не удалось запустить: " << error << std::endl; return 1; }
    while (!stopRequested) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    server.stop();
    return 0;
}
