// Host tests for SD settings, routing and preserving an existing Tesla setup.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "settings.hpp"
#include "routing.hpp"
#include "tesla_config.hpp"
#include "files.hpp"

#define REQUIRE(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (false)

int main() {
    for (const auto* ip : {"192.168.1.50", "10.0.0.1", "127.0.0.1", "223.255.255.254"}) REQUIRE(app::validServerAddress(ip));
    for (const auto* ip : {"", "1.2.3", "1.2.3.4.5", "256.1.2.3", "01.2.3.4", "0.0.0.0", "224.1.1.1", "255.255.255.255",
                          "http://192.168.1.50", "192.168.1.50:443", "192.168.1.50\n1.2.3.4 other", " 192.168.1.50", "1..2.3", "1.2.3.-1"})
        REQUIRE(!app::validServerAddress(ip));
    const std::string original = "# user config\n1.2.3.4 example.org\n";
    auto hosts = app::localBoxHosts(original, "127.0.0.1");
    REQUIRE(hosts.find("127.0.0.1 ecast.jackboxgames.com\n") != std::string::npos);
    auto remote = app::localBoxHosts(hosts, "192.168.1.50");
    REQUIRE(remote.find("127.0.0.1") == std::string::npos);
    REQUIRE(remote.find("192.168.1.50 ecast.jackboxgames.com\n") != std::string::npos);
    REQUIRE(app::localBoxHosts(remote, "") == original);
    REQUIRE(app::localBoxHosts(hosts, "127.0.0.1") == hosts);
    REQUIRE(app::withoutLocalBoxHosts(hosts + hosts) == original + original);

    const std::string ini = "# user's Tesla config\n[tesla]\nkey_combo = L+DOWN+RS\nfoo=bar\n[other]\nkey_combo=X\nvalue=unchanged\n";
    auto updated = app::teslaComboConfig(ini);
    REQUIRE(updated.find("L+DOWN+RS") == std::string::npos);
    REQUIRE(updated.find("key_combo=MINUS+PLUS\n") != std::string::npos);
    REQUIRE(updated.find("foo=bar\n[other]\nkey_combo=X\nvalue=unchanged\n") != std::string::npos);
    REQUIRE(app::teslaComboConfig(updated) == updated);
    REQUIRE(app::teslaComboConfig("[other]\na=b\n").find("[tesla]\nkey_combo=MINUS+PLUS\n") != std::string::npos);
    REQUIRE(app::teslaComboConfig("[tesla]\nfoo=bar\n[other]\nx=y\n").find("foo=bar\nkey_combo=MINUS+PLUS\n[other]") != std::string::npos);

    char pattern[] = "/tmp/localbox-settings-XXXXXX";
    char* root = mkdtemp(pattern);
    REQUIRE(root);
    struct Cleanup { const char* dir; ~Cleanup() { std::filesystem::remove_all(dir); } } cleanup{root};
    app::kBaseDir = root;
    app::Settings saved;
    saved.theme = "light";
    saved.pcTls = true;
    saved.serverEnabled = false;
    saved.serverMode = "remote";
    saved.remoteServer = "192.168.1.50";
    REQUIRE(saved.save());
    saved.theme = "dark";
    REQUIRE(saved.save()); // Replace an existing settings file.
    app::Settings loaded;
    loaded.load();
    REQUIRE(!loaded.serverEnabled && loaded.pcTls && loaded.theme == "dark" && loaded.serverMode == "remote" && loaded.remoteServer == saved.remoteServer);
    saved.remoteServer = "192.168.1.50\n8.8.8.8 malicious";
    REQUIRE(!saved.save());
    loaded.load();
    REQUIRE(loaded.remoteServer == "192.168.1.50");
    std::filesystem::rename(app::path("settings.json"), app::path("settings.json.bak"));
    app::Settings recovered;
    recovered.load();
    REQUIRE(recovered.theme == "dark");
    REQUIRE(!app::replaceFile(app::path("missing.tmp"), app::path("settings.json.bak")));
    REQUIRE(std::filesystem::exists(app::path("settings.json.bak")));
    { std::ofstream out(app::path("settings.json")); out << R"({"theme":{},"serverMode":false,"remoteServer":[],"port":"invalid"})"; }
    app::Settings malformed;
    malformed.load();
    REQUIRE(malformed.theme == "system" && malformed.serverMode == "local" && malformed.port == 80);
    std::cout << "Settings, routing and Tesla configuration passed\n";
}
