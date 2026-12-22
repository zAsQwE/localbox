#include "games.hpp"

#include <switch.h>


#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <memory>
#include <thread>

#include "ids.hpp"
#include "modules.hpp"
#include "patches.hpp"
#include "settings.hpp"
#include "third_party/json.hpp"

namespace app {

namespace {

bool looksLikeJackbox(const std::string& name) {
    std::string lower = name;
    for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    return lower.find("jackbox") != std::string::npos;
}

std::string text(const char* s, size_t max) { return std::string(s, strnlen(s, max)); }

}  // namespace

GameList::~GameList() {
    stop();
}

void GameList::stop() {
    stop_ = true;
    if (thread_) { if (thread_->joinable()) thread_->join(); delete thread_; thread_ = nullptr; }
}

void GameList::refresh() {
    if (loading_) return;
    if (thread_) { if (thread_->joinable()) thread_->join(); delete thread_; thread_ = nullptr; }
    { std::lock_guard<std::mutex> lock(mu_); error_.clear(); }
    loading_ = true;
    thread_ = new std::thread([this] { scan(); loading_ = false; });
}

std::shared_ptr<const std::vector<Game>> GameList::games() {
    std::lock_guard<std::mutex> lock(mu_);
    return games_;
}

std::string GameList::error() {
    std::lock_guard<std::mutex> lock(mu_);
    return error_;
}

void GameList::scan() {
    std::vector<NsApplicationRecord> records(64);
    std::vector<Game> found;
    auto control = std::make_unique<NsApplicationControlData>();
    s32 offset = 0;
    while (!stop_) {
        s32 count = 0;
        Result rc = nsListApplicationRecord(records.data(), s32(records.size()), offset, &count);
        if (R_FAILED(rc)) {
            char message[128];
            std::snprintf(message, sizeof(message), "Не удалось прочитать список игр (2%03u-%04u). Запустите через title takeover.", R_MODULE(rc), R_DESCRIPTION(rc));
            std::lock_guard<std::mutex> lock(mu_);
            error_ = message;
            break;
        }
        if (count <= 0) break;
        offset += count;
        for (s32 i = 0; i < count && !stop_; i++) {
            u64 id = records[size_t(i)].application_id;
            const JackboxTitle* title = findJackboxTitle(id);
            bool installed = false;
            if (R_SUCCEEDED(nsIsAnyApplicationEntityInstalled(id, &installed)) && !installed) continue;
            u64 size = 0;
            bool haveControl = R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, id, control.get(), sizeof(*control), &size)) &&
                               size >= sizeof(NacpStruct);
            std::string name;
            if (haveControl) {
                NacpLanguageEntry* entry = nullptr;
                if (R_SUCCEEDED(nacpGetLanguageEntry(&control->nacp, &entry)) && entry) name = text(entry->name, sizeof(entry->name));
            }
            if (!title && !looksLikeJackbox(name)) continue;
            Game game;
            game.id = id;
            game.known = title != nullptr;
            game.protocol = title ? title->protocol : Protocol::Unknown;
            game.name = !name.empty() ? name : title ? title->name : "Jackbox";
            if (haveControl && size > sizeof(NacpStruct))
                game.icon.assign(control->icon, control->icon + std::min<u64>(size - sizeof(NacpStruct), sizeof(control->icon)));
            found.push_back(std::move(game));
            std::lock_guard<std::mutex> lock(mu_);
            games_ = std::make_shared<const std::vector<Game>>(found); // tiles appear as they are read
        }
        if (count < s32(records.size())) break;
    }
    // Newest packs first, like the order they usually get played in; then by name.
    std::stable_sort(found.begin(), found.end(), [](const Game& a, const Game& b) {
        if ((a.protocol == Protocol::Ecast) != (b.protocol == Protocol::Ecast)) return a.protocol == Protocol::Ecast;
        return a.name > b.name;
    });
    std::lock_guard<std::mutex> lock(mu_);
    games_ = std::make_shared<const std::vector<Game>>(std::move(found));
}

namespace {

bool launch(const Game& game, std::string& error) {
    Result rc = appletRequestLaunchApplication(game.id, nullptr);
    if (R_FAILED(rc)) {
        char text[96];
        std::snprintf(text, sizeof(text), "система не запустила игру (2%03u-%04u)", R_MODULE(rc), R_DESCRIPTION(rc));
        error = text;
        return false;
    }
    return true;
}

}  // namespace

bool playWithLocalBox(const Game& game, const Progress& progress, std::string& error) {
    Settings settings;
    settings.load();
    if (settings.serverMode == "official") {
        settings.serverMode = "local";
        if (!settings.save()) { error = "не удалось сохранить локальный режим"; return false; }
    }
    settings.serverEnabled = true;
    if (game.protocol != Protocol::Ecast) {
        error = "поддержка LocalBox для этой игры ещё не проверена; доступен запуск онлайн (X)";
        return false;
    }
    if (!installModule(kServerModule, error)) return false;
    if (!applyConnection(settings, progress, error)) return false;
    if (!patchInstalledGame(game, settings, progress, error)) return false;
    progress("Запускаю " + game.name + "…");
    return launch(game, error);
}

bool playOnline(const Game& game, const Progress& progress, std::string& error) {
    progress("Возвращаю обычные серверы Jackbox…");
    if (!disableConnection(error)) return false;
    Settings settings;
    settings.load();
    settings.serverMode = "official";
    if (!settings.save()) { error = "не удалось сохранить режим сервера"; return false; }
    progress("Запускаю " + game.name + "…");
    return launch(game, error);
}

}  // namespace app
