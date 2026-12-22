#include "game_patch.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <zlib.h>
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c))                                                                                                      \
            throw std::runtime_error(#c);                                                                              \
    } while (false)
using B = std::string;
B v(unsigned n) {
    B b;
    do {
        unsigned c = n & 127;
        n >>= 7;
        b += char(c | (n ? 128 : 0));
    } while (n);
    return b;
}
void le32(B &b, unsigned n) {
    for (int i = 0; i < 4; i++)
        b += char(n >> (8 * i));
}
B fixture(const B &cls = "WSClient", unsigned params = 8) {
    B abc;
    abc += char(16);
    abc += char(0);
    abc += char(46);
    abc += char(0);
    abc += v(0) + v(0) + v(0);
    abc += v(4);
    for (auto s : {B("jackboxgames.ecast"), cls, B("wss")})
        abc += v(s.size()) + s;
    abc += v(2);
    abc += char(22);
    abc += v(1);
    abc += v(0);
    abc += v(2);
    abc += char(7);
    abc += v(1) + v(2);
    abc += v(1) + v(params) + v(0);
    for (unsigned i = 0; i < params; i++)
        abc += v(0);
    abc += v(0);
    abc += char(8);
    abc += v(3) + v(0);
    abc += char(12);
    abc += v(3);
    abc += char(1);
    abc += v(0);
    abc += char(12);
    abc += v(0) + v(1) + v(1) + v(0);
    abc += char(0);
    abc += v(0) + v(0) + v(0);        // metadata, instance, name, superclass, flags, interfaces, init, traits
    abc += v(0) + v(0) + v(0) + v(0); // class init/traits, scripts, method bodies
    B payload(4, '\0');
    payload += '\0';
    payload += abc;
    B swf = "FWS";
    swf += char(10);
    le32(swf, 0);
    swf += char(8);
    swf += char(0);
    swf += B(4, '\0');
    unsigned tag = (82 << 6) | 63;
    swf += char(tag);
    swf += char(tag >> 8);
    le32(swf, payload.size());
    swf += payload;
    swf += B(2, '\0');
    B size;
    le32(size, swf.size());
    swf.replace(4, 4, size);
    return swf;
}
// Separate DoABC block, as seen in real games. Saved Ecast preferences must stop overriding config.jet.
B withSavedServerOverride(B swf, unsigned parameters = 0) {
    B abc("\x10\0\x2e\0", 4);
    abc += v(0) + v(0) + v(0) + v(5);
    for (auto str : {B("jackboxgames.utils"), B("BuildConfig"), B("_getEcastServerOverride"), B("ecast.jackboxgames.com")})
        abc += v(str.size()) + str;
    abc += v(3) + B(1, char(22)) + v(1) + B(1, char(5)) + v(1); // package/private namespaces
    abc += v(0) + v(3) + B(1, char(7)) + v(1) + v(2) + B(1, char(7)) + v(2) + v(3);
    abc += v(2); // methods: constructor and private override
    abc += v(0) + v(0) + v(0) + B(1, '\0');
    abc += v(parameters) + v(0);
    for (unsigned i = 0; i < parameters; ++i) abc += v(0);
    abc += v(0) + B(1, '\0');
    abc += v(0) + v(1); // metadata, class count
    abc += v(1) + v(0) + B(1, '\0') + v(0) + v(0); // instance
    abc += v(1) + v(2) + B(1, char(1)) + v(0) + v(1); // trait -> method 1
    abc += v(0) + v(0) + v(0); // static init, static traits, scripts
    abc += v(1) + v(1) + v(1) + v(1) + v(0) + v(0); // one body: method, stack, locals, scope
    abc += v(3) + B("\x2c\x04\x48", 3) + v(0) + v(0); // return official string, no exceptions/traits
    B payload(5, '\0'); payload += abc;
    unsigned tag = (82 << 6) | 63;
    B record; record += char(tag); record += char(tag >> 8); le32(record, payload.size()); record += payload;
    swf.insert(swf.size() - 2, record);
    B size; le32(size, swf.size()); swf.replace(4, 4, size);
    return swf;
}
void put(const std::string &p, const B &b) {
    std::filesystem::create_directories(std::filesystem::path(p).parent_path());
    std::ofstream(p, std::ios::binary) << b;
}
int main() {
    B out, error;
    unsigned changed = 0;
    auto original = fixture();
    CHECK(app::patchSwf(original, out, changed, error));
    CHECK(changed == 1);
    CHECK(out.find("wss") != B::npos);
    CHECK(out.find(B("\2ws", 3)) != B::npos);
    B again;
    CHECK(app::patchSwf(out, again, changed, error));
    CHECK(changed == 0);
    CHECK(again == out);
    CHECK(app::patchSwf(withSavedServerOverride(original), out, changed, error));
    CHECK(changed == 2);
    CHECK(out.find(B("\x21\x48", 2)) != B::npos); // override returns undefined
    CHECK(out.find(B("\x2c\x04\x48", 3)) == B::npos);
    CHECK(out.find("ecast.jackboxgames.com") != B::npos); // constant table retained, references remain valid
    CHECK(app::patchSwf(out, again, changed, error));
    CHECK(changed == 0 && again == out);
    CHECK(!app::patchSwf(withSavedServerOverride(original, 1), out, changed, error));
    B compressed = original.substr(0, 8), body(compressBound(original.size()), '\0');
    uLongf n = body.size();
    CHECK(compress2((Bytef *)body.data(), &n, (const Bytef *)original.data() + 8, original.size() - 8, 6) == Z_OK);
    body.resize(n);
    compressed[0] = 'C';
    compressed += body;
    CHECK(app::patchSwf(compressed, out, changed, error));
    CHECK(changed == 1);
    CHECK(!app::patchSwf(fixture("OtherClient"), out, changed, error));
    CHECK(!app::patchSwf(fixture("WSClient", 7), out, changed, error));
    for (size_t i = 0; i < original.size(); ++i)
        CHECK(!app::patchSwf(original.substr(0, i), out, changed, error));
    CHECK(app::patchGameConfig(
        R"({"gameName":"Quiplash3","serverUrl":"ecast.jackboxgames.com","protocol":"https","locale":"ru"})",
        "127.0.0.1", out, error));
    CHECK(out.find("\"http\"") != B::npos);
    CHECK(out.find("\"ru\"") != B::npos);
    CHECK(!app::patchGameConfig("{}", "127.0.0.1", out, error));
    char temp[] = "/tmp/localbox-patch-XXXXXX";
    CHECK(mkdtemp(temp));
    std::string root = temp, rom = root + "/romfs", backup = root + "/backup";
    struct Clean {
        std::string root;
        ~Clean() { std::filesystem::remove_all(root); }
    } clean{root};
    put(rom + "/config.jet", "original mod");
    put(rom + "/unrelated.txt", "keep me");
    std::vector<app::PatchFile> plan{{"config.jet", "patched"}, {"games/Q/Q.swf", "patched swf"}};
    CHECK(app::applyGamePatch(rom, backup, plan, error));
    CHECK(app::hasGamePatch(backup));
    CHECK(app::currentGamePatch(backup));
    B journal; CHECK(app::readPatchFile(backup + "/manifest.json", journal));
    auto profile = journal.find("\"profile\": 2"); CHECK(profile != B::npos);
    B oldJournal = journal; oldJournal.replace(profile, 12, "\"profile\": 1");
    put(backup + "/manifest.json", oldJournal);
    CHECK(app::hasGamePatch(backup) && !app::currentGamePatch(backup));
    put(backup + "/manifest.json", journal);
    put(rom + "/config.jet", "user edit");
    CHECK(!app::removeGamePatch(rom, backup, error));
    CHECK(std::filesystem::exists(rom + "/games/Q/Q.swf"));
    put(rom + "/config.jet", "patched");
    CHECK(app::removeGamePatch(rom, backup, error));
    CHECK(app::readPatchFile(rom + "/config.jet", out) && out == "original mod");
    CHECK(!std::filesystem::exists(rom + "/games/Q/Q.swf"));
    CHECK(app::readPatchFile(rom + "/unrelated.txt", out) && out == "keep me");
    CHECK(!app::applyGamePatch(rom, backup, {{"../outside", "bad"}}, error));
    CHECK(!std::filesystem::exists(root + "/outside"));
    CHECK(app::applyGamePatch(rom, backup, plan, error));
    CHECK(app::applyGamePatch(rom, backup, plan, error));
    CHECK(app::removeGamePatch(rom, backup, error));
    CHECK(app::readPatchFile(rom + "/config.jet", out) && out == "original mod");
    put(rom + "/blocker", "unrelated file");
    CHECK(!app::applyGamePatch(rom, backup, {{"config.jet", "partial"}, {"blocker/file.swf", "fail"}}, error));
    CHECK(app::readPatchFile(rom + "/config.jet", out) && out == "original mod");
    CHECK(app::readPatchFile(rom + "/blocker", out) && out == "unrelated file");
    std::string config;
    CHECK(app::patchGameConfig(R"({"gameName":"Q","locale":"ru"})", "127.0.0.1", config, error));
    CHECK(app::applyGamePatch(rom, backup, {{"config.jet", config}, {"Q.swf", "unchanged socket patch"}}, error));
    CHECK(app::updateGamePatch(rom, backup, "192.168.1.50", error));
    CHECK(app::readPatchFile(rom + "/config.jet", out) && out.find("192.168.1.50") != B::npos);
    CHECK(app::readPatchFile(rom + "/Q.swf", out) && out == "unchanged socket patch");
    CHECK(app::updateGamePatch(rom, backup, "192.168.1.50", error));
    put(rom + "/Q.swf", "changed by another mod");
    CHECK(!app::updateGamePatch(rom, backup, "192.168.1.50", error));
    put(rom + "/Q.swf", "unchanged socket patch");
    CHECK(app::removeGamePatch(rom, backup, error));
    CHECK(app::readPatchFile(rom + "/config.jet", out) && out == "original mod");
    std::cout << "SWF profile, HTTP configuration, backup/restore and conflict tests passed\n";
}
