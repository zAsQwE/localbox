// SPDX-License-Identifier: GPL-2.0-or-later
#define TESLA_INIT_IMPL
#include <tesla.hpp>

#include <array>
#include <atomic>
#include <thread>
#include "games.hpp"
#include "ids.hpp"
#include "modules.hpp"
#include "routing.hpp"
#include "version.hpp"

namespace {
app::Settings settings;
bool english() { return settings.language == "en"; }
const char* tr(const char* ru, const char* en) { return english() ? en : ru; }

void theme() {
    settings.load();
    ColorSetId id = ColorSetId_Dark;
    setsysGetColorSetId(&id);
    bool light = settings.theme == "light" || (settings.theme == "system" && id == ColorSetId_Light);
    using namespace tsl::style::color;
    ColorFrameBackground = light ? tsl::Color{15, 15, 15, 15} : tsl::Color{1, 1, 2, 14};
    ColorText = light ? tsl::Color{2, 2, 2, 15} : tsl::Color{15, 15, 15, 15};
    ColorDescription = light ? tsl::Color{5, 5, 6, 15} : tsl::Color{10, 11, 12, 15};
    ColorHighlight = light ? tsl::Color{0, 5, 10, 15} : tsl::Color{5, 11, 15, 15};
    ColorFrame = light ? tsl::Color{12, 12, 13, 15} : tsl::Color{4, 4, 5, 15};
    ColorHeaderBar = ColorDescription;
    ColorClickAnimation = light ? tsl::Color{13, 13, 14, 15} : tsl::Color{3, 3, 4, 15};
}

class ApplyGui : public tsl::Gui {
    app::Settings target_;
    std::atomic<bool> finished_{false};
    std::thread worker_;
    std::mutex mutex_;
    std::string message_;
    tsl::elm::ListItem* messageItem_ = nullptr;
public:
    explicit ApplyGui(app::Settings target) : target_(std::move(target)) {}
    ~ApplyGui() { if (worker_.joinable()) worker_.join(); }
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("LocalBox", tr("Подключение", "Connection"));
        auto* list = new tsl::elm::List();
        messageItem_ = new tsl::elm::ListItem(tr("Подготовка…", "Preparing…"));
        list->addItem(messageItem_);
        list->addItem(new tsl::elm::CategoryHeader(tr("Смена адреса применяется при запуске через LocalBox", "Launch via LocalBox to apply a new address")));
        frame->setContent(list);
        worker_ = std::thread([this] {
            auto progress = [this](const std::string& message) { std::lock_guard<std::mutex> lock(mutex_); message_ = message; };
            std::string error;
            bool ok = false;
            try { ok = app::controlServer(target_, progress, error); }
            catch (const std::exception& ex) { error = ex.what(); }
            catch (...) { error = "Ошибка управления сервером; см. server.log"; }
            progress(ok ? (target_.serverMode == "remote" ? tr("Адрес сохранён. Закройте игру и запустите её через LocalBox (A).", "Address saved. Close the game and launch via LocalBox (A).") :
                          tr("Готово. (B) Назад", "Done. (B) Back")) : error);
            finished_ = true;
        });
        return frame;
    }
    void update() override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (messageItem_->getText() != message_) messageItem_->setText(message_);
    }
    bool handleInput(u64, u64, const HidTouchState&, HidAnalogStickState, HidAnalogStickState) override {
        return !finished_; // Keep the worker and its UI alive until the operation completes.
    }
};

class AddressGui : public tsl::Gui {
    std::array<int, 4> octets_{192, 168, 1, 50};
    int cursor_ = 0;
    std::string error_;
    std::string address() const {
        return std::to_string(octets_[0]) + "." + std::to_string(octets_[1]) + "." +
               std::to_string(octets_[2]) + "." + std::to_string(octets_[3]);
    }
public:
    AddressGui() {
        if (app::validServerAddress(settings.remoteServer))
            std::sscanf(settings.remoteServer.c_str(), "%d.%d.%d.%d", &octets_[0], &octets_[1], &octets_[2], &octets_[3]);
    }
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("LocalBox", tr("Свой сервер · HTTP:80", "Custom server · HTTP:80"));
        frame->setContent(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32, s32) {
            using namespace tsl::style::color;
            r->drawString(address().c_str(), false, x, y + 45, 28, ColorText);
            std::string selected = tr("Часть адреса: ", "Address part: ") + std::to_string(cursor_ + 1) + " / 4";
            r->drawString(selected.c_str(), false, x, y + 95, 20, ColorHighlight);
            r->drawString(tr("← → Выбрать часть", "← → Select part"), false, x, y + 145, 20, ColorText);
            r->drawString(tr("↑ ↓ Изменить · R +10 · L −10", "↑ ↓ Change · R +10 · L −10"), false, x, y + 180, 18, ColorText);
            r->drawString(tr("(A) Подключить · (B) Отмена", "(A) Connect · (B) Cancel"), false, x, y + 225, 20, ColorText);
            r->drawString("HTTP / WebSocket :80", false, x, y + 285, 20, ColorDescription);
            r->drawString(tr("Затем закройте игру и запустите через LocalBox", "Then close and launch the game via LocalBox"), false, x, y + 320, 18, ColorDescription);
            r->drawString(error_.c_str(), false, x, y + 370, 18, ColorHighlight);
        }));
        return frame;
    }
    bool handleInput(u64 down, u64, const HidTouchState&, HidAnalogStickState, HidAnalogStickState) override {
        if (down & HidNpadButton_B) { tsl::goBack(); return true; }
        if (down & HidNpadButton_Left) cursor_ = (cursor_ + 3) % 4;
        if (down & HidNpadButton_Right) cursor_ = (cursor_ + 1) % 4;
        int delta = (down & HidNpadButton_Up ? 1 : 0) - (down & HidNpadButton_Down ? 1 : 0) +
                    (down & HidNpadButton_R ? 10 : 0) - (down & HidNpadButton_L ? 10 : 0);
        octets_[cursor_] = std::clamp(octets_[cursor_] + delta, 0, 255);
        if (down & HidNpadButton_A) {
            if (!app::validServerAddress(address())) error_ = tr("Некорректный IPv4", "Invalid IPv4");
            else { auto target = settings; target.remoteServer = address(); target.serverMode = "remote"; tsl::changeTo<ApplyGui>(target); }
        }
        return true;
    }
};

class MainGui : public tsl::Gui {
    tsl::elm::ListItem* state_ = nullptr;
    u64 nextUpdate_ = 0;
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("LocalBox", "v" LOCALBOX_VERSION " · − +");
        auto* list = new tsl::elm::List();
        state_ = new tsl::elm::ListItem(tr("Режим сервера", "Server mode"));
        list->addItem(state_);
        auto add = [list](const char* label, auto action) {
            auto* item = new tsl::elm::ListItem(label);
            item->setClickListener([action](u64 keys) { if (!(keys & HidNpadButton_A)) return false; action(); return true; });
            list->addItem(item);
        };
        add(tr("Сервер на этой Switch", "Server on this Switch"), [] { auto target = settings; target.serverMode = "local"; target.serverEnabled = true; tsl::changeTo<ApplyGui>(target); });
        add(tr("Указать свой сервер…", "Enter custom server…"), [] { tsl::changeTo<AddressGui>(); });
        add(tr("Остановить сервер Switch", "Stop Switch server"), [] { auto target = settings; target.serverEnabled = false; tsl::changeTo<ApplyGui>(target); });
        list->addItem(new tsl::elm::CategoryHeader(tr("Отключение остановит сервер; патч остаётся", "Stop closes the server; the patch remains")));
        list->addItem(new tsl::elm::CategoryHeader(tr("Возврат к Jackbox — через приложение LocalBox", "Restore Jackbox servers in the LocalBox app")));
        frame->setContent(list);
        return frame;
    }
    void update() override {
        if (armGetSystemTick() < nextUpdate_) return;
        nextUpdate_ = armGetSystemTick() + armNsToTicks(1000000000ULL);
        settings.load();
        state_->setValue(settings.serverMode == "remote" ? settings.remoteServer : settings.serverMode == "official" ? tr("Официальный", "Official") :
                         app::serverListening() ? tr("На Switch · вкл", "Switch · on") : tr("На Switch · выкл", "Switch · off"));
    }
};

class LocalBoxOverlay : public tsl::Overlay {
public:
    void initServices() override { smInitialize(); pmshellInitialize(); splInitialize(); }
    void exitServices() override { splExit(); pmshellExit(); smExit(); }
    void onShow() override { theme(); }
    std::unique_ptr<tsl::Gui> loadInitialGui() override { theme(); return initially<MainGui>(); }
};
} // namespace

int main(int argc, char** argv) { return tsl::loop<LocalBoxOverlay>(argc, argv); }
