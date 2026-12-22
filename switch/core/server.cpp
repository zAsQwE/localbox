#include "server.hpp"

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <new>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "net.hpp"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace lbx {

namespace {


std::string dumpJson(const json& value) { return value.dump(-1, ' ', false, json::error_handler_t::replace); }

std::string origin(const Request& request, const std::string& fallback) {
    std::string host = request.host().empty() ? fallback : request.host();
    return std::string(request.secure ? "https://" : "http://") + host;
}

// Code from /api/v2/(rooms|audience)/CODE/play, or "".
std::string playCode(const std::string& path) {
    for (const char* prefix : {"/api/v2/rooms/", "/api/v2/audience/"}) {
        std::string p = prefix;
        if (path.compare(0, p.size(), p) == 0 && path.size() > p.size() + 5 && path.compare(path.size() - 5, 5, "/play") == 0) {
            std::string code = path.substr(p.size(), path.size() - p.size() - 5);
            if (!code.empty() && code.size() <= 32 && code.find('/') == std::string::npos) return code;
        }
    }
    return "";
}

const char* kNoClientPage =
    "<!doctype html><html lang=\"ru\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\">"
    "<title>LocalBox</title><style>body{background:#090b0f;color:#f0f2f6;font:18px system-ui;max-width:640px;margin:60px auto;padding:24px}"
    "p{color:#929bab}</style><h1>LocalBox</h1><p>Сервер работает, но веб-клиент ещё не скачан. Скачайте его в программе LocalBox "
    "(пункт «Скачать веб-клиент»), затем обновите эту страницу.</p></html>";

}  // namespace

struct Connection {
    int fd = -1;
    std::string peer;
    bool secure = false;
    std::string in, out;
    size_t sent = 0;                 // bytes of `out` already written
    FILE* file = nullptr;            // response body still being streamed
    long long fileLeft = 0;
    bool websocket = false, closing = false, dead = false;
    ClientPtr client;
    std::unique_ptr<TlsSession> tls;
    std::string message;             // WebSocket message being assembled from fragments
    bool fragmented = false;
    Clock::time_point active = Clock::now();
    size_t pending() const { return out.size() - sent; }
};

Server::~Server() { stop(); }

bool Server::start(const ServerOptions& options, std::string& error) {
    if (running_) return true;
    options_ = options;
    engine_.log = options.log;
    engine_.serverUrl = options.serverUrl.empty() ? localAddress() : options.serverUrl;
    if (engine_.serverUrl.empty()) engine_.serverUrl = "localhost";
    engine_.storageDir = options.storageDir;
    if (!options.gamesJson.empty()) engine_.loadGames(options.gamesJson);
    client_.setDirectory(options.clientDir);
    if (!options.clientFallbacks.empty()) client_.setFallbacks(options.clientFallbacks);
    ::mkdir(options.storageDir.c_str(), 0755);
    client_.setCacheDirectory(options.storageDir + "/client-cache");
    listeners_.clear();
    boundPorts_.clear();
    std::string failures;
    for (int port : options.httpPorts) {
        std::string why;
        int fd = listenOn(port, why);
        if (fd >= 0) {
            listeners_.push_back(fd);
            boundPorts_.push_back(port);
            options_.log("LocalBox: порт " + std::to_string(port));
        } else {
            failures += "порт " + std::to_string(port) + ": " + why + "; ";
        }
    }
    if (listeners_.empty()) {
        error = failures.empty() ? "нет портов" : failures;
        return false;
    }
    if (!failures.empty()) options_.log("Пропущено: " + failures);
    startTls();
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    options_.log("Адрес сервера: " + engine_.serverUrl + (client_.installed() ? " · клиент: " + client_.directory() : " · веб-клиент не скачан"));
    return true;
}

// HTTPS for games on a PC, with a certificate for this device's address signed by the LocalBox CA.
void Server::startTls() {
    tlsListeners_.clear();
    tlsPorts_.clear();
    tls_.reset();
    if (options_.tlsPorts.empty()) return;
    struct stat info{};
    if (options_.caCert.empty() || ::stat(options_.caCert.c_str(), &info) != 0 || ::stat(options_.caKey.c_str(), &info) != 0) {
        options_.log("HTTPS выключен: нет сертификата CA LocalBox. Для игр на ПК скопируйте localbox-ca.pem и localbox-ca-key.pem "
                     "из папки certs LocalBox на компьютере.");
        return;
    }
    std::string cert, key, error;
    std::string dir = options_.certDir.empty() ? options_.storageDir + "/certs" : options_.certDir;
    if (!ensureServerCertificate(options_.caCert, options_.caKey, dir, engine_.serverUrl, cert, key, error)) {
        options_.log("HTTPS выключен: " + error);
        return;
    }
    tls_.reset(new TlsServer);
    if (!tls_->load(cert, key, error)) { options_.log("HTTPS выключен: " + error); tls_.reset(); return; }
    for (int port : options_.tlsPorts) {
        std::string why;
        int fd = listenOn(port, why);
        if (fd < 0) { options_.log("порт " + std::to_string(port) + " (HTTPS): " + why); continue; }
        listeners_.push_back(fd);
        tlsListeners_.push_back(fd);
        tlsPorts_.push_back(port);
        boundPorts_.push_back(port);
        options_.log("LocalBox: порт " + std::to_string(port) + " (HTTPS)");
    }
}

void Server::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
    options_.log("Сервер остановлен.");
}

json Server::status() {
    std::lock_guard<std::mutex> lock(engine_.mu);
    json s = engine_.status();
    s["running"] = running_.load();
    s["serverUrl"] = engine_.serverUrl;
    s["client"] = client_.installed();
    s["ports"] = boundPorts_;      // every port the server listens on
    s["tlsPorts"] = tlsPorts_;     // of them, HTTPS/WSS (games need 443)
    return s;
}

void Server::loop() {
#ifdef __SWITCH__
    // A background module shares the system core with Nintendo's own services: stay below them, so
    // the console stays responsive even if the server is busy.
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
#endif
    auto nextTick = Clock::now();
    auto windowStart = Clock::now();
    long iterations = 0;
    bool warned = false;
    std::vector<pollfd> fds;
    std::vector<std::shared_ptr<Connection>> order;
    while (running_) {
        auto iterationStart = Clock::now();
        fds.clear();
        order.clear();
        for (int fd : listeners_) fds.push_back({fd, POLLIN, 0});
        for (auto& [fd, c] : connections_) {
            short events = POLLIN;
            if (c->pending() || c->file || (c->tls && c->tls->wantsWrite())) events |= POLLOUT;
            fds.push_back({fd, events, 0});
            order.push_back(c);
        }
        int ready = ::poll(fds.data(), nfds_t(fds.size()), 50);
        // poll must never turn into a busy loop: an error or an instant empty return waits a little.
        if (ready < 0 || (ready == 0 && Clock::now() - iterationStart < std::chrono::milliseconds(5)))
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (ready > 0) {
            for (size_t i = 0; i < listeners_.size(); i++) if (fds[i].revents & POLLIN) accept(listeners_[i]);
            for (size_t i = 0; i < order.size(); i++) {
                auto& c = order[i];
                short revents = fds[listeners_.size() + i].revents;
                if (c->dead) continue;
                try {
                    if (revents & (POLLIN | POLLHUP | POLLERR)) readFrom(c);
                    if (!c->dead && (revents & POLLOUT)) flush(c);
                } catch (const std::bad_alloc&) { connectionFailed(c, "недостаточно памяти для запроса"); }
                  catch (const std::exception& error) { connectionFailed(c, error.what()); }
            }
        }
        if (Clock::now() >= nextTick) {
            engine_.tick();
            nextTick = Clock::now() + std::chrono::milliseconds(50);
            auto now = Clock::now();
            for (auto& [fd, c] : connections_)
                if (!c->websocket && !c->pending() && !c->file && now - c->active > std::chrono::seconds(options_.httpIdleSeconds)) c->dead = true;
        }
        // Messages from the engine land in other clients' buffers: send them now.
        std::vector<std::shared_ptr<Connection>> all;
        for (auto& [fd, c] : connections_) all.push_back(c);
        for (auto& c : all) {
            if (!c->dead && (c->pending() || c->file || c->closing)) {
                try { flush(c); }
                catch (const std::bad_alloc&) { connectionFailed(c, "недостаточно памяти для ответа"); }
                catch (const std::exception& error) { connectionFailed(c, error.what()); }
            }
            if (c->dead) drop(c);
        }
#ifdef __SWITCH__
        // At most ~500 passes a second on the console (2 ms each), whatever happens above.
        auto spent = Clock::now() - iterationStart;
        if (spent < std::chrono::milliseconds(2)) std::this_thread::sleep_for(std::chrono::milliseconds(2) - spent);
#endif
        // Report a loop that wakes far more often than the traffic explains.
        iterations++;
        if (Clock::now() - windowStart >= std::chrono::seconds(10)) {
            if (iterations > 3000 && !warned) {
                options_.log("Сервер просыпается слишком часто: " + std::to_string(iterations / 10) + " раз/с при " +
                             std::to_string(connections_.size()) + " соединениях");
                warned = true;
            }
            iterations = 0;
            windowStart = Clock::now();
        }
    }
    // Shutting down: tell everyone the rooms are closed, send what fits, close all sockets.
    engine_.closeAll();
    std::vector<std::shared_ptr<Connection>> all;
    for (auto& [fd, c] : connections_) all.push_back(c);
    for (auto& c : all) {
        try { flush(c); } catch (const std::exception&) { /* shutdown must still close this socket */ }
        c->dead = true;
        drop(c);
    }
    for (int fd : listeners_) closeSocket(fd);
    listeners_.clear();
}

void Server::accept(int listener) {
    for (;;) {
        sockaddr_in from{};
        socklen_t length = sizeof(from);
        int fd = ::accept(listener, reinterpret_cast<sockaddr*>(&from), &length);
        if (fd < 0) return;
        if (connections_.size() >= options_.maxConnections || !setNonBlocking(fd)) { closeSocket(fd); continue; }
        struct AcceptedSocket { int fd; ~AcceptedSocket() { if (fd >= 0) closeSocket(fd); } } accepted{fd};
        try {
        int yes = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        char text[INET_ADDRSTRLEN] = {0};
        ::inet_ntop(AF_INET, &from.sin_addr, text, sizeof(text));
        auto c = std::make_shared<Connection>();
        c->fd = fd;
        c->peer = text;
        if (std::find(tlsListeners_.begin(), tlsListeners_.end(), listener) != tlsListeners_.end()) {
            c->tls = tls_ ? tls_->accept(fd) : nullptr;
            if (!c->tls) continue;
            c->secure = true;
        }
        connections_[fd] = c;
        accepted.fd = -1;
        } catch (const std::bad_alloc&) {
            options_.log("[memory] нет памяти для нового соединения; сервер продолжает работу");
            return;
        }
    }
}

void Server::readFrom(const std::shared_ptr<Connection>& c) {
    char buffer[16384];
    bool peerClosed = false;
    if (c->tls && !c->tls->established()) {
        int step = c->tls->handshake();
        if (step < 0) return tlsFailed(c);
        if (step == 0) return;
        c->active = Clock::now();
    }
    for (;;) {
        long n;
        if (c->tls) {
            n = c->tls->read(buffer, sizeof(buffer));
            if (n == 0) break;                       // nothing more decrypted for now
            if (n < 0) { peerClosed = true; break; }
        } else {
            n = ::recv(c->fd, buffer, sizeof(buffer), 0);
            if (n == 0) { peerClosed = true; break; }   // the peer closed: answer what it sent, then close
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK) { c->dead = true; return; }
                break;
            }
        }
        c->in.append(buffer, size_t(n));
        c->active = Clock::now();
        if (c->in.size() > options_.maxBody + 65536) { c->dead = true; return; }
    }
    process(c);
    if (peerClosed) c->closing = true;
}

// A game or phone that does not trust the certificate gives up during the handshake.
void Server::connectionFailed(const std::shared_ptr<Connection>& c, const char* reason) {
    c->dead = true;
    std::string().swap(c->in);
    std::string().swap(c->out);
    std::string().swap(c->message);
    c->sent = 0;
    if (c->file) { std::fclose(c->file); c->file = nullptr; }
    options_.log("[request] " + c->peer + ": соединение закрыто: " + std::string(reason).substr(0, 160));
}

void Server::tlsFailed(const std::shared_ptr<Connection>& c) {
    c->dead = true;
    std::string why = c->tls ? c->tls->lastError : "";
    // The peer simply went away mid-handshake (games open spare connections): nothing to report.
    for (const char* quiet : {"(-0x004e)", "(-0x004c)", "(-0x0050)", "(-0x7280)"})
        if (why.find(quiet) != std::string::npos) return;
    auto now = Clock::now();
    auto& last = tlsErrors_[c->peer];
    if (now - last < std::chrono::seconds(10)) return;
    last = now;
    if (tlsErrors_.size() > 256) tlsErrors_.clear();
    bool alert = why.find("7780") != std::string::npos || why.find("FATAL_ALERT") != std::string::npos;
    options_.log("[tls] " + c->peer + ": " + why +
                 (alert ? " — клиент не доверяет сертификату: игре на ПК нужен CA LocalBox (строка запуска из лаунчера или «Обновить сертификат»)" : ""));
}

void Server::process(const std::shared_ptr<Connection>& c) {
    if (c->websocket) return handleFrames(c);
    // One request at a time: the next one waits until the previous file has been sent.
    while (!c->closing && !c->websocket && !c->file) {
        Request request;
        int got = parseRequest(c->in, request, options_.maxBody);
        if (got == 0) break;
        if (got < 0) {
            Response bad = Response::text(400, "Bad Request");
            c->out += responseHead(bad, long(bad.body.size()), false) + bad.body;
            c->closing = true;
            break;
        }
        request.peer = c->peer;
        request.secure = c->secure;
        handleRequest(c, request);
    }
    if (c->websocket && !c->in.empty()) handleFrames(c);
}

void Server::handleRequest(const std::shared_ptr<Connection>& c, Request& request) {
    if (lower(request.header("upgrade")) == "websocket") return upgrade(c, request);
    Response response = route(request);
    bool keepAlive = running_ && lower(request.header("connection")) != "close" && request.version == "HTTP/1.1";
    bool head = request.method == "HEAD";
    if (!response.file.empty()) {
        long long offset = 0, length = 0;
        if (prepareFile(request, response, offset, length)) {
            FILE* f = std::fopen(response.file.c_str(), "rb");
            if (f && std::fseek(f, long(offset), SEEK_SET) == 0) {
                c->out += responseHead(response, length, keepAlive);
                if (head || length == 0) std::fclose(f);
                else { c->file = f; c->fileLeft = length; }
                if (!keepAlive) c->closing = true;
                return;
            }
            if (f) std::fclose(f);
            response = Response::text(404, "404 page not found");
        }
    }
    c->out += responseHead(response, long(response.body.size()), keepAlive);
    if (!head) c->out += response.body;
    if (!keepAlive) c->closing = true;
}

void Server::upgrade(const std::shared_ptr<Connection>& c, const Request& request) {
    std::string code = playCode(request.path);
    std::string key = request.header("sec-websocket-key");
    if (code.empty() || key.empty()) {
        options_.log("[ws] апгрейд отклонён: " + request.path.substr(0, 120));
        Response response = Response::text(404, "not found");
        c->out += responseHead(response, long(response.body.size()), false) + response.body;
        c->closing = true;
        return;
    }
    std::string handshake = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                            websocketAccept(key) + "\r\n";
    if (request.header("sec-websocket-protocol").find("ecast-v0") != std::string::npos) handshake += "Sec-WebSocket-Protocol: ecast-v0\r\n";
    c->out += handshake + "\r\n";
    c->websocket = true;

    auto client = std::make_shared<Client>();
    client->origin = origin(request, engine_.serverUrl);
    std::weak_ptr<Connection> weak = c;
    // Called by the engine on this (loop) thread: queue a frame / close after what is queued.
    client->send = [weak, maxQueued = options_.maxQueued](const std::string& text) {
        auto conn = weak.lock();
        if (!conn || conn->dead || conn->closing) return;
        if (conn->pending() + text.size() > maxQueued) { conn->dead = true; return; }   // the phone stopped reading
        conn->out += websocketFrame(0x1, text);
    };
    client->close = [weak] {
        if (auto conn = weak.lock()) {
            if (!conn->closing && !conn->dead) conn->out += websocketFrame(0x8, std::string("\x03\xe8", 2));
            conn->closing = true;
        }
    };
    c->client = client;
    std::lock_guard<std::mutex> lock(engine_.mu);
    client->id = engine_.nextClientId();
    if (!engine_.ecastConnect(client, code, request.params)) client->close();
}

void Server::handleFrames(const std::shared_ptr<Connection>& c) {
    Frame frame;
    while (!c->closing) {
        int got = parseFrame(c->in, frame, options_.maxMessage);
        if (got == 0) return;
        if (got == -2) {
            c->out += websocketFrame(0x8, std::string("\x03\xf1", 2));   // 1009: message too big
            c->closing = true;
            return;
        }
        if (got < 0) { c->dead = true; return; }
        switch (frame.opcode) {
            case 0x8:   // close
                c->out += websocketFrame(0x8, frame.payload.substr(0, 2));
                c->closing = true;
                return;
            case 0x9: c->out += websocketFrame(0xA, frame.payload); continue;   // ping -> pong
            case 0xA: continue;
            case 0x1: case 0x2:
                if (c->fragmented) { c->dead = true; return; }
                c->message = std::move(frame.payload);
                c->fragmented = !frame.fin;
                break;
            case 0x0:
                if (!c->fragmented || c->message.size() + frame.payload.size() > options_.maxMessage) { c->dead = true; return; }
                c->message += frame.payload;
                c->fragmented = !frame.fin;
                break;
            default: c->dead = true; return;
        }
        if (c->fragmented) continue;
        std::lock_guard<std::mutex> lock(engine_.mu);
        engine_.ecastMessage(c->client, c->message);
        c->message.clear();
    }
}

void Server::flush(const std::shared_ptr<Connection>& c) {
    static std::array<char, 16384> chunk{};
    for (;;) {
        if (c->tls && !c->tls->established()) {
            int step = c->tls->handshake();
            if (step < 0) return tlsFailed(c);
            if (step == 0) return;
        }
        if (c->pending()) {
            if (c->tls) {
                long n = c->tls->write(c->out.data() + c->sent, c->pending());
                if (n == 0) return;
                if (n < 0) { c->dead = true; return; }
                c->sent += size_t(n);
                c->active = Clock::now();
                if (!c->pending()) { if (c->out.capacity() > 32768) std::string().swap(c->out); else c->out.clear(); c->sent = 0; }
                continue;
            }
            long n = ::send(c->fd, c->out.data() + c->sent, c->pending(), MSG_NOSIGNAL);
            if (n > 0) {
                c->sent += size_t(n);
                c->active = Clock::now();
                if (!c->pending()) { if (c->out.capacity() > 32768) std::string().swap(c->out); else c->out.clear(); c->sent = 0; }
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
            c->dead = true;
            return;
        }
        if (c->file) {
            size_t want = size_t(std::min<long long>(c->fileLeft, static_cast<long long>(chunk.size())));
            size_t got = std::fread(chunk.data(), 1, want, c->file);
            if (got == 0) { c->dead = true; return; }
            c->out.assign(chunk.data(), got);
            c->sent = 0;
            c->fileLeft -= static_cast<long long>(got);
            if (c->fileLeft <= 0) { std::fclose(c->file); c->file = nullptr; }
            continue;
        }
        break;
    }
    if (c->closing) { c->dead = true; return; }
    if (!c->websocket && !c->in.empty()) process(c);   // a pipelined request waited for the file
}

void Server::drop(const std::shared_ptr<Connection>& c) {
    if (connections_.erase(c->fd) == 0) return;
    if (c->client) {
        std::lock_guard<std::mutex> lock(engine_.mu);
        engine_.disconnect(c->client);
    }
    if (c->file) std::fclose(c->file);
    c->file = nullptr;
    closeSocket(c->fd);
}

Response Server::route(const Request& request) {
    const std::string& path = request.path;
    Response response;
    if (path.rfind("/api/", 0) == 0 || path.rfind("/tts", 0) == 0) options_.log(request.method + " " + path.substr(0, 120));

    if (request.method == "OPTIONS") {
        response = Response::text(200, "");
    } else if (path == "/api/v2/rooms" && request.method == "POST") {
        json body = json::parse(request.body, nullptr, false);
        json result;
        {
            std::lock_guard<std::mutex> lock(engine_.mu);
            result = engine_.createRoom(body.is_discarded() ? json::object() : body, request.host().empty() ? engine_.serverUrl : request.host());
        }
        int status = result["status"].get<int>();
        result.erase("status");
        response = Response::json(status, dumpJson(result));
    } else if (path.rfind("/api/v2/app-configs/", 0) == 0 && request.method == "GET") {
        response = Response::json(404, dumpJson({{"ok", false}, {"error", "no app config for " + path.substr(20)}}));
    } else if (!playCode(path).empty() && request.method == "GET") {
        response = Response::text(400, "Bad Request\n{\"ok\":false,\"error\":\"the client is not using the websocket protocol\"}");
    } else if (path.rfind("/api/v2/rooms/", 0) == 0 && request.method == "GET") {
        json info;
        {
            std::lock_guard<std::mutex> lock(engine_.mu);
            info = engine_.roomInfo(path.substr(14), request.host().empty() ? engine_.serverUrl : request.host());
        }
        response = info.is_null() ? Response::json(404, R"({"ok":false,"error":"no such room"})")
                                  : Response::json(200, dumpJson({{"ok", true}, {"body", info}}));
    } else if (path == "/api/v2/controller/state") {
        response = Response::text(200, "");
    } else if (path == "/tts/generate" && request.method == "POST") {
        response = generateSpeech(request);
    } else if (path.rfind("/tts/", 0) == 0 && request.method == "GET") {
        std::string name = path.substr(5);
        if (name.empty() || name.find('/') != std::string::npos || name[0] == '.') response = Response::text(404, "404 page not found");
        else { response.file = options_.storageDir + "/tts/" + name; response.set("Content-Type", contentType(name)); }
    } else if (path == "/localbox/status" && request.method == "GET") {
        response = Response::json(200, dumpJson(status()));
        response.set("Cache-Control", "no-store");
    } else if (client_.serve(request, response)) {
        if (response.status >= 500) options_.log("[client] " + request.path.substr(0, 100) + ": " + response.body.substr(0, 180));
    } else if (path == "/" && request.method == "GET") {
        response = Response::text(200, kNoClientPage, "text/html; charset=utf-8");
    } else {
        response = Response::text(404, "404 page not found");
    }
    // CORS: echo the page origin (games and phones come from different addresses at home).
    std::string requestOrigin = request.header("origin");
    if (!requestOrigin.empty()) response.set("Access-Control-Allow-Origin", requestOrigin);
    response.set("Access-Control-Allow-Credentials", "true");
    response.set("Access-Control-Allow-Methods", "GET,HEAD,POST,PUT,OPTIONS");
    response.set("Access-Control-Allow-Headers", "content-type,if-none-match,x-jbg-secret,x-internal-token");
    return response;
}

// Text-to-speech (Mad Verse City and others). Stage 1: silence of a fitting length, so games
// keep going; RHVoice comes next.
Response Server::generateSpeech(const Request& request) {
    json body = json::parse(request.body, nullptr, false);
    if (!body.is_object() || !body.contains("text") || !body["text"].is_string())
        return Response::json(400, R"({"success":false,"error":"missing required parameter: text"})");
    std::string text = body["text"].get<std::string>();
    if (text.size() > 6000) return Response::json(413, R"({"success":false,"error":"text is too long"})");
    double seconds = std::min(std::max(text.size() * 0.035, 1.0), 12.0);   // UTF-8 bytes ~ 2 per Cyrillic letter
    const int rate = 8000;
    uint32_t samples = uint32_t(rate * seconds), dataSize = samples * 2;
    std::string wav = "RIFF";
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) wav.push_back(char((v >> (8 * i)) & 0xff)); };
    auto u16 = [&](uint16_t v) { wav.push_back(char(v & 0xff)); wav.push_back(char(v >> 8)); };
    u32(36 + dataSize); wav += "WAVEfmt "; u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16); wav += "data"; u32(dataSize);
    wav.append(dataSize, '\0');
    std::string dir = options_.storageDir + "/tts";
    ::mkdir(dir.c_str(), 0755);
    std::string name = makeToken(16) + ".wav";
    if (FILE* f = std::fopen((dir + "/" + name).c_str(), "wb")) { std::fwrite(wav.data(), 1, wav.size(), f); std::fclose(f); }
    else return Response::json(500, R"({"success":false,"error":"storage is not writable"})");
    return Response::json(200, dumpJson({{"success", true}, {"url", origin(request, engine_.serverUrl) + "/tts/" + name}}));
}

}  // namespace lbx
