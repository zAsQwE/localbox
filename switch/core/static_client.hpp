// LocalBox for Switch — serving the downloaded web client (port of android/server/static.go).
#pragma once

#include <string>
#include <vector>

#include "http.hpp"

namespace lbx {

std::string contentType(const std::string& path);
bool isTextType(const std::string& type);
// Points the client's Jackbox hosts at this server; on plain HTTP also downgrades https/wss links.
std::string rewriteClientText(const std::string& text, const std::string& authority, bool secure);

class ClientFiles {
public:
    // selected: client or client-ru folder; the other one (next to it) serves as asset fallback.
    void setDirectory(const std::string& selected);
    // Other clients to take missing files from (default: client and client-ru next to `selected`).
    void setFallbacks(const std::vector<std::string>& dirs);
    // Rewritten scripts are spooled to disk and served in small blocks.
    void setCacheDirectory(const std::string& directory);
    const std::string& directory() const { return selected_; }
    bool installed() const;
    // Fills `response` and returns true when the path is a client file.
    bool serve(const Request& request, Response& response);

private:
    std::string resolve(const std::string& base, const std::string& relative) const;
    std::string rewrittenFile(const std::string& file, const std::string& authority, bool secure, std::string& error);
    std::string selected_, cacheDirectory_;
    std::vector<std::string> fallbacks_;
};

} // namespace lbx
