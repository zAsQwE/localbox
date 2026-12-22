#pragma once

#include <string>

namespace app {

// A hosts entry can only change the destination IP, not the game's HTTPS port.
// Accept canonical IPv4 only, also preventing whitespace/line injection in hosts.
inline bool validServerAddress(const std::string& address) {
    size_t start = 0;
    unsigned first = 0;
    for (int part = 0; part < 4; ++part) {
        size_t end = address.find('.', start);
        if (part == 3) { if (end != std::string::npos) return false; end = address.size(); }
        else if (end == std::string::npos) return false;
        if (end <= start || end - start > 3 || (end - start > 1 && address[start] == '0')) return false;
        unsigned value = 0;
        for (size_t i = start; i < end; ++i) {
            if (address[i] < '0' || address[i] > '9') return false;
            value = value * 10 + unsigned(address[i] - '0');
        }
        if (value > 255) return false;
        if (part == 0) first = value;
        start = end + 1;
    }
    return first > 0 && first < 224 && address != "255.255.255.255";
}

inline constexpr const char* kHostsBegin = "# LocalBox: Jackbox games on this console use the LocalBox server (delete this block to undo)";
inline constexpr const char* kHostsEnd = "# LocalBox end";

inline std::string withoutLocalBoxHosts(std::string text) {
    size_t begin;
    while ((begin = text.find(kHostsBegin)) != std::string::npos) {
        size_t end = text.find(kHostsEnd, begin);
        end = end == std::string::npos ? text.size() : text.find('\n', end);
        text.erase(begin, end == std::string::npos ? std::string::npos : end + 1 - begin);
    }
    return text;
}

inline std::string localBoxHosts(const std::string& original, const std::string& address) {
    std::string text = withoutLocalBoxHosts(original);
    if (address.empty()) return text;
    if (!text.empty() && text.back() != '\n') text += '\n';
    text += std::string(kHostsBegin) + '\n';
    for (const char* name : {"ecast.jackboxgames.com", "blobcast.jackboxgames.com", "blobcast-test.jackboxgames.com"})
        text += address + " " + name + '\n';
    return text + kHostsEnd + '\n';
}

} // namespace app
