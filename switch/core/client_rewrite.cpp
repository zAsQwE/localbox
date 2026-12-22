#include "client_rewrite.hpp"
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace lbx {
namespace {
using File = std::unique_ptr<FILE, int (*)(FILE *)>;
class Input {
    FILE *file_;
    std::array<char, 8192> buffer_{};
    size_t pos_ = 0, size_ = 0;
    long offset_ = 0;
    std::string history_;

  public:
    explicit Input(FILE *file) : file_(file) { history_.reserve(8); }
    int peek(size_t ahead = 0) {
        if (ahead >= buffer_.size())
            throw std::runtime_error("rewrite lookahead exceeds buffer");
        if (pos_ + ahead >= size_) {
            size_t remaining = size_ - pos_;
            std::memmove(buffer_.data(), buffer_.data() + pos_, remaining);
            pos_ = 0;
            size_ = remaining + std::fread(buffer_.data() + remaining, 1, buffer_.size() - remaining, file_);
            if (std::ferror(file_))
                throw std::runtime_error("cannot read web client");
        }
        return pos_ + ahead < size_ ? static_cast<unsigned char>(buffer_[pos_ + ahead]) : EOF;
    }
    int get() {
        int c = peek();
        if (c != EOF) {
            ++pos_;
            ++offset_;
            history_ += char(c);
            if (history_.size() > 6)
                history_.erase(0, 1);
        }
        return c;
    }
    bool match(std::string_view text, bool insensitive = false) {
        for (size_t i = 0; i < text.size(); ++i) {
            int c = peek(i);
            if (c == EOF || (insensitive ? std::tolower(c) != std::tolower(static_cast<unsigned char>(text[i]))
                                         : c != static_cast<unsigned char>(text[i])))
                return false;
        }
        return true;
    }
    void skip(size_t n) {
        while (n--)
            if (get() == EOF)
                throw std::runtime_error("truncated web client");
    }
    void spaces() {
        while (peek() != EOF && std::isspace(peek()))
            get();
    }
    long tell() const { return offset_; }
    std::string before(size_t n) const { return history_.substr(history_.size() > n ? history_.size() - n : 0); }
    void seek(long offset) {
        long start = offset > 6 ? offset - 6 : 0;
        if (std::fseek(file_, start, SEEK_SET) != 0)
            throw std::runtime_error("cannot seek web client");
        pos_ = size_ = 0;
        offset_ = start;
        history_.clear();
        skip(size_t(offset - start));
    }
    void copy(FILE *out, size_t count) {
        while (count--) {
            int c = get();
            if (c == EOF || std::fputc(c, out) == EOF)
                throw std::runtime_error("cannot write web cache");
        }
    }
    void range(FILE *out, long begin, long end) {
        seek(begin);
        copy(out, size_t(end - begin));
    }
};
void put(FILE *out, std::string_view text) {
    if (std::fwrite(text.data(), 1, text.size(), out) != text.size())
        throw std::runtime_error("cannot write web cache");
}
bool knownHost(const std::string &value) {
    for (const char *host : client_detail::kRewriteHosts)
        if (value == host)
            return true;
    return false;
}
void hostChecks(Input &in, FILE *out, const std::string &hostname) {
    while (in.peek() != EOF) {
        long begin = in.tell();
        const char *prefix = in.match("window.location.hostname")     ? "window.location.hostname"
                             : in.match("document.location.hostname") ? "document.location.hostname"
                                                                      : nullptr;
        if (prefix) {
            in.skip(std::strlen(prefix));
            in.spaces();
            size_t op = in.match("===") || in.match("!==") ? 3 : in.match("==") || in.match("!=") ? 2 : 0;
            if (op) {
                in.skip(op);
                in.spaces();
                int quote = in.get();
                long value = in.tell();
                std::string host;
                if (quote == '"' || quote == '\'') {
                    while (in.peek() != EOF && in.peek() != quote && host.size() < 256)
                        host += char(in.get());
                    if (in.peek() == quote && knownHost(host)) {
                        in.range(out, begin, value);
                        in.skip(host.size());
                        put(out, hostname);
                        in.copy(out, 1);
                        continue;
                    }
                }
            }
            in.seek(begin);
        }
        in.copy(out, 1);
    }
}
void replaceHosts(Input &in, FILE *out, const std::string &authority) {
    while (in.peek() != EOF) {
        bool matched = false;
        for (const char *host : client_detail::kRewriteHosts)
            if (in.peek() == host[0] && in.match(host)) {
                in.skip(std::strlen(host));
                put(out, authority);
                matched = true;
                break;
            }
        if (!matched)
            in.copy(out, 1);
    }
}
void integrity(Input &in, FILE *out) {
    while (in.peek() != EOF) {
        if (!std::isspace(in.peek())) {
            in.copy(out, 1);
            continue;
        }
        long begin = in.tell();
        in.spaces();
        long spaceEnd = in.tell();
        bool removed = false;
        if (in.match("integrity", true)) {
            in.skip(9);
            in.spaces();
            if (in.get() == '=') {
                in.spaces();
                int quote = in.get();
                if (quote == '"' || quote == '\'') {
                    while (in.peek() != EOF && in.peek() != quote)
                        in.get();
                    if (in.peek() == quote) {
                        in.get();
                        removed = true;
                    }
                }
            }
        }
        if (!removed)
            in.range(out, begin, spaceEnd);
    }
}
void schemes(Input &in, FILE *out, const std::string &authority) {
    const std::string https = "https://" + authority, wss = "wss://" + authority;
    while (in.peek() != EOF) {
        if (in.match(https)) {
            in.skip(https.size());
            put(out, "http://" + authority);
            continue;
        }
        if (in.match(wss)) {
            in.skip(wss.size());
            put(out, "ws://" + authority);
            continue;
        }
        if (in.match("scheme")) {
            long begin = in.tell();
            auto previous = in.before(1);
            bool isThis = in.before(5) == "this.";
            bool boundary =
                previous.empty() ||
                (!std::isalnum(static_cast<unsigned char>(previous[0])) && previous[0] != '_' && previous[0] != '$') ||
                isThis;
            if (boundary) {
                in.skip(6);
                in.spaces();
                int op = in.get();
                if (op == ':' || (op == '=' && isThis && in.peek() != '=')) {
                    in.spaces();
                    int quote = in.get();
                    long value = in.tell();
                    if (quote == '"' || quote == '\'') {
                        size_t n = in.match("https") && in.peek(5) == quote ? 5
                                   : in.match("wss") && in.peek(3) == quote ? 3
                                                                            : 0;
                        if (n) {
                            in.range(out, begin, value);
                            in.skip(n);
                            put(out, n == 5 ? "http" : "ws");
                            in.copy(out, 1);
                            continue;
                        }
                    }
                }
            }
            in.seek(begin);
        }
        in.copy(out, 1);
    }
}
} // namespace
bool rewriteClientFile(const std::string &source, const std::string &destination, const std::string &authority,
                       bool secure, std::string &error) {
    const std::array<std::string, 2> stages{destination + ".stage0", destination + ".stage1"};
    struct Clean {
        const std::array<std::string, 2> &paths;
        ~Clean() {
            for (const auto &p : paths)
                std::remove(p.c_str());
        }
    } clean{stages};
    std::string current = source, hostname = authority;
    if (hostname.find(':') != std::string::npos && hostname.find(']') == std::string::npos)
        hostname.resize(hostname.find(':'));
    try {
        int passes = secure ? 3 : 4;
        for (int pass = 0; pass < passes; ++pass) {
            std::string target = stages[size_t(pass) % 2];
            File input(std::fopen(current.c_str(), "rb"), std::fclose),
                output(std::fopen(target.c_str(), "wb"), std::fclose);
            if (!input || !output)
                throw std::runtime_error("cannot open web cache on SD");
            Input reader(input.get());
            switch (pass) {
            case 0:
                hostChecks(reader, output.get(), hostname);
                break;
            case 1:
                replaceHosts(reader, output.get(), authority);
                break;
            case 2:
                integrity(reader, output.get());
                break;
            case 3:
                schemes(reader, output.get(), authority);
                break;
            }
            if (std::fflush(output.get()) != 0)
                throw std::runtime_error("cannot flush web cache on SD");
            FILE *complete = output.release();
            if (std::fclose(complete) != 0)
                throw std::runtime_error("cannot close web cache on SD");
            current = target;
        }
        if (std::rename(current.c_str(), destination.c_str()) != 0)
            throw std::runtime_error("cannot commit web cache on SD");
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
} // namespace lbx
