// LocalBox Switch catalogue: installed Jackbox games, system-aware themes,
// background server control and a companion Tesla overlay.
#include <switch.h>

#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <curl/curl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "download.hpp"
#include "games.hpp"
#include "ids.hpp"
#include "modules.hpp"
#include "patches.hpp"
#include "routing.hpp"
#include "settings.hpp"
#include "third_party/json.hpp"
#include "version.hpp"

namespace {

using json = nlohmann::json;

const int W = 1280, H = 720;
SDL_Color kBack, kTileColor, kText, kMuted, kAccent, kGood, kBad, kLine, kPanel, kDark;
bool systemThemeAvailable = false;


app::Settings settings;
app::DownloadState download;
app::GameList gameList;
std::thread downloadThread;

std::mutex logMu;
std::deque<std::string> logLines;
void log(const std::string& line) {
    std::lock_guard<std::mutex> lock(logMu);
    logLines.push_back(line);
    while (logLines.size() > 6) logLines.pop_front();
}

const char* tr(const char* ru, const char* en) { return settings.language == "en" ? en : ru; }

void updateTheme() {
    static Uint32 last = 0;
    if (last && SDL_GetTicks() - last < 1500) return;
    last = SDL_GetTicks();
    ColorSetId theme = ColorSetId_Dark;
    if (systemThemeAvailable) setsysGetColorSetId(&theme);
    bool light = settings.theme == "light" || (settings.theme == "system" && theme == ColorSetId_Light);
    kBack = light ? SDL_Color{242, 242, 242, 255} : SDL_Color{32, 32, 32, 255};
    kPanel = light ? SDL_Color{255, 255, 255, 255} : SDL_Color{40, 40, 40, 255};
    kTileColor = light ? SDL_Color{224, 224, 224, 255} : SDL_Color{52, 52, 52, 255};
    kText = light ? SDL_Color{32, 35, 39, 255} : SDL_Color{240, 242, 245, 255};
    kMuted = light ? SDL_Color{90, 96, 104, 255} : SDL_Color{166, 174, 184, 255};
    kLine = light ? SDL_Color{200, 204, 210, 255} : SDL_Color{62, 67, 74, 255};
    kAccent = light ? SDL_Color{0, 92, 175, 255} : SDL_Color{80, 175, 235, 255};
    kGood = light ? SDL_Color{16, 120, 83, 255} : SDL_Color{80, 220, 140, 255};
    kBad = light ? SDL_Color{186, 40, 38, 255} : SDL_Color{255, 110, 100, 255};
    kDark = kBack;
}

// ---------------- drawing ----------------

SDL_Renderer* renderer = nullptr;
std::map<int, TTF_Font*> fonts;
struct Cached { SDL_Texture* texture; int w, h; };
std::map<std::string, Cached> textCache;
std::map<unsigned long long, SDL_Texture*> icons;

TTF_Font* font(int size) {
    auto it = fonts.find(size);
    if (it != fonts.end()) return it->second;
    TTF_Font* f = TTF_OpenFont("romfs:/fonts/NotoSans-Regular.ttf", size);
    fonts[size] = f;
    return f;
}

int textWidth(const std::string& s, int size) {
    int w = 0, h = 0;
    TTF_SizeUTF8(font(size), s.c_str(), &w, &h);
    return w;
}

enum Align { Left, Center, Right };
int text(const std::string& s, int x, int y, int size, SDL_Color color, Align align = Left) {
    if (s.empty()) return 0;
    std::string key = std::to_string(size) + "|" + std::to_string(color.r) + "," + std::to_string(color.g) + "," + std::to_string(color.b) + "," +
                      std::to_string(color.a) + "|" + s;
    auto it = textCache.find(key);
    if (it == textCache.end()) {
        if (textCache.size() > 500) { for (auto& c : textCache) SDL_DestroyTexture(c.second.texture); textCache.clear(); }
        SDL_Surface* surface = TTF_RenderUTF8_Blended(font(size), s.c_str(), color);
        if (!surface) return 0;
        SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_SetTextureAlphaMod(texture, color.a);
        Cached c{texture, surface->w, surface->h};
        SDL_FreeSurface(surface);
        it = textCache.emplace(key, c).first;
    }
    int left = align == Center ? x - it->second.w / 2 : align == Right ? x - it->second.w : x;
    SDL_Rect r{left, y, it->second.w, it->second.h};
    SDL_RenderCopy(renderer, it->second.texture, nullptr, &r);
    return it->second.w;
}

// Text cut with "…" to fit `width` (whole UTF-8 characters only).
std::string fit(const std::string& s, int size, int width) {
    if (textWidth(s, size) <= width) return s;
    std::string cut = s;
    while (!cut.empty() && textWidth(cut + "…", size) > width) {
        cut.pop_back();
        while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80) cut.pop_back();
        if (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0xC0) cut.pop_back();
    }
    return cut + "…";
}

void color(SDL_Color c) { SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a); }

void box(int x, int y, int w, int h, SDL_Color c) {
    color(c);
    SDL_Rect r{x, y, w, h};
    SDL_RenderFillRect(renderer, &r);
}

void disc(int cx, int cy, int radius, SDL_Color c) {
    color(c);
    for (int dy = -radius; dy <= radius; dy++) {
        int dx = int(std::sqrt(double(radius * radius - dy * dy)));
        SDL_RenderDrawLine(renderer, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

void roundBox(int x, int y, int w, int h, int r, SDL_Color c) {
    box(x + r, y, w - 2 * r, h, c);
    box(x, y + r, r, h - 2 * r, c);
    box(x + w - r, y + r, r, h - 2 * r, c);
    disc(x + r, y + r, r, c);
    disc(x + w - r - 1, y + r, r, c);
    disc(x + r, y + h - r - 1, r, c);
    disc(x + w - r - 1, y + h - r - 1, r, c);
}

void frame(int x, int y, int w, int h, int t, SDL_Color c) {
    box(x, y, w, t, c);
    box(x, y + h - t, w, t, c);
    box(x, y, t, h, c);
    box(x + w - t, y, t, h, c);
}

// The selection outline gently pulses.
SDL_Color pulse() { return kAccent; }

SDL_Texture* iconFor(const app::Game& game) {
    auto it = icons.find(game.id);
    if (it != icons.end()) return it->second;
    SDL_Texture* texture = nullptr;
    if (!game.icon.empty()) {
        SDL_RWops* rw = SDL_RWFromConstMem(game.icon.data(), int(game.icon.size()));
        if (SDL_Surface* surface = IMG_Load_RW(rw, 1)) {
            texture = SDL_CreateTextureFromSurface(renderer, surface);
            SDL_FreeSurface(surface);
        }
    }
    icons[game.id] = texture;
    return texture;
}

// ---------------- state ----------------

std::mutex statusMu;
json status = json::object();
bool serverUp = false;
std::thread statusThread;
std::atomic<bool> quitting{false};

size_t collect(char* data, size_t size, size_t count, void* out) {
    static_cast<std::string*>(out)->append(data, size * count);
    return size * count;
}

json readStatusFile() {
    std::string text;
    if (FILE* f = std::fopen(app::kServerStatus, "rb")) {
        char buffer[4096];
        size_t n;
        while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0 && text.size() < 65536) text.append(buffer, n);
        std::fclose(f);
    }
    json data = json::parse(text, nullptr, false);
    return data.is_object() ? data : json::object();
}

void pollStatus() {
    while (!quitting) {
        bool up = app::moduleRunning(app::kServerModule);
        // Address and ports come from the file the server writes; rooms from the server itself.
        json fresh = up ? readStatusFile() : json::object();
        if (up && fresh.value("running", false)) {
            std::string body;
            CURL* curl = curl_easy_init();
            std::string url = "http://127.0.0.1:38202/localbox/status";
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 800L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
            if (curl_easy_perform(curl) == CURLE_OK) {
                json live = json::parse(body, nullptr, false);
                if (live.is_object() && live.contains("rooms")) fresh["rooms"] = live["rooms"];
            }
            curl_easy_cleanup(curl);
        }
        {
            std::lock_guard<std::mutex> lock(statusMu);
            status = fresh;
            serverUp = up;
        }
        for (int i = 0; i < 15 && !quitting; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

std::deque<std::string> tail(const char* file, size_t lines) {
    std::deque<std::string> out;
    FILE* f = std::fopen(file, "rb");
    if (!f) return out;
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    long from = size > 6144 ? size - 6144 : 0;
    std::fseek(f, from, SEEK_SET);
    std::string data(size_t(size - from), '\0');
    data.resize(std::fread(&data[0], 1, data.size(), f));
    std::fclose(f);
    size_t start = from > 0 ? data.find('\n') + 1 : 0;
    while (start < data.size()) {
        size_t end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
        while (out.size() > lines) out.pop_front();
        start = end + 1;
    }
    return out;
}

std::string clientState(const std::string& folder) {
    std::string dir = app::findClient(folder);
    if (dir.empty()) return tr("не найден", "not found");
    return app::downloadedClient(dir) ? tr("скачан", "downloaded") : tr("свой", "own copy");
}

void changed() {
    if (!settings.save()) log(tr("Не удалось сохранить настройки на SD-карту", "Could not save settings to the SD card"));
}

void startDownload() {
    if (downloadThread.joinable()) {
        std::lock_guard<std::mutex> lock(download.mu);
        if (download.running) return;
    }
    if (downloadThread.joinable()) downloadThread.join();
    bool russian = settings.client == "ru";
    downloadThread = std::thread([russian] { app::downloadClients(russian, true, download); });
}

void changeConnection(app::Settings target, bool runtimeOnly = false);
void toggleServer() {
    auto target = settings;
    target.serverMode = "local";
    target.serverEnabled = !app::serverListening();
    changeConnection(target, true);
}

// ---- starting a game (in the background; the screen shows the progress) ----
std::mutex playMu;
std::string playStage, playError;
std::atomic<bool> playing{false}, launched{false}, reloadSettings{false};
std::thread playThread;

void play(const app::Game& game, bool withLocalBox) {
    if (playing) return;
    if (playThread.joinable()) playThread.join();
    playing = true;
    { std::lock_guard<std::mutex> lock(playMu); playStage.clear(); playError.clear(); }
    playThread = std::thread([game, withLocalBox] {
        auto progress = [](const std::string& stage) { std::lock_guard<std::mutex> lock(playMu); playStage = stage; };
        std::string error;
        bool ok = withLocalBox ? app::playWithLocalBox(game, progress, error) : app::playOnline(game, progress, error);
        { std::lock_guard<std::mutex> lock(playMu); playError = ok ? "" : error; }
        if (ok) launched = true;   // the system starts the game once this program closes
        playing = false;
    });
}

void changeConnection(app::Settings target, bool runtimeOnly) {
    if (target.serverMode == "official") target.serverEnabled = false;
    if (playing) return;
    if (playThread.joinable()) playThread.join();
    playing = true;
    { std::lock_guard<std::mutex> lock(playMu); playStage.clear(); playError.clear(); }
    playThread = std::thread([target, runtimeOnly] {
        std::string error;
        auto progress = [](const std::string& stage) { std::lock_guard<std::mutex> lock(playMu); playStage = stage; };
        bool ok = runtimeOnly ? app::controlServer(target, progress, error) : app::applyConnection(target, progress, error);
        if (ok && !target.save()) { ok = false; error = "подключение изменено, но настройки не удалось сохранить"; }
        if (ok) { reloadSettings = true; log("Сервер изменён. Пересоздайте комнату или перезапустите игру."); }
        { std::lock_guard<std::mutex> lock(playMu); playError = ok ? "" : error; }
        playing = false;
    });
}
void editRemoteServer() {
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) { log(tr("Клавиатура недоступна", "Keyboard unavailable")); return; }
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard, tr("IPv4 сервера · HTTP:80", "Server IPv4 · HTTP:80"));
    swkbdConfigSetInitialText(&keyboard, settings.remoteServer.c_str());
    swkbdConfigSetStringLenMax(&keyboard, 15);
    char address[64]{};
    Result rc = swkbdShow(&keyboard, address, sizeof(address));
    swkbdClose(&keyboard);
    if (R_FAILED(rc)) return;
    if (!app::validServerAddress(address)) { log(tr("Нужен IPv4 без порта, например 192.168.1.50", "Enter IPv4 without a port, e.g. 192.168.1.50")); return; }
    if (settings.serverMode == "remote") {
        auto target = settings;
        target.remoteServer = address;
        changeConnection(target);
    } else {
        settings.remoteServer = address;
        changed();
    }
}

bool showingError() {
    std::lock_guard<std::mutex> lock(playMu);
    return !playing && !playError.empty();
}

// ---------------- screens ----------------

enum class Screen { Home, Settings, Server, Download, Pc, Log };
Screen screen = Screen::Home;
enum class Row { Games, Buttons };
Row row = Row::Games;
int gameCursor = 0, buttonCursor = 0, menuCursor = 0;
int firstGridRow = 0;

const int kTile = 160, kGap = 16, kTilesY = 146, kTilesX = 32;
const int kColumns = 7, kGridStep = 224;
bool quitRequested = false;

struct Button { const char* ru; const char* en; std::function<void()> action; };

std::vector<Button> buttons() {
    bool up;
    { std::lock_guard<std::mutex> lock(statusMu); up = serverUp && status.value("running", false); }
    return {
        {up ? "Остановить сервер" : "Запустить сервер", up ? "Stop server" : "Start server", [] { toggleServer(); }},
        {"Веб-клиент", "Web client", [] { screen = Screen::Download; }},
        {"Игры на ПК", "Games on a PC", [] { screen = Screen::Pc; }},
        {"Журнал", "Log", [] { screen = Screen::Log; }},
        {"Настройки", "Settings", [] { screen = Screen::Settings; menuCursor = 0; }},
        {"Выход", "Exit", [] { quitRequested = true; }},
    };
}

int tileX(int i) { return kTilesX + (i % kColumns) * (kTile + kGap); }
int tileY(int i) { return kTilesY + (i / kColumns - firstGridRow) * kGridStep; }

struct Storage { s64 total = 0, free = 0; bool available = false; };
Storage systemStorage, sdStorage;
void refreshStorage() {
    systemStorage.available = R_SUCCEEDED(nsGetStorageSize(NcmStorageId_BuiltInUser, &systemStorage.total, &systemStorage.free));
    sdStorage.available = R_SUCCEEDED(nsGetStorageSize(NcmStorageId_SdCard, &sdStorage.total, &sdStorage.free));
}
void drawStorage(const char* title, int x, const Storage& storage) {
    text(title, x, 20, 15, kMuted);
    if (storage.available && storage.total > 0) {
        char value[48];
        std::snprintf(value, sizeof(value), "%.1f / %.1f GB", double(storage.free) / 1073741824.0, double(storage.total) / 1073741824.0);
        text(value, x, 43, 17, kText);
        box(x, 70, 184, 2, kLine);
        box(x, 70, int(184.0 * double(storage.total - storage.free) / double(storage.total)), 2, kMuted);
    } else text("—", x, 43, 17, kMuted);
}
void drawTopBar() {
    box(0, 0, W, 88, kPanel);
    text("LocalBox", 32, 24, 28, kText);
    text(tr("Меню", "Menu"), 193, 31, 19, kMuted);
    drawStorage(tr("Консоль · свободно", "Console · free"), 816, systemStorage);
    drawStorage(tr("microSD · свободно", "microSD · free"), 1048, sdStorage);
    box(0, 88, W, 1, kLine);
    text(tr("Игры", "Games"), 32, 106, 22, kText);
    std::string host, problem;
    int phonePort = settings.port;
    bool running;
    { std::lock_guard<std::mutex> lock(statusMu);
      running = serverUp && status.value("running", false);
      host = status.value("serverUrl", std::string());
      problem = status.value("error", std::string());
      if (status.contains("ports") && status["ports"].is_array()) {
          bool configured = false;
          for (const auto& port : status["ports"]) configured = configured || (port.is_number_integer() && port.get<int>() == settings.port);
          if (!configured) phonePort = 38202;
      }
    }
    std::string state;
    if (settings.serverMode == "remote") state = tr("Сервер: ", "Server: ") + settings.remoteServer;
    else if (settings.serverMode == "official") state = tr("Официальные серверы", "Official servers");
    else if (!problem.empty()) state = tr("Ошибка сервера: ", "Server error: ") + problem;
    else if (!settings.serverEnabled) state = tr("Сервер выключен", "Server off");
    else state = running ? std::string("http://") + host + (phonePort == 80 ? "" : ":" + std::to_string(phonePort)) : tr("Запуск сервера…", "Starting server…");
    text(fit(state, 18, 850), W - 32, 109, 18, kMuted, Right);
}
std::string shortGameName(const app::Game& game) {
    const std::string prefix = "The Jackbox Party Pack";
    if (game.name.compare(0, prefix.size(), prefix) == 0) {
        auto number = game.name.substr(prefix.size());
        return "Party Pack" + (number.empty() ? " 1" : number);
    }
    return game.name;
}
void drawTiles(const std::vector<app::Game>& games) {
    if (games.empty()) {
        text(gameList.loading() ? tr("Ищу установленные игры…", "Scanning installed games…") : tr("Игры Jackbox не найдены", "No Jackbox games found"),
             kTilesX, 230, 28, kText);
        auto error = gameList.error();
        text(fit(error.empty() ? tr("(Y) Повторить поиск", "(Y) Scan again") : error, 20, 950), kTilesX, 285, 20, kMuted);
        return;
    }
    int selectedRow = gameCursor / kColumns;
    if (selectedRow < firstGridRow) firstGridRow = selectedRow;
    if (selectedRow >= firstGridRow + 2) firstGridRow = selectedRow - 1;
    for (int i = 0; i < int(games.size()); ++i) {
        int x = tileX(i), y = tileY(i);
        if (y < kTilesY || y >= kTilesY + 2 * kGridStep) continue;
        const auto& game = games[size_t(i)];
        box(x, y, kTile, kTile, kTileColor);
        SDL_Rect r{x, y, kTile, kTile};
        if (auto* icon = iconFor(game)) SDL_RenderCopy(renderer, icon, nullptr, &r);
        else text("JACKBOX", x + kTile / 2, y + 62, 20, kMuted, Center);
        text(fit(shortGameName(game), 17, kTile), x, y + kTile + 6, 17, kText);

        if (row == Row::Games && i == gameCursor) frame(x - 4, y - 4, kTile + 8, kTile + 8, 3, kAccent);
    }
    text(std::to_string(games.size()) + tr(" игр", " games") + (gameList.loading() ? tr(" · поиск…", " · scanning…") : ""), kTilesX, 607, 17, kMuted);
}
void drawButtons() {
    if (row != Row::Buttons) return;
    box(0, 89, W, H - 89, SDL_Color{0, 0, 0, 110});
    box(0, 89, 264, H - 89, kPanel);
    box(263, 89, 1, H - 89, kLine);
    auto list = buttons();
    for (int i = 0; i < int(list.size()); ++i) {
        int y = 154 + i * 66;
        bool selected = i == buttonCursor;
        if (selected) { box(16, y - 8, 232, 52, kTileColor); box(16, y - 8, 3, 52, kAccent); }
        text(tr(list[size_t(i)].ru, list[size_t(i)].en), 32, y, 22, kText);
    }
    text("LocalBox " LOCALBOX_VERSION, 32, 603, 16, kMuted);
}
void drawBottomBar(const std::vector<app::Game>& games) {
    box(0, H - 80, W, 80, kPanel);
    box(0, H - 80, W, 1, kLine);
    std::string message;
    { std::lock_guard<std::mutex> lock(logMu); if (!logLines.empty()) message = logLines.back(); }
    if (row == Row::Games && !games.empty()) message = games[size_t(gameCursor)].name;
    text(fit(message, 21, 1200), 32, H - 73, 21, kText);
    text(tr("A  Патч и запуск    X  Онлайн    Y  Обновить    − +  Настройки", "A  Patch and launch    X  Online    Y  Refresh    − +  Settings"), 32, H - 35, 18, kMuted);
}

void drawPlaying() {
    box(0, 0, W, H, SDL_Color{0, 0, 0, 170});
    box(W / 2 - 400, H / 2 - 150, 800, 300, kPanel);
    frame(W / 2 - 400, H / 2 - 150, 800, 300, 1, kLine);
    std::string stage, error;
    { std::lock_guard<std::mutex> lock(playMu); stage = playStage; error = playError; }
    if (playing || launched) {
        text(fit(stage.empty() ? tr("Подготовка…", "Preparing…") : stage, 30, 700), W / 2, H / 2 - 44, 30, kText, Center);
        text(tr("Подготовка игры", "Preparing game"), W / 2 - 350, H / 2 - 118, 19, kMuted);
        box(W / 2 - 350, H / 2 + 40, 700, 2, kLine);
        return;
    }
    text(tr("Не удалось выполнить", "Could not complete"), W / 2, H / 2 - 126, 30, kBad, Center);
    // The reason, wrapped over up to five lines.
    std::vector<std::string> lines;
    std::string rest = error, word, line;
    for (size_t i = 0; i <= rest.size(); i++) {
        if (i == rest.size() || rest[i] == ' ') {
            std::string candidate = line.empty() ? word : line + " " + word;
            if (textWidth(candidate, 22) > 740 && !line.empty()) { lines.push_back(line); line = word; }
            else line = candidate;
            word.clear();
        } else word += rest[i];
    }
    if (!line.empty()) lines.push_back(line);
    for (size_t i = 0; i < lines.size() && i < 5; i++) text(lines[i], W / 2, H / 2 - 76 + int(i) * 30, 22, kText, Center);
    text(tr("(B) Закрыть", "(B) Close"), W / 2, H / 2 + 100, 24, kMuted, Center);
}

// ---- list screens ----
struct Item { std::string label, value; std::function<void()> action; };

std::vector<Item> settingsItems() {
    return {
        {tr("Язык программы", "Program language"), settings.language == "ru" ? "Русский" : "English",
         [] { settings.language = settings.language == "ru" ? "en" : "ru"; changed(); }},
        {tr("Тема", "Theme"), settings.theme == "system" ? tr("Как на консоли", "System") : settings.theme == "light" ? tr("Светлая", "Light") : tr("Тёмная", "Dark"),
         [] { settings.theme = settings.theme == "system" ? "light" : settings.theme == "light" ? "dark" : "system"; changed(); }},
        {tr("Сервер игры", "Game server"), settings.serverMode == "local" ? tr("На этой Switch", "This Switch") : settings.serverMode == "remote" ? tr("Свой сервер", "Custom server") : tr("Официальный", "Official"),
         [] { screen = Screen::Server; menuCursor = 0; }},
        {tr("IP своего сервера", "Custom server IP"), settings.remoteServer.empty() ? tr("Указать…", "Enter…") : settings.remoteServer, editRemoteServer},
        {tr("Клиент для телефонов", "Phone web client"), settings.client == "ru" ? "Русский" : "English",
         [] { settings.client = settings.client == "ru" ? "en" : "ru"; changed(); }},
        {tr("Порт для телефонов", "Phone web port"), std::to_string(settings.port),
         [] { settings.port = settings.port == 80 ? 8080 : 80; changed(); }},
    };
}

std::vector<Item> serverItems() {
    return {
        {tr("Сервер на этой Switch", "Server on this Switch"), tr("Локальный", "Local"),
         [] { auto target = settings; target.serverMode = "local"; changeConnection(target); }},
        {tr("Подключить свой сервер", "Connect custom server"), settings.remoteServer,
         [] { auto target = settings; target.serverMode = "remote"; changeConnection(target); }},
        {tr("Отключить LocalBox", "Disable LocalBox"), tr("Официальные серверы Jackbox", "Official Jackbox servers"),
         [] { auto target = settings; target.serverMode = "official"; changeConnection(target); }},
        {tr("HTTPS для игр на ПК", "HTTPS for PC games"), settings.pcTls ? tr("Вкл. · изменение перезапускает сервер", "On · changing restarts the server") : tr("Выкл.", "Off"),
         [] { settings.pcTls = !settings.pcTls; changed(); }},
    };
}

void drawHeader(const char* ru, const char* en) {
    text(tr(ru, en), 60, 36, 44, kText);
    box(30, 108, W - 60, 1, kLine);
}

void drawSettings() {
    if (screen == Screen::Server) drawHeader("Сервер игры", "Game server");
    else drawHeader("Настройки", "Settings");
    auto items = screen == Screen::Server ? serverItems() : settingsItems();
    for (size_t i = 0; i < items.size(); i++) {
        int top = 136 + int(i) * 70;
        box(60, top, W - 120, 62, kPanel);
        if (int(i) == menuCursor) frame(55, top - 5, W - 110, 72, 5, pulse());
        text(items[i].label, 84, top + 14, 26, kText);
        text(fit(items[i].value, 22, 560), W - 84, top + 18, 22, kAccent, Right);
    }
    text(tr("Свой сервер: IPv4 и HTTP на порту 80. Изменения применяются после перезапуска игры.",
            "Custom server: IPv4, HTTP port 80. Restart the game after changing servers."), 60, 585, 20, kMuted);
    text(tr("(A) Изменить    (B) Назад", "(A) Change    (B) Back"), W - 60, H - 54, 24, kText, Right);
}

void drawDownload() {
    drawHeader("Веб-клиент", "Web client");
    std::lock_guard<std::mutex> lock(download.mu);
    bool started = download.running || download.finished;
    text(std::string(tr("Русский — ", "Russian — ")) + clientState("client-ru") + tr(" · английский — ", " · English — ") + clientState("client"), 60, 136, 28, kText);
    text(tr("Клиенты лежат в папке localbox в корне SD-карты (client-ru и client).",
            "Clients live in the localbox folder at the root of the SD card (client-ru and client)."), 60, 196, 22, kMuted);
    text(tr("Без интернета: скопируйте туда эти папки с ПК или положите client-ru.zip / client.zip.",
            "Offline: copy those folders there from a PC, or put client-ru.zip / client.zip there."), 60, 228, 22, kMuted);
    text(tr("Свои папки LocalBox не перезаписывает. Сервер подхватит клиент сам.",
            "LocalBox never overwrites your folders. The server picks the client up by itself."), 60, 260, 22, kMuted);
    if (started) {
        text(download.stage.empty() ? tr("Подготовка…", "Preparing…") : fit(download.stage, 26, W - 120), 60, 330, 26,
             download.finished && !download.ok ? kBad : kText);
        if (download.total > 0) {
            roundBox(60, 380, W - 120, 24, 12, kPanel);
            int w = int(double(W - 120) * double(download.now) / double(download.total));
            if (w > 24) roundBox(60, 380, w, 24, 12, kAccent);
            text(std::to_string(download.now / 1048576) + " / " + std::to_string(download.total / 1048576) + tr(" МБ", " MB"), 60, 414, 22, kMuted);
        } else if (download.now > 0) {
            text(std::to_string(download.now / 1048576) + tr(" МБ скачано", " MB downloaded"), 60, 414, 22, kMuted);
        }
    }
    text(download.running ? tr("(B) Отменить", "(B) Cancel") : tr("(A) Скачать / распаковать    (B) Назад", "(A) Download / unpack    (B) Back"),
         W - 60, H - 54, 24, kText, Right);
}

void drawPc() {
    drawHeader("Игры на ПК", "Games on a PC");
    std::string host;
    { std::lock_guard<std::mutex> lock(statusMu); host = status.value("serverUrl", std::string()); }
    text(tr("Игры Jackbox на компьютере тоже могут играть на этой консоли:", "Jackbox games on a PC can use this console too:"), 60, 136, 26, kText);
    text(tr("строка запуска Steam:", "Steam launch options:"), 60, 192, 22, kMuted);
    text("-jbg.config serverUrl=" + (host.empty() ? std::string(tr("IP_SWITCH (включите сервер)", "SWITCH_IP (turn the server on)")) : host), 60, 224, 30, kAccent);
    text(tr("На Linux — полная строка из лаунчера LocalBox с этим IP.", "On Linux — the full line from the LocalBox launcher with this IP."), 60, 276, 22, kMuted);
    text(tr("ПК должен доверять сертификату консоли. Проще всего — скопировать с ПК из папки certs LocalBox",
            "The PC must trust the console's certificate. Simplest: copy from the PC's LocalBox certs folder"), 60, 336, 22, kMuted);
    text(tr("localbox-ca.pem и localbox-ca-key.pem в /switch/localbox/certs/ (при выключенном сервере).",
            "localbox-ca.pem and localbox-ca-key.pem to /switch/localbox/certs/ (with the server off)."), 60, 368, 22, kMuted);
    text(tr("Без них консоль сделала свой CA — ему доверяют только игры на этой Switch.",
            "Without them the console made its own CA — only games on this Switch trust it."), 60, 400, 22, kMuted);
    text(tr("(B) Назад", "(B) Back"), W - 60, H - 54, 24, kText, Right);
}

void drawLog() {
    drawHeader("Журнал", "Log");
    int y = 126;
    text(tr("Сервер (server.log)", "Server (server.log)"), 60, y, 22, kAccent);
    y += 32;
    for (auto& line : tail(app::kServerLog, 10)) { text(fit(line, 20, W - 120), 60, y, 20, kText); y += 26; }
    y += 14;
    text(tr("Управление сервером (server-control.log)", "Server control (server-control.log)"), 60, y, 20, kAccent);
    y += 30;
    for (auto& line : tail(app::kServerControlLog, 4)) { text(fit(line, 18, W - 120), 60, y, 18, kText); y += 25; }
    text(tr("Патчи игр: /switch/localbox/patches", "Game patch backups: /switch/localbox/patches"), 60, y, 20, kMuted);
    unsigned ams[3];
    std::string version = app::atmosphereVersion(ams) ? std::to_string(ams[0]) + "." + std::to_string(ams[1]) + "." + std::to_string(ams[2]) : "?";
    long long spare = app::systemMemoryFree();
    text("LocalBox " LOCALBOX_VERSION " · Atmosphère " + version + (spare >= 0 ? std::string(tr(" · свободно системной памяти: ", " · free system memory: ")) + std::to_string(spare / 1024) + tr(" КБ", " KB") : ""),
         60, H - 54, 22, kMuted);
    text(tr("(B) Назад", "(B) Back"), W - 60, H - 54, 24, kText, Right);
}

}  // namespace

int main(int, char**) {
    romfsInit();
    socketInitialize(socketGetDefaultInitConfig());
    // mbedtls (curl, checksums) takes randomness from csrng; pm starts the modules; ns lists the games.
    csrngInitialize();
    pmshellInitialize();
    pmdmntInitialize();
    nsInitialize();
    systemThemeAvailable = R_SUCCEEDED(setsysInitialize());
    psmInitialize();
    nifmInitialize(NifmServiceType_User);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();

    SDL_Init(SDL_INIT_VIDEO);
    IMG_Init(IMG_INIT_JPG);
    TTF_Init();
    SDL_Window* window = SDL_CreateWindow("LocalBox", 0, 0, W, H, 0);
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    settings.load();
    if (!app::exists(app::path("settings.json"))) settings.save();
    app::makeDirs(app::path("certs"));
    app::prepareClientsDir();
    {
        // Modules are only started from here, never at boot: a module that fails to start must not
        // be able to stop the console from booting.
        std::string error;
        app::setBootFlag(app::kSslTrustModule, false);
        if (!app::installModule(app::kServerModule, error)) log(error);
        // Retire the legacy SSL module; never start it in the patch-based build.
        std::remove("sdmc:/atmosphere/contents/4200000000004C43/mitm.lst");
        if (!app::installOverlay(error)) log(error);
        app::setBootFlag(app::kSslTrustModule, false);
        if (app::moduleRunning(app::kSslTrustModule)) log(tr("После старой версии перезагрузите консоль", "Reboot after the previous version"));
    }
    refreshStorage();
    gameList.refresh();
    statusThread = std::thread(pollStatus);

    if (settings.serverMode == "local" && settings.serverEnabled) {
        std::string error;
        if (!app::moduleRunning(app::kServerModule)) std::remove(app::kServerStatus);
        if (!app::startModule(app::kServerModule, error)) log(error);
    }
    bool touching = false;
    int touchX = 0, touchY = 0;
    while (!quitRequested && !launched && appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        u64 held = padGetButtons(&pad);
        if (reloadSettings.exchange(false)) settings.load();
        updateTheme();
        auto gameSnapshot = gameList.games();
        const auto& games = *gameSnapshot;
        if (gameCursor >= int(games.size())) gameCursor = std::max(0, int(games.size()) - 1);

        // Touch: a tap selects; a tap on the selected one opens it.
        HidTouchScreenState touch = {};
        bool tapped = false;
        if (hidGetTouchScreenStates(&touch, 1) && touch.count > 0) { touching = true; touchX = int(touch.touches[0].x); touchY = int(touch.touches[0].y); }
        else if (touching) { touching = false; tapped = true; }

        const u64 combo = HidNpadButton_Minus | HidNpadButton_Plus;
        if (!playing && !showingError() && (held & combo) == combo && (down & combo)) {
            screen = screen == Screen::Settings ? Screen::Home : Screen::Settings;
            menuCursor = 0;
            down = 0;
            tapped = false;
        }
        if (!playing && !showingError() && screen == Screen::Home && tapped && touchX < 264 && touchY < 89) {
            row = row == Row::Buttons ? Row::Games : Row::Buttons;
            tapped = false;
        }
        if (playing) {
            // waiting for the game to be prepared
        } else if (showingError()) {
            if (down & (HidNpadButton_B | HidNpadButton_A) || tapped) { std::lock_guard<std::mutex> lock(playMu); playError.clear(); }
        } else if (screen == Screen::Home) {
            auto list = buttons();
            if (down & HidNpadButton_B) row = row == Row::Buttons ? Row::Games : Row::Buttons;
            auto start = [&](int i) { play(games[size_t(i)], games[size_t(i)].protocol == app::Protocol::Ecast); };
            if (down & HidNpadButton_Y) { gameList.refresh(); refreshStorage(); }
            if (row == Row::Games) {
                if (down & (HidNpadButton_Right | HidNpadButton_StickLRight)) gameCursor = std::min(gameCursor + 1, std::max(0, int(games.size()) - 1));
                if (down & (HidNpadButton_Left | HidNpadButton_StickLLeft)) {
                    if (gameCursor % kColumns == 0) row = Row::Buttons;
                    else --gameCursor;
                }
                if (down & (HidNpadButton_Down | HidNpadButton_StickLDown)) gameCursor = std::min(gameCursor + kColumns, std::max(0, int(games.size()) - 1));
                if (down & (HidNpadButton_Up | HidNpadButton_StickLUp)) gameCursor = std::max(0, gameCursor - kColumns);
                if (!games.empty() && (down & HidNpadButton_A)) start(gameCursor);
                if (!games.empty() && (down & HidNpadButton_X)) play(games[size_t(gameCursor)], false);
            } else {
                if (down & (HidNpadButton_Down | HidNpadButton_StickLDown)) buttonCursor = (buttonCursor + 1) % int(list.size());
                if (down & (HidNpadButton_Up | HidNpadButton_StickLUp)) buttonCursor = (buttonCursor + int(list.size()) - 1) % int(list.size());
                if (down & (HidNpadButton_Right | HidNpadButton_StickLRight)) row = Row::Games;
                if (down & HidNpadButton_A) list[size_t(buttonCursor)].action();
            }
            if (tapped) {
                if (row == Row::Games) for (int i = 0; i < int(games.size()); i++) {
                    int x = tileX(i);
                    if (touchX >= x && touchX < x + kTile && tileY(i) >= kTilesY && tileY(i) < kTilesY + 2 * kGridStep && touchY >= tileY(i) && touchY < tileY(i) + kTile) {
                        if (row == Row::Games && i == gameCursor) start(i);
                        row = Row::Games;
                        gameCursor = i;
                    }
                }
                for (int i = 0; i < int(list.size()); i++) {
                    if (row == Row::Buttons && touchX >= 16 && touchX < 248 && touchY >= 146 + i * 66 && touchY < 201 + i * 66) {
                        list[size_t(i)].action();
                        row = Row::Buttons;
                        buttonCursor = i;
                    }
                }
            }
        } else if (screen == Screen::Settings || screen == Screen::Server) {
            auto items = screen == Screen::Server ? serverItems() : settingsItems();
            if (down & (HidNpadButton_Down | HidNpadButton_StickLDown)) menuCursor = (menuCursor + 1) % int(items.size());
            if (down & (HidNpadButton_Up | HidNpadButton_StickLUp)) menuCursor = (menuCursor + int(items.size()) - 1) % int(items.size());
            if (down & HidNpadButton_A) items[size_t(menuCursor)].action();
            if (tapped)
                for (int i = 0; i < int(items.size()); i++)
                    if (touchY >= 136 + i * 70 && touchY < 198 + i * 70) { menuCursor = i; items[size_t(i)].action(); }
            if (down & HidNpadButton_B) { screen = screen == Screen::Server ? Screen::Settings : Screen::Home; menuCursor = 0; }
        } else if (screen == Screen::Download) {
            bool running;
            { std::lock_guard<std::mutex> lock(download.mu); running = download.running; }
            if (down & HidNpadButton_A) startDownload();
            if (down & HidNpadButton_B) { if (running) download.cancel = true; else screen = Screen::Home; }
        } else if (down & HidNpadButton_B) {
            screen = Screen::Home;
        }

        color(kBack);
        SDL_RenderClear(renderer);
        if (screen == Screen::Home) {
            drawTopBar();
            drawTiles(games);
            drawButtons();
            drawBottomBar(games);

        } else if (screen == Screen::Settings || screen == Screen::Server) {
            drawSettings();
        } else if (screen == Screen::Download) {
            drawDownload();
        } else if (screen == Screen::Pc) {
            drawPc();
        } else {
            drawLog();
        }
        if (playing || launched || showingError()) drawPlaying();
        SDL_RenderPresent(renderer);
    }

    // The server keeps running in the background; only the launcher closes (and, when a game was
    // chosen, the system starts it now).
    download.cancel = true;
    quitting = true;
    gameList.stop();
    if (downloadThread.joinable()) downloadThread.join();
    if (playThread.joinable()) playThread.join();
    if (statusThread.joinable()) statusThread.join();
    for (auto& c : textCache) SDL_DestroyTexture(c.second.texture);
    for (auto& i : icons) if (i.second) SDL_DestroyTexture(i.second);
    for (auto& f : fonts) if (f.second) TTF_CloseFont(f.second);
    TTF_Quit();
    IMG_Quit();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    curl_global_cleanup();
    nifmExit();
    psmExit();
    if (systemThemeAvailable) setsysExit();
    nsExit();
    pmdmntExit();
    pmshellExit();
    csrngExit();
    socketExit();
    romfsExit();
    return 0;
}
