#include "static_client.hpp"
#include "client_rewrite.hpp"

#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>

namespace lbx {

namespace {

using client_detail::kRewriteHosts;

bool isRewriteHost(const std::string& host) {
    for (const char* h : kRewriteHosts) if (host == h) return true;
    return false;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
    if (from.empty() || text.find(from) == std::string::npos) return;
    std::string out;
    out.reserve(text.size());
    size_t pos = 0, hit;
    while ((hit = text.find(from, pos)) != std::string::npos) {
        out.append(text, pos, hit - pos);
        out += to;
        pos = hit + from.size();
    }
    out.append(text, pos, std::string::npos);
    text.swap(out);
}

size_t skipSpaces(const std::string& t, size_t i) {
    while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) i++;
    return i;
}

// (window|document).location.hostname <op> "<jackbox host>"  ->  this server's hostname.
void rewriteHostnameChecks(std::string& text, const std::string& hostname) {
    static const std::string needle = ".location.hostname";
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        size_t start = pos;
        pos += needle.size();
        bool owner = (start >= 6 && text.compare(start - 6, 6, "window") == 0) || (start >= 8 && text.compare(start - 8, 8, "document") == 0);
        if (!owner) continue;
        size_t i = skipSpaces(text, pos);
        size_t op = i;
        if (text.compare(i, 3, "===") == 0 || text.compare(i, 3, "!==") == 0) i += 3;
        else if (text.compare(i, 2, "==") == 0 || text.compare(i, 2, "!=") == 0) i += 2;
        if (i == op) continue;
        i = skipSpaces(text, i);
        if (i >= text.size() || (text[i] != '"' && text[i] != '\'')) continue;
        char quote = text[i];
        size_t close = text.find(quote, i + 1);
        if (close == std::string::npos) continue;
        std::string host = text.substr(i + 1, close - i - 1);
        if (!isRewriteHost(host)) continue;
        text.replace(i + 1, host.size(), hostname);
        pos = i + 1 + hostname.size();
    }
}

// Subresource integrity hashes break once the files are rewritten: drop integrity="...".
void dropIntegrity(std::string& text) {
    std::string lowered = text;
    for (char& c : lowered) c = char(std::tolower(static_cast<unsigned char>(c)));
    std::string out;
    size_t pos = 0, hit, copied = 0;
    while ((hit = lowered.find("integrity", pos)) != std::string::npos) {
        pos = hit + 9;
        if (hit == 0 || !std::isspace(static_cast<unsigned char>(lowered[hit - 1]))) continue;
        size_t ws = hit;
        while (ws > 0 && std::isspace(static_cast<unsigned char>(lowered[ws - 1]))) ws--;
        size_t i = skipSpaces(lowered, pos);
        if (i >= lowered.size() || lowered[i] != '=') continue;
        i = skipSpaces(lowered, i + 1);
        if (i >= lowered.size() || (lowered[i] != '"' && lowered[i] != '\'')) continue;
        size_t close = lowered.find(lowered[i], i + 1);
        if (close == std::string::npos) continue;
        out.append(text, copied, ws - copied);
        copied = close + 1;
        pos = copied;
    }
    if (copied == 0) return;
    out.append(text, copied, std::string::npos);
    text.swap(out);
}

// scheme: "https" / this.scheme = "wss"  ->  http / ws on a plain-HTTP connection.
void downgradeSchemes(std::string& text) {
    size_t pos = 0;
    while ((pos = text.find("scheme", pos)) != std::string::npos) {
        size_t start = pos;
        pos += 6;
        if (start > 0 && (std::isalnum(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '_' || text[start - 1] == '$')) {
            if (!(start >= 5 && text.compare(start - 5, 5, "this.") == 0)) continue;
        }
        size_t i = skipSpaces(text, pos);
        if (i >= text.size() || (text[i] != ':' && text[i] != '=')) continue;
        if (text[i] == '=' && !(start >= 5 && text.compare(start - 5, 5, "this.") == 0)) continue;
        if (text[i] == '=' && i + 1 < text.size() && text[i + 1] == '=') continue;
        i = skipSpaces(text, i + 1);
        if (i >= text.size() || (text[i] != '"' && text[i] != '\'')) continue;
        char quote = text[i];
        for (const char* from : {"https", "wss"}) {
            size_t n = std::char_traits<char>::length(from);
            if (text.compare(i + 1, n, from) == 0 && i + 1 + n < text.size() && text[i + 1 + n] == quote) {
                text.replace(i + 1, n, n == 5 ? "http" : "ws");
                break;
            }
        }
    }
}

bool layoutMatch(const std::string& path, std::string& pack, std::string& game, std::string& rest, char separator) {
    // main/(pp\d+|ppad)<separator>game/rest
    if (path.compare(0, 5, "main/") != 0) return false;
    size_t i = 5;
    if (path.compare(i, 2, "pp") != 0) return false;
    size_t j = i + 2;
    if (path.compare(j, 2, "ad") == 0) j += 2;
    else { size_t d = j; while (j < path.size() && std::isdigit(static_cast<unsigned char>(path[j]))) j++; if (j == d) return false; }
    if (j >= path.size() || path[j] != separator) return false;
    pack = path.substr(i, j - i);
    size_t slash = path.find('/', j + 1);
    if (slash == std::string::npos || slash == j + 1) return false;
    game = path.substr(j + 1, slash - j - 1);
    rest = path.substr(slash);
    return separator == '-' || game.find('/') == std::string::npos;
}

std::vector<std::string> layoutPaths(const std::string& path) {
    std::string pack, game, rest;
    if (layoutMatch(path, pack, game, rest, '/')) return {path, "main/" + pack + "-" + game + rest};
    if (layoutMatch(path, pack, game, rest, '-')) return {path, "main/" + pack + "/" + game + rest};
    return {path};
}

std::string extension(const std::string& path) {
    size_t slash = path.rfind('/'), dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string ext = path.substr(dot);
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

std::string parentOf(const std::string& dir) {
    size_t slash = dir.find_last_of('/');
    return slash == std::string::npos ? "." : dir.substr(0, slash);
}

}  // namespace

std::string contentType(const std::string& path) {
    static const std::map<std::string, std::string> types = {
        {".html", "text/html; charset=utf-8"}, {".htm", "text/html; charset=utf-8"},
        {".js", "application/javascript; charset=utf-8"}, {".mjs", "application/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"}, {".json", "application/json; charset=utf-8"}, {".jet", "application/json; charset=utf-8"},
        {".map", "application/json; charset=utf-8"}, {".webmanifest", "application/manifest+json; charset=utf-8"},
        {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".gif", "image/gif"}, {".svg", "image/svg+xml"},
        {".webp", "image/webp"}, {".ico", "image/x-icon"}, {".mp3", "audio/mpeg"}, {".ogg", "audio/ogg"}, {".wav", "audio/wav"},
        {".m4a", "audio/mp4"}, {".mp4", "video/mp4"}, {".webm", "video/webm"}, {".woff", "font/woff"}, {".woff2", "font/woff2"},
        {".ttf", "font/ttf"}, {".otf", "font/otf"},
    };
    auto it = types.find(extension(path));
    return it == types.end() ? "application/octet-stream" : it->second;
}

bool isTextType(const std::string& type) {
    return type.rfind("text/", 0) == 0 || type.find("javascript") != std::string::npos || type.find("json") != std::string::npos ||
           type.find("svg") != std::string::npos;
}

std::string rewriteClientText(const std::string& input, const std::string& authority, bool secure) {
    std::string text = input;
    std::string hostname = authority;
    if (hostname.find(':') != std::string::npos && hostname.find(']') == std::string::npos) hostname = hostname.substr(0, hostname.find(':'));
    rewriteHostnameChecks(text, hostname);
    for (const char* host : kRewriteHosts) replaceAll(text, host, authority);
    dropIntegrity(text);
    if (!secure) {
        replaceAll(text, "https://" + authority, "http://" + authority);
        replaceAll(text, "wss://" + authority, "ws://" + authority);
        downgradeSchemes(text);
    }
    return text;
}

void ClientFiles::setDirectory(const std::string& selected) {
    selected_ = selected;
    while (!selected_.empty() && selected_.back() == '/') selected_.pop_back();
    std::string parent = parentOf(selected_);
    fallbacks_ = {parent + "/client", parent + "/client-ru"};
}

void ClientFiles::setFallbacks(const std::vector<std::string>& dirs) {
    fallbacks_ = dirs;
}

bool ClientFiles::installed() const {
    struct stat info{};
    return !selected_.empty() && ::stat((selected_ + "/index.html").c_str(), &info) == 0 && ::stat((selected_ + "/main").c_str(), &info) == 0;
}

std::string ClientFiles::resolve(const std::string& base, const std::string& relative) const {
    if (base.empty() || relative.empty()) return "";
    for (char c : relative) if (c == '\\' || c == '\0' || c == ':') return "";
    size_t start = 0;
    while (start <= relative.size()) {
        size_t slash = relative.find('/', start);
        if (slash == std::string::npos) slash = relative.size();
        if (slash == start || relative[start] == '.') return "";   // empty part, ".", "..", dotfiles
        start = slash + 1;
    }
    std::string full = base + "/" + relative;
    struct stat info{};
    if (::stat(full.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return "";
#ifndef __SWITCH__
    // On a desktop test run, links must not lead outside the client folder.
    char realBase[PATH_MAX], realFull[PATH_MAX];
    if (!::realpath(base.c_str(), realBase) || !::realpath(full.c_str(), realFull)) return "";
    std::string root = std::string(realBase) + "/";
    if (std::string(realFull).compare(0, root.size(), root) != 0) return "";
#endif
    return full;
}

void ClientFiles::setCacheDirectory(const std::string& directory) {
    cacheDirectory_ = directory;
    ::mkdir(cacheDirectory_.c_str(), 0755);
}

std::string ClientFiles::rewrittenFile(const std::string& file, const std::string& authority, bool secure, std::string& error) {
    struct stat info{};
    if (cacheDirectory_.empty() || ::stat(file.c_str(), &info) != 0) { error = "web cache unavailable"; return {}; }
    std::string key = "rewrite-v1|" + file + "|" + authority + (secure ? "|s|" : "|p|") +
                      std::to_string(info.st_mtime) + "|" + std::to_string(info.st_size);
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : key) { hash ^= c; hash *= 1099511628211ULL; }
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.cache", static_cast<unsigned long long>(hash));
    const std::string target = cacheDirectory_ + "/" + name;
    struct stat cached{};
    if (::stat(target.c_str(), &cached) == 0 && S_ISREG(cached.st_mode)) return target;
    return rewriteClientFile(file, target, authority, secure, error) ? target : std::string();
}

bool ClientFiles::serve(const Request& request, Response& response) {
    if (selected_.empty() || (request.method != "GET" && request.method != "HEAD")) return false;
    std::string relative = request.path.empty() || request.path == "/" ? "index.html" : request.path.substr(1);
    bool page = relative == "index.html" || extension(relative).empty();
    std::vector<std::string> dirs = {selected_};
    if (!page) dirs.insert(dirs.end(), fallbacks_.begin(), fallbacks_.end());   // navigation keeps the chosen language
    std::string full;
    for (auto& dir : dirs) {
        for (auto& candidate : layoutPaths(relative)) if (!(full = resolve(dir, candidate)).empty()) break;
        if (!full.empty()) break;
    }
    if (full.empty() && extension(relative).empty()) full = resolve(selected_, "index.html");   // single-page routes
    if (full.empty()) return false;
    std::string type = contentType(full);
    response = Response();
    response.set("Content-Type", type);
    response.set("X-Content-Type-Options", "nosniff");
    if (!isTextType(type)) {
        response.file = full;
        response.set("Cache-Control", "public, max-age=3600");
        return true;
    }
    std::string error;
    response.file = rewrittenFile(full, request.host().empty() ? "localhost" : request.host(), request.secure, error);
    if (response.file.empty()) {
        response = Response::text(503, "Web client cache could not be prepared on SD: " + error);
        response.set("Retry-After", "5");
    }
    response.set("Cache-Control", "no-cache");
    return true;
}

}  // namespace lbx
