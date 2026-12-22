// Shared connection control for the launcher and Tesla overlay.
#include "games.hpp"
#include "ids.hpp"
#include "modules.hpp"
#include "patches.hpp"
#include "routing.hpp"
#include "version.hpp"
#include "third_party/json.hpp"
#include <chrono>
#include <cstdio>
#include <ctime>
#include <switch.h>
#include <thread>

namespace app {
bool atmosphereVersion(unsigned version[3]) {
    u64 value = 0;
    // Exosphère's own config item 65000: the Atmosphère version, major.minor.micro in the top bytes.
    if (R_FAILED(splInitialize()))
        return false;
    Result rc = splGetConfig(static_cast<SplConfigItem>(65000), &value);
    splExit();
    if (R_FAILED(rc))
        return false;
    version[0] = unsigned((value >> 56) & 0xff);
    version[1] = unsigned((value >> 48) & 0xff);
    version[2] = unsigned((value >> 40) & 0xff);
    return true;
}

namespace {
// What the server reported at its last start (it writes the file; no network needed to read it).
nlohmann::json serverStatus() {
    std::string text;
    if (FILE *f = std::fopen(kServerStatus, "rb")) {
        char buffer[4096];
        size_t n;
        while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0 && text.size() < 65536)
            text.append(buffer, n);
        std::fclose(f);
    }
    auto status = nlohmann::json::parse(text, nullptr, false);
    return status.is_object() ? status : nlohmann::json();
}

void controlLog(const std::string &message) {
    if (FILE *file = std::fopen(kServerControlLog, "ab")) {
        std::time_t now = std::time(nullptr);
        std::tm parts{}; localtime_r(&now, &parts);
        char stamp[16]; std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &parts);
        std::fprintf(file, "%s %s\n", stamp, message.c_str());
        std::fclose(file);
    }
}

bool listensOn(const nlohmann::json &status, const char *key, int port) {
    if (!status.contains(key) || !status[key].is_array())
        return false;
    for (auto &p : status[key])
        if (p.is_number_integer() && p.get<int>() == port)
            return true;
    return false;
}

} // namespace

bool serverListening() {
    auto status = serverStatus();
    return moduleRunning(kServerModule) && status.is_object() && status.value("running", false);
}

bool controlServer(Settings settings, const Progress &progress, std::string &error) {
    const bool enabled = settings.serverMode == "local" && settings.serverEnabled;
    // An old module cannot acknowledge a graceful pause. Never fall back to killing it.
    if (moduleRunning(kServerModule)) {
        auto status = serverStatus();
        if (!status.is_object() || status.value("version", std::string()) != LOCALBOX_VERSION) {
            error = "работает другая версия сервера. Откройте LocalBox для установки обновления и перезагрузите консоль";
            return false;
        }
    }
    if (!settings.save()) { error = "не удалось сохранить команду сервера"; return false; }
    controlLog(std::string("Команда без изменения патчей: ") + (enabled ? "включить сервер" : "остановить сервер") +
               ", режим=" + settings.serverMode);
    if (!enabled && !moduleRunning(kServerModule)) return true;
    if (enabled) {
        progress("Запускаю сервер…");
        if (!moduleRunning(kServerModule)) std::remove(kServerStatus);
        if (!startModule(kServerModule, error)) return false;
    } else progress("Закрываю соединения сервера…");
    for (int i = 0; i < 100; ++i) {
        auto status = serverStatus();
        if (status.is_object() && status.value("version", std::string()) == LOCALBOX_VERSION) {
            if (!enabled && status.value("paused", false) && !status.value("running", false)) return true;
            if (enabled && status.value("running", false)) {
                if (!listensOn(status, "ports", 80)) { error = "сервер не открыл HTTP:80; см. server.log"; return false; }
                if (status.contains("loopback") && !status["loopback"].value("80", true)) { error = "сервер недоступен на 127.0.0.1:80"; return false; }
                return true;
            }
            if (enabled && status.contains("error") && status["error"].is_string()) {
                error = status["error"].get<std::string>(); return false;
            }
        }
        if (!moduleRunning(kServerModule)) { error = "процесс сервера завершился; см. server.log"; return false; }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    error = "сервер не подтвердил команду за 10 секунд; см. server.log";
    return false;
}

bool disableConnection(std::string &error) {
    if (!gameFilesWritable(error)) return false;
    if (!updateInstalledPatches("", true, error)) return false;
    if (!setHosts(false, error)) return false;
    if (!reloadHosts()) { error = "перезагрузите консоль для сброса старых DNS-правил"; return false; }
    Settings settings;
    settings.load();
    settings.serverMode = "official";
    settings.serverEnabled = false;
    return controlServer(settings, [](const std::string&) {}, error);
}

bool applyConnection(const Settings &settings, const Progress &progress, std::string &error) {
    if (settings.serverMode == "official")
        return disableConnection(error);
    if (moduleRunning(kSslTrustModule)) {
        error = "работает старый SSL-модуль LocalBox. Перезагрузите консоль перед применением патча";
        return false;
    }
    if (settings.serverMode != "local" && settings.serverMode != "remote") {
        error = "неизвестный режим сервера";
        return false;
    }
    const bool remote = settings.serverMode == "remote";
    if (remote && !validServerAddress(settings.remoteServer)) {
        error = "укажите IPv4 сервера без порта";
        return false;
    }
    if (!gameFilesWritable(error)) return false;
    if (!controlServer(settings, progress, error)) return false;
    progress("Обновляю адрес в патчах игр…");
    if (!updateInstalledPatches(remote ? settings.remoteServer : "127.0.0.1", false, error))
        return false;
    // Remove legacy DNS routing. Games now use their own patched configuration.
    if (!setHosts(false, error))
        return false;
    if (!reloadHosts()) {
        error = "не удалось сбросить старые DNS-правила; перезагрузите консоль";
        return false;
    }
    return true;
}
} // namespace app
