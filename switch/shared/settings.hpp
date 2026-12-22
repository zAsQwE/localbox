// LocalBox for Switch — settings kept on the SD card (sdmc:/switch/localbox/settings.json).
#pragma once

#include <string>
#include <vector>

namespace app {

extern const char* kBaseDir;      // sdmc:/switch/localbox — settings, certificates, logs
extern const char* kClientsDir;   // sdmc:/localbox — web clients: downloaded here, or copied by hand

struct Settings {
    std::string language = "ru";   // program language: ru | en
    std::string client = "ru";     // web client for phones: ru | en
    std::string tts = "silent";    // silent | rhvoice (stage 3)
    std::string voice = "elena";   // RHVoice voice
    bool serverEnabled = true;   // pause listeners without terminating the sysmodule
    bool pcTls = false;           // optional HTTPS/WSS for PC games; Switch patches use HTTP
    int port = 80;                 // web port for phones
    std::string theme = "system";  // system | light | dark
    std::string serverMode = "local"; // local | remote | official
    std::string remoteServer;      // IPv4; patched games use HTTP/WS port 80

    void load();
    bool save() const;
};

std::string path(const std::string& relative);   // kBaseDir + "/" + relative
bool makeDirs(const std::string& dir);
bool removeTree(const std::string& dir);
bool exists(const std::string& file);

// ---- web clients (sdmc:/localbox/client, sdmc:/localbox/client-ru) ----
std::string clientPath(const std::string& folder);   // kClientsDir + "/" + folder
// The folder with index.html and main/: <kClientsDir>/<folder> itself, or the only such folder
// inside it (a copy that kept its own top folder). "" when there is none.
std::string findClient(const std::string& folder);
// Downloaded by LocalBox (has its release marker) rather than copied by hand.
bool downloadedClient(const std::string& dir);
// Creates kClientsDir with a short note, and moves clients from the old place (kBaseDir) there.
void prepareClientsDir();
// Which client the server serves, and the others as fallback for missing files.
struct ClientChoice { std::string selected; std::vector<std::string> fallbacks; };
ClientChoice chooseClient(const std::string& preferred);   // preferred: "ru" | "en"

}  // namespace app
