#include "client_rewrite.hpp"
#include "game_patch.hpp"
#include "static_client.hpp"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>

// A 3 MB browser bundle must not trigger a 3 MB allocation in a 4 MB Switch heap.
static std::atomic<bool> bounded{false};
static size_t largest = 0;
[[gnu::noinline]] void *operator new(size_t n) {
    if (bounded) {
        largest = std::max(largest, n);
        if (n > 128 * 1024)
            throw std::bad_alloc();
    }
    if (void *p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
[[gnu::noinline]] void *operator new[](size_t n) { return ::operator new(n); }
[[gnu::noinline]] void operator delete(void *p) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete[](void *p) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete(void *p, size_t) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete[](void *p, size_t) noexcept { std::free(p); }
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c))                                                                                                      \
            throw std::runtime_error(#c);                                                                              \
    } while (false)
void put(const std::string &file, const std::string &text) {
    std::ofstream f(file, std::ios::binary);
    f << text;
    CHECK(bool(f));
}
std::string read(const std::string &file) {
    std::ifstream f(file, std::ios::binary);
    std::ostringstream text;
    text << f.rdbuf();
    return text.str();
}
int main(int argc, char **argv) {
    char temp[] = "/tmp/localbox-client-stream-XXXXXX";
    CHECK(mkdtemp(temp));
    const std::string root = temp;
    struct Clean {
        std::string root;
        ~Clean() { std::filesystem::remove_all(root); }
    } clean{root};
    const std::string authority = "192.168.1.150:8080", source = root + "/input", target = root + "/output";
    const std::string tokens =
        "window.location.hostname === 'jackbox.tv'; document.location.hostname!='jackbox.fun'; "
        "const a='https://ecast.jackboxgames.com/api/v2'; const b='wss://blobcast.jackboxgames.com'; "
        "const c={scheme: 'wss'}; this.scheme = \"https\"; some_scheme: 'wss'; "
        "<script src='https://ecast.jackboxgames.com/app.js' InTeGrItY = 'sha384-abc'></script>привет";
    for (bool secure : {false, true})
        for (size_t boundary : {0u, 8120u, 8180u, 8190u, 8191u, 8192u, 8200u, 16380u}) {
            auto text = std::string(boundary, 'x') + tokens;
            put(source, text);
            std::filesystem::remove(target);
            std::string error;
            bounded = true;
            bool ok = lbx::rewriteClientFile(source, target, authority, secure, error);
            bounded = false;
            CHECK(ok);
            CHECK(read(target) == lbx::rewriteClientText(text, authority, secure));
        }
    const std::string longTokens = "<script" + std::string(20000, ' ') + "integrity='" + std::string(200000, 'x') +
                                   "' src='https://ecast.jackboxgames.com/a.js'></script>window.location.hostname" +
                                   std::string(20000, ' ') + "==='jackbox.tv';";
    put(source, longTokens);
    std::filesystem::remove(target);
    std::string error;
    bounded = true;
    bool ok = lbx::rewriteClientFile(source, target, authority, false, error);
    bounded = false;
    CHECK(ok);
    CHECK(read(target) == lbx::rewriteClientText(longTokens, authority, false));
    std::filesystem::create_directories(root + "/client/main");
    std::filesystem::create_directory(root + "/cache");
    std::string huge;
    while (huge.size() < 4 * 1024 * 1024)
        huge += tokens + "\n";
    bool oldRejected = false;
    bounded = true;
    try {
        auto old = lbx::rewriteClientText(huge, authority, false);
        (void)old;
    } catch (const std::bad_alloc &) {
        oldRejected = true;
    }
    bounded = false;
    CHECK(oldRejected);
    largest = 0;
    put(root + "/client/main/large.js", huge);
    put(root + "/client/index.html", "<script src='/main/large.js' integrity='old'></script>");
    lbx::ClientFiles files;
    files.setDirectory(root + "/client");
    files.setCacheDirectory(root + "/cache");
    lbx::Request request;
    request.method = "GET";
    request.path = "/main/large.js";
    request.headers["host"] = authority;
    lbx::Response response;
    bounded = true;
    bool served = files.serve(request, response);
    bounded = false;
    CHECK(served);
    CHECK(response.status == 200 && response.body.empty() && !response.file.empty());
    CHECK(read(response.file) == lbx::rewriteClientText(huge, authority, false));
    lbx::Response cached;
    bounded = true;
    served = files.serve(request, cached);
    bounded = false;
    CHECK(served && cached.file == response.file);
    put(source, "<script integrity='unterminated");
    std::filesystem::remove(target);
    CHECK(lbx::rewriteClientFile(source, target, authority, false, error));
    CHECK(read(target) == lbx::rewriteClientText(read(source), authority, false));
    CHECK(!lbx::rewriteClientFile(source, root + "/missing/cache", authority, false, error));
    for (const auto &p : std::filesystem::directory_iterator(root))
        CHECK(p.path().extension() != ".stage0" && p.path().extension() != ".stage1");
    if (argc > 1) {
        std::filesystem::remove(target);
        bounded = true;
        ok = lbx::rewriteClientFile(argv[1], target, authority, false, error);
        bounded = false;
        CHECK(ok);
        CHECK(read(target) == lbx::rewriteClientText(read(argv[1]), authority, false));
    }
    std::string cfg;
    CHECK(app::patchGameConfig(R"({"gameName":"Q"})", "127.0.0.1", cfg, error));
    std::filesystem::create_directories(root + "/romfs");
    std::vector<app::PatchFile> plan{{"config.jet", cfg}, {"Q.swf", std::string(6 * 1024 * 1024, 's')}};
    CHECK(app::applyGamePatch(root + "/romfs", root + "/patch-backup", plan, error));
    bounded = true;
    ok = app::updateGamePatch(root + "/romfs", root + "/patch-backup", "192.168.1.150", error);
    bounded = false;
    CHECK(ok);
    bounded = true;
    ok = app::removeGamePatch(root + "/romfs", root + "/patch-backup", error);
    bounded = false;
    CHECK(ok);
    std::cout << "Streaming rewrite matches full rewrite; largest C++ allocation: " << largest << " bytes\n";
}
