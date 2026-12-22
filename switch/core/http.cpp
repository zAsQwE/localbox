#include "http.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace lbx {

namespace {

const char* reason(int status) {
    switch (status) {
        case 101: return "Switching Protocols";
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 206: return "Partial Content";
        case 301: return "Moved Permanently";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 413: return "Payload Too Large";
        case 416: return "Range Not Satisfiable";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

// ---- SHA-1 and Base64 for the WebSocket handshake ----
struct Sha1 {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    void block(const uint8_t* p) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 80; i++) { uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]; w[i] = (x << 1) | (x >> 31); }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::string digest(const std::string& data) {
        std::string m = data;
        uint64_t bits = uint64_t(data.size()) * 8;
        m.push_back(char(0x80));
        while (m.size() % 64 != 56) m.push_back('\0');
        for (int i = 7; i >= 0; i--) m.push_back(char((bits >> (i * 8)) & 0xff));
        for (size_t i = 0; i < m.size(); i += 64) block(reinterpret_cast<const uint8_t*>(m.data() + i));
        std::string out;
        for (uint32_t v : h) for (int i = 3; i >= 0; i--) out.push_back(char((v >> (i * 8)) & 0xff));
        return out;
    }
};

std::string base64(const std::string& data) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        uint32_t n = uint32_t(uint8_t(data[i])) << 16 | uint32_t(uint8_t(data[i + 1])) << 8 | uint8_t(data[i + 2]);
        out += table[n >> 18]; out += table[(n >> 12) & 63]; out += table[(n >> 6) & 63]; out += table[n & 63];
    }
    if (i + 1 == data.size()) {
        uint32_t n = uint32_t(uint8_t(data[i])) << 16;
        out += table[n >> 18]; out += table[(n >> 12) & 63]; out += "==";
    } else if (i + 2 == data.size()) {
        uint32_t n = uint32_t(uint8_t(data[i])) << 16 | uint32_t(uint8_t(data[i + 1])) << 8;
        out += table[n >> 18]; out += table[(n >> 12) & 63]; out += table[(n >> 6) & 63]; out += '=';
    }
    return out;
}

std::string trim(const std::string& text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(uint8_t(text[a]))) a++;
    while (b > a && std::isspace(uint8_t(text[b - 1]))) b--;
    return text.substr(a, b - a);
}

}  // namespace

std::string lower(std::string text) {
    for (char& c : text) c = char(std::tolower(uint8_t(c)));
    return text;
}

std::string urlDecode(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '+') out += ' ';
        else if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(uint8_t(text[i + 1])) && std::isxdigit(uint8_t(text[i + 2]))) {
            out += char(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out += text[i];
    }
    return out;
}

std::string Request::header(const std::string& name) const {
    auto it = headers.find(name);
    return it == headers.end() ? "" : it->second;
}

void Response::set(const std::string& name, const std::string& value) {
    for (auto& header : headers) if (lower(header.first) == lower(name)) { header.second = value; return; }
    headers.emplace_back(name, value);
}

Response Response::text(int status, const std::string& body, const std::string& type) {
    Response r;
    r.status = status;
    r.body = body;
    r.set("Content-Type", type);
    return r;
}

Response Response::json(int status, const std::string& body) { return text(status, body, "application/json; charset=utf-8"); }

int parseRequest(std::string& buffer, Request& request, size_t maxBody) {
    size_t end = buffer.find("\r\n\r\n");
    if (end == std::string::npos) return buffer.size() > 32768 ? -1 : 0;
    std::string head = buffer.substr(0, end);
    size_t lineEnd = head.find("\r\n");
    std::string line = head.substr(0, lineEnd);
    size_t a = line.find(' '), b = line.rfind(' ');
    if (a == std::string::npos || b == a) return -1;
    Request parsed;
    parsed.method = line.substr(0, a);
    parsed.target = line.substr(a + 1, b - a - 1);
    parsed.version = line.substr(b + 1);
    if (parsed.target.empty() || parsed.target[0] != '/') return -1;
    size_t pos = lineEnd == std::string::npos ? head.size() : lineEnd + 2;
    while (pos < head.size()) {
        size_t next = head.find("\r\n", pos);
        if (next == std::string::npos) next = head.size();
        std::string field = head.substr(pos, next - pos);
        size_t colon = field.find(':');
        if (colon != std::string::npos) parsed.headers[lower(trim(field.substr(0, colon)))] = trim(field.substr(colon + 1));
        pos = next + 2;
    }
    if (!parsed.header("transfer-encoding").empty()) return -1;   // chunked uploads are not used by games
    size_t length = 0;
    std::string declared = parsed.header("content-length");
    if (!declared.empty()) {
        char* stop = nullptr;
        unsigned long long value = std::strtoull(declared.c_str(), &stop, 10);
        if (!stop || *stop || value > maxBody) return -1;
        length = size_t(value);
    }
    if (buffer.size() < end + 4 + length) return 0;
    parsed.body = buffer.substr(end + 4, length);
    buffer.erase(0, end + 4 + length);
    size_t question = parsed.target.find('?');
    parsed.path = urlDecode(parsed.target.substr(0, question));
    if (question != std::string::npos) {
        parsed.query = parsed.target.substr(question + 1);
        size_t start = 0;
        while (start <= parsed.query.size()) {
            size_t amp = parsed.query.find('&', start);
            if (amp == std::string::npos) amp = parsed.query.size();
            std::string pair = parsed.query.substr(start, amp - start);
            size_t eq = pair.find('=');
            if (!pair.empty()) {
                std::string name = urlDecode(pair.substr(0, eq));
                if (!parsed.params.count(name)) parsed.params[name] = eq == std::string::npos ? "" : urlDecode(pair.substr(eq + 1));
            }
            start = amp + 1;
        }
    }
    request = std::move(parsed);
    return 1;
}

std::string responseHead(const Response& response, long long length, bool keepAlive) {
    std::string out = "HTTP/1.1 " + std::to_string(response.status) + " " + reason(response.status) + "\r\n";
    for (auto& header : response.headers) out += header.first + ": " + header.second + "\r\n";
    out += "Content-Length: " + std::to_string(length) + "\r\n";
    out += keepAlive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
    return out;
}

bool prepareFile(const Request& request, Response& response, long long& offset, long long& length) {
    struct stat info{};
    if (::stat(response.file.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
        response = Response::text(404, "404 page not found");
        return false;
    }
    long long total = static_cast<long long>(info.st_size);
    offset = 0;
    length = total;
    response.set("Accept-Ranges", "bytes");
    // Single byte range (audio players on phones seek with it).
    std::string range = request.header("range");
    if (range.rfind("bytes=", 0) == 0 && range.find(',') == std::string::npos) {
        std::string spec = range.substr(6);
        size_t dash = spec.find('-');
        long long a = -1, b = -1;
        if (dash != std::string::npos) {
            std::string first = spec.substr(0, dash), last = spec.substr(dash + 1);
            if (!first.empty()) { a = std::atoll(first.c_str()); b = last.empty() ? total - 1 : std::atoll(last.c_str()); }
            else if (!last.empty()) { a = std::max(0LL, total - std::atoll(last.c_str())); b = total - 1; }
        }
        if (a < 0 || a >= total || b < a) {
            response = Response::text(416, "");
            response.set("Content-Range", "bytes */" + std::to_string(total));
            return false;
        }
        b = std::min(b, total - 1);
        offset = a;
        length = b - a + 1;
        response.status = 206;
        response.set("Content-Range", "bytes " + std::to_string(a) + "-" + std::to_string(b) + "/" + std::to_string(total));
    }
    return true;
}

std::string websocketAccept(const std::string& key) {
    Sha1 sha;
    return base64(sha.digest(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

std::string websocketFrame(uint8_t opcode, const std::string& payload) {
    std::string frame;
    size_t size = payload.size();
    frame.reserve(size + 10);
    frame.push_back(char(0x80 | opcode));
    if (size < 126) frame.push_back(char(size));
    else if (size < 65536) { frame.push_back(char(126)); frame.push_back(char(size >> 8)); frame.push_back(char(size & 0xff)); }
    else { frame.push_back(char(127)); for (int i = 7; i >= 0; i--) frame.push_back(char((uint64_t(size) >> (i * 8)) & 0xff)); }
    frame += payload;
    return frame;
}

int parseFrame(std::string& buffer, Frame& frame, size_t maxSize) {
    if (buffer.size() < 2) return 0;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(buffer.data());
    bool masked = p[1] & 0x80;
    uint64_t length = p[1] & 0x7f;
    size_t pos = 2;
    if (length == 126) {
        if (buffer.size() < 4) return 0;
        length = uint64_t(p[2]) << 8 | p[3];
        pos = 4;
    } else if (length == 127) {
        if (buffer.size() < 10) return 0;
        length = 0;
        for (int i = 0; i < 8; i++) length = length << 8 | p[2 + i];
        pos = 10;
    }
    if (!masked) return -1;   // clients must mask
    uint8_t opcode = p[0] & 0x0f;
    if (opcode >= 8 && length > 125) return -1;
    if (length > maxSize) return -2;
    if (buffer.size() < pos + 4 + length) return 0;
    uint8_t mask[4] = {p[pos], p[pos + 1], p[pos + 2], p[pos + 3]};
    frame.opcode = opcode;
    frame.fin = p[0] & 0x80;
    frame.payload.assign(buffer, pos + 4, size_t(length));
    for (size_t i = 0; i < frame.payload.size(); i++) frame.payload[i] = char(frame.payload[i] ^ mask[i % 4]);
    buffer.erase(0, pos + 4 + size_t(length));
    return 1;
}

}  // namespace lbx
