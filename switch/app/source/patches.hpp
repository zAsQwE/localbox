#pragma once
#include "games.hpp"
namespace app {
bool patchInstalledGame(const Game &game, const Settings &settings, const Progress &progress, std::string &error);
bool removeInstalledGamePatch(unsigned long long id, std::string &error);
bool updateInstalledPatches(const std::string &address, bool remove, std::string &error);
bool gamePatched(unsigned long long id);
std::string gamePatchRoot(unsigned long long id);
} // namespace app
