#pragma once
#include <string>
#include <vector>
namespace app {
struct PatchFile {
    std::string relative, data;
};
// Strict ABC profile: jackboxgames.ecast.WSClient's optional scheme parameter.
// Also suppress BuildConfig's saved Ecast override so the patched config wins.
bool patchSwf(const std::string &input, std::string &output, unsigned &changed, std::string &error);
bool patchGameConfig(const std::string &input, const std::string &address, std::string &output, std::string &error);
bool readPatchFile(const std::string &file, std::string &data, size_t limit = 64 * 1024 * 1024);
// Scan effective RomFS roots in priority order (loose mod, romfs.bin, installed game).
bool planGamePatch(const std::vector<std::string> &roots, const std::string &address, std::vector<PatchFile> &plan,
                   std::string &error);
bool applyGamePatch(const std::string &romfs, const std::string &backup, const std::vector<PatchFile> &plan,
                    std::string &error);
bool removeGamePatch(const std::string &romfs, const std::string &backup, std::string &error);
bool updateGamePatch(const std::string &romfs, const std::string &backup, const std::string &address,
                     std::string &error);
bool currentGamePatch(const std::string &backup);
bool hasGamePatch(const std::string &backup);
} // namespace app
