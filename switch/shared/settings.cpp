#include "settings.hpp"

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "third_party/json.hpp"
#include "routing.hpp"
#include "files.hpp"

namespace app {

const char* kBaseDir = "sdmc:/switch/localbox";
const char* kClientsDir = "sdmc:/localbox";

std::string path(const std::string& relative) { return std::string(kBaseDir) + "/" + relative; }

bool exists(const std::string& file) {
    struct stat info{};
    return ::stat(file.c_str(), &info) == 0;
}

bool makeDirs(const std::string& dir) {
    std::string partial;
    size_t start = dir.find(":/") != std::string::npos ? dir.find(":/") + 2 : 0;
    partial = dir.substr(0, start);
    for (size_t i = start; i <= dir.size(); i++) {
        if (i == dir.size() || dir[i] == '/') {
            if (!partial.empty() && partial.back() != '/' && !exists(partial) && ::mkdir(partial.c_str(), 0755) != 0) return false;
        }
        if (i < dir.size()) partial += dir[i];
    }
    return exists(dir);
}

bool removeTree(const std::string& dir) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return ::unlink(dir.c_str()) == 0 || !exists(dir);
    while (dirent* entry = ::readdir(d)) {
        if (!std::strcmp(entry->d_name, ".") || !std::strcmp(entry->d_name, "..")) continue;
        std::string child = dir + "/" + entry->d_name;
        struct stat info{};
        if (::stat(child.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) removeTree(child);
        else ::unlink(child.c_str());
    }
    ::closedir(d);
    return ::rmdir(dir.c_str()) == 0;
}

std::string clientPath(const std::string& folder) { return std::string(kClientsDir) + "/" + folder; }

namespace {

bool isDir(const std::string& p) {
    struct stat info{};
    return ::stat(p.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool isClient(const std::string& dir) { return exists(dir + "/index.html") && isDir(dir + "/main"); }

}  // namespace

std::string findClient(const std::string& folder) {
    std::string dir = clientPath(folder);
    if (isClient(dir)) return dir;
    std::string found;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (dirent* entry = ::readdir(d)) {
            if (entry->d_name[0] == '.') continue;
            std::string child = dir + "/" + entry->d_name;
            if (!isClient(child)) continue;
            if (!found.empty()) { found.clear(); break; }   // two candidates: ambiguous
            found = child;
        }
        ::closedir(d);
    }
    return found;
}

bool downloadedClient(const std::string& dir) { return exists(dir + "/.localbox-release.json") || exists(dir + "/.localbox-download"); }

void prepareClientsDir() {
    makeDirs(kClientsDir);
    // Clients of earlier test builds lived next to the settings.
    for (const char* folder : {"client", "client-ru"}) {
        std::string old = path(folder), now = clientPath(folder);
        if (isDir(old) && !exists(now)) ::rename(old.c_str(), now.c_str());
    }
    std::string note = clientPath("README.txt");
    if (!exists(note)) {
        if (FILE* f = std::fopen(note.c_str(), "wb")) {
            const char* text =
                "LocalBox: web clients for phones.\r\n"
                "\r\n"
                "client-ru  - Russian client, client - English client.\r\n"
                "LocalBox downloads them here, or copy them from the LocalBox folder on a PC:\r\n"
                "each folder must contain index.html and the main folder.\r\n"
                "A client-ru.zip or client.zip placed here is unpacked by \"Download web client\" without internet.\r\n"
                "\r\n"
                "LocalBox: веб-клиенты для телефонов.\r\n"
                "client-ru - русский клиент, client - английский.\r\n"
                "LocalBox скачивает их сюда, или скопируйте их из папки LocalBox на ПК:\r\n"
                "в каждой папке должны быть index.html и папка main.\r\n"
                "Архив client-ru.zip или client.zip здесь распакуется кнопкой \"Скачать веб-клиент\" без интернета.\r\n";
            std::fwrite(text, 1, std::strlen(text), f);
            std::fclose(f);
        }
    }
}

ClientChoice chooseClient(const std::string& preferred) {
    std::string ru = findClient("client-ru"), en = findClient("client");
    ClientChoice choice;
    if (preferred == "ru" && !ru.empty()) choice.selected = ru;
    else if (!en.empty()) choice.selected = en;
    else choice.selected = ru;   // only the Russian one is there: better than nothing
    for (auto& other : {ru, en}) if (!other.empty() && other != choice.selected) choice.fallbacks.push_back(other);
    if (choice.selected.empty()) choice.selected = clientPath("client");   // none yet: the server says so
    return choice;
}

void Settings::load() {
    FILE* f = std::fopen(path("settings.json").c_str(), "rb");
    if (!f) f = std::fopen(path("settings.json.bak").c_str(), "rb");
    if (!f) return;
    std::string text;
    char buffer[4096];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, n);
    std::fclose(f);
    auto data = nlohmann::json::parse(text, nullptr, false);
    if (!data.is_object()) return;
    auto pick = [&](const char* key, std::string& value, std::initializer_list<const char*> allowed) {
        if (!data.contains(key) || !data[key].is_string()) return;
        std::string v = data[key].get<std::string>();
        for (const char* a : allowed) if (v == a) value = v;
    };
    pick("language", language, {"ru", "en"});
    pick("client", client, {"ru", "en"});
    pick("tts", tts, {"silent", "rhvoice"});
    pick("voice", voice, {"elena"});
    pick("theme", theme, {"system", "light", "dark"});
    pick("serverMode", serverMode, {"local", "remote", "official"});
    if (data.contains("serverEnabled") && data["serverEnabled"].is_boolean()) serverEnabled = data["serverEnabled"].get<bool>();
    if (data.contains("pcTls") && data["pcTls"].is_boolean()) pcTls = data["pcTls"].get<bool>();
    if (data.contains("remoteServer") && data["remoteServer"].is_string()) {
        auto address = data["remoteServer"].get<std::string>();
        if (validServerAddress(address)) remoteServer = address;
    }
    if (data.contains("port") && data["port"].is_number_integer()) {
        int p = data["port"].get<int>();
        if (p == 80 || p == 8080) port = p;
    }
}

bool Settings::save() const {
    if (!makeDirs(kBaseDir)) return false;
    if (serverMode == "remote" && !validServerAddress(remoteServer)) return false;
    nlohmann::json data = {{"language", language}, {"client", client}, {"tts", tts}, {"voice", voice}, {"port", port},
                           {"theme", theme}, {"serverMode", serverMode}, {"remoteServer", remoteServer}, {"pcTls", pcTls}, {"serverEnabled", serverEnabled}};
    std::string text = data.dump(2);
    std::string target = path("settings.json"), temporary = target + ".tmp";
    FILE* f = std::fopen(temporary.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok) return false;
    return replaceFile(temporary, target);
}

}  // namespace app
