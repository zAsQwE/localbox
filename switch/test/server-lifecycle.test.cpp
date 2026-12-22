// Exercise graceful shutdown/restart with a connected game, browser sockets and a live room.
#include "server.hpp"
#include <arpa/inet.h>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) throw std::runtime_error(#c); } while (false)
int connectTo(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd >= 0);
    timeval timeout{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (connect(fd, (sockaddr*)&address, sizeof(address)) != 0) { close(fd); return -1; }
    return fd;
}
void sendText(int fd, const std::string& text) {
    size_t sent = 0;
    while (sent < text.size()) {
        auto n = send(fd, text.data() + sent, text.size() - sent, 0);
        CHECK(n > 0);
        sent += n;
    }
}
std::string response(int fd) {
    std::string out;
    char data[4096];
    ssize_t n;
    while ((n = recv(fd, data, sizeof(data), 0)) > 0) out.append(data, n);
    CHECK(n == 0);
    close(fd);
    return out;
}
int main() {
    std::signal(SIGPIPE, SIG_IGN);
    char temp[] = "/tmp/localbox-lifecycle-XXXXXX";
    CHECK(mkdtemp(temp));
    struct Clean { std::string p; ~Clean() { std::filesystem::remove_all(p); } } clean{temp};
    std::ofstream(std::string(temp) + "/index.html") << "LocalBox test page";
    int reserve = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET; address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(reserve, (sockaddr*)&address, sizeof(address)) == 0);
    socklen_t size = sizeof(address); CHECK(getsockname(reserve, (sockaddr*)&address, &size) == 0);
    int port = ntohs(address.sin_port); close(reserve);
    lbx::ServerOptions options;
    options.httpPorts = {port}; options.tlsPorts.clear(); options.serverUrl = "127.0.0.1:" + std::to_string(port);
    options.clientDir = temp; options.storageDir = std::string(temp) + "/storage";
    lbx::Server server;
    for (int cycle = 0; cycle < 3; ++cycle) {
        std::string error;
        CHECK(server.start(options, error));
        CHECK(server.status()["rooms"].empty());
        int browser = connectTo(port); CHECK(browser >= 0);
        sendText(browser, "GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
        CHECK(response(browser).find("LocalBox test page") != std::string::npos);
        int create = connectTo(port); CHECK(create >= 0);
        std::string body = R"({"appTag":"quiplash3","userId":"host-user"})";
        sendText(create, "POST /api/v2/rooms HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\nContent-Length: " +
                        std::to_string(body.size()) + "\r\n\r\n" + body);
        auto reply = response(create);
        auto room = lbx::json::parse(reply.substr(reply.find("\r\n\r\n") + 4)).at("body");
        int game = connectTo(port); CHECK(game >= 0);
        std::string url = "/api/v2/rooms/" + room["code"].get<std::string>() + "/play?role=host&user-id=host-user&host-token=" + room["token"].get<std::string>();
        sendText(game, "GET " + url + " HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Protocol: ecast-v0\r\n\r\n");
        char handshake[4096]; auto n = recv(game, handshake, sizeof(handshake), 0);
        CHECK(n > 0 && std::string(handshake, n).find("101 Switching Protocols") != std::string::npos);
        int idle = connectTo(port); CHECK(idle >= 0);
        CHECK(!server.status()["rooms"].empty());
        server.stop();
        CHECK(!server.running() && server.status()["rooms"].empty());
        CHECK(connectTo(port) == -1);
        close(game); close(idle);
        server.stop(); // idempotent; no double-join or double-close
    }
    std::cout << "Server closes connected games and browser sockets, then restarts on the same port, three cycles\n";
}
