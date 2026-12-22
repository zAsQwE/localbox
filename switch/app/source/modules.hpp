// LocalBox for Switch — the background modules: install from the launcher's romfs, start/stop,
// start at boot, and the Atmosphère hosts entries that send Jackbox games on this console to LocalBox.
#pragma once

#include <string>

namespace app {

struct Module {
    const char* name;        // for messages
    unsigned long long programId;
    const char* romfsFile;   // romfs:/modules/<name>.nsp
    const char* mitm;        // service it intercepts ("ssl"), or nullptr
};

extern const Module kServerModule;
extern const Module kSslTrustModule;

// Free memory in the console's system pool (where background modules live), in bytes; -1 if unknown.
long long systemMemoryFree();

bool moduleBundled(const Module& module);    // shipped inside this launcher
bool moduleInstalled(const Module& module);  // present in /atmosphere/contents
bool moduleRunning(const Module& module);
// Refuse LayeredFS writes while a different application (a game) is alive.
bool gameFilesWritable(std::string& error);
// Copies/stages a bundled update without stopping a running server. Applies at its next start.
bool installModule(const Module& module, std::string& error);
bool startModule(const Module& module, std::string& error);
bool stopModule(const Module& module, std::string& error);
bool bootFlag(const Module& module);
bool setBootFlag(const Module& module, bool on);

// Jackbox games on this Switch: ecast/blobcast names -> 127.0.0.1 in Atmosphère's hosts files.
bool hostsEnabled();
bool setHosts(bool on, std::string& error, const std::string& address = "127.0.0.1");
bool reloadHosts();   // asks dns.mitm to re-read hosts (else they apply after a reboot)
bool installOverlay(std::string& error); // bundle -> /switch/.overlays, preserves Tesla config

}  // namespace app
