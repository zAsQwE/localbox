// LocalBox for Switch — HTTP/1.1 and WebSocket framing over byte buffers (no blocking I/O:
// the event loop in server.cpp feeds received bytes in and sends what these functions produce).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace lbx {

struct Request {
    std::string method, target, path, query, version;
    std::map<std::string, std::string> headers;   // lower-case names
    std::map<std::string, std::string> params;    // query string, decoded
    std::string body;
    std::string peer;
    bool secure = false;
    std::string header(const std::string& name) const;
    std::string host() const { return header("host"); }
};

struct Response {
    int status = 200;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::string file;   // stream this file instead of `body`
    void set(const std::string& name, const std::string& value);
    static Response text(int status, const std::string& body, const std::string& type = "text/plain; charset=utf-8");
    static Response json(int status, const std::string& body);
};

std::string urlDecode(const std::string& text);
std::string lower(std::string text);

// Takes one request off the front of `buffer`: 1 = parsed, 0 = need more bytes, -1 = malformed / too large.
int parseRequest(std::string& buffer, Request& request, size_t maxBody);

// Status line and headers for a body of `length` bytes.
std::string responseHead(const Response& response, long long length, bool keepAlive);

// Resolves `response.file` and a single byte range: fills offset/length, opens nothing.
// Returns false (and turns the response into 404/416) if the file cannot be served.
bool prepareFile(const Request& request, Response& response, long long& offset, long long& length);

// ---- WebSocket (RFC 6455, server side) ----
std::string websocketAccept(const std::string& key);
std::string websocketFrame(uint8_t opcode, const std::string& payload);

struct Frame {
    uint8_t opcode = 0;
    bool fin = false;
    std::string payload;
};
// Takes one client frame off `buffer`: 1 = frame, 0 = need more, -1 = protocol error, -2 = too large.
int parseFrame(std::string& buffer, Frame& frame, size_t maxSize);

}  // namespace lbx
