// LocalBox for Switch — the Jackbox games installed on this console (name and icon from the
// console itself) and starting one: with LocalBox (server + hosts + trust) or online as usual.
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "jackbox_titles.hpp"
#include "settings.hpp"

namespace app {

struct Game {
    unsigned long long id = 0;
    std::string name;
    std::vector<unsigned char> icon;   // JPEG from the console (may be empty)
    Protocol protocol = Protocol::Unknown;
    bool known = false;                // in kJackboxTitles (else found by its name)
};

class GameList {
public:
    // Reads the installed applications in the background (ns can take a moment per title).
    void refresh();
    void stop(); // join the scanner before nsExit / app shutdown
    bool loading() const { return loading_; }
    std::shared_ptr<const std::vector<Game>> games();
    std::string error();
    ~GameList();

private:
    void scan();
    std::mutex mu_;
    std::shared_ptr<const std::vector<Game>> games_ = std::make_shared<const std::vector<Game>>();
    std::string error_;
    std::atomic<bool> loading_{false};
    std::atomic<bool> stop_{false};
    std::thread* thread_ = nullptr;
};

// Atmosphère version (major, minor, micro) from exosphère; false when not available.
bool atmosphereVersion(unsigned version[3]);

using Progress = std::function<void(const std::string&)>;

// Runtime control used by Tesla. Never touches game files or terminates processes.
bool controlServer(Settings settings, const Progress& progress, std::string& error);
bool serverListening();

// Launcher-only connection changes. The game must be closed before modifying its patch.
bool applyConnection(const Settings& settings, const Progress& progress, std::string& error);
bool disableConnection(std::string& error);

// Starts the HTTP server, creates an owned LayeredFS config/SWF patch, and launches the game.
bool playWithLocalBox(const Game& game, const Progress& progress, std::string& error);
// The game with the usual Jackbox servers: removes LocalBox's hosts entries first.
bool playOnline(const Game& game, const Progress& progress, std::string& error);

}  // namespace app
