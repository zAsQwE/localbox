// LocalBox for Switch — the server: one event loop (poll) over all sockets, HTTP routes,
// WebSocket connections and the engine. Engine state is touched only from the loop thread
// (and from status(), under Engine::mu).
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "engine.hpp"
#include "static_client.hpp"
#include "tls.hpp"

namespace lbx {

struct ServerOptions {
    std::vector<int> httpPorts = {80, 38202};
    // HTTPS/WSS for games on a PC: needs the LocalBox CA (certificate + key) copied from the PC.
    std::vector<int> tlsPorts = {443, 38203};
    std::string caCert, caKey;   // localbox-ca.pem, localbox-ca-key.pem
    std::string certDir;         // where this device's own certificate is kept
    std::string serverUrl;       // address games and phones use; "" = this device's LAN address
    std::string clientDir;       // selected web client (client or client-ru)
    std::vector<std::string> clientFallbacks;   // other clients for missing files ("" = next to clientDir)
    std::string storageDir = "storage";
    std::string gamesJson;       // contents of games.json (appId <-> appTag, player limits)
    // Size limits; a background module with a few megabytes of memory sets smaller ones.
    size_t maxBody = 12 * 1024 * 1024;      // HTTP request body (gallery uploads of old games)
    size_t maxMessage = 16 * 1024 * 1024;   // one WebSocket message
    size_t maxQueued = 32 * 1024 * 1024;    // unsent data per client before it is dropped
    size_t maxConnections = 256;            // open connections; more are refused at once
    int httpIdleSeconds = 60;               // plain HTTP keep-alive kept this long without requests
    Logger log = [](const std::string&) {};
};

struct Connection;

class Server {
public:
    ~Server();
    // Binds what it can; false only if no port at all could be opened.
    bool start(const ServerOptions& options, std::string& error);
    void stop();
    bool running() const { return running_; }
    bool secure() const { return !tlsPorts_.empty(); }
    const std::vector<int>& ports() const { return boundPorts_; }
    std::string serverUrl() const { return engine_.serverUrl; }
    json status();

private:
    void loop();
    void accept(int listener);
    void readFrom(const std::shared_ptr<Connection>& c);
    void process(const std::shared_ptr<Connection>& c);
    void handleRequest(const std::shared_ptr<Connection>& c, Request& request);
    void upgrade(const std::shared_ptr<Connection>& c, const Request& request);
    void handleFrames(const std::shared_ptr<Connection>& c);
    void flush(const std::shared_ptr<Connection>& c);
    void drop(const std::shared_ptr<Connection>& c);
    void tlsFailed(const std::shared_ptr<Connection>& c);
    void connectionFailed(const std::shared_ptr<Connection>& c, const char* reason);
    void startTls();
    Response route(const Request& request);
    Response generateSpeech(const Request& request);

    ServerOptions options_;
    Engine engine_;
    ClientFiles client_;
    std::vector<int> listeners_;
    std::vector<int> boundPorts_;
    std::vector<int> tlsListeners_, tlsPorts_;
    std::unique_ptr<TlsServer> tls_;
    std::map<std::string, Clock::time_point> tlsErrors_;
    std::map<int, std::shared_ptr<Connection>> connections_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

}  // namespace lbx
