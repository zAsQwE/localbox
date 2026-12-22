#include "patches.hpp"
#include "game_patch.hpp"
#include "modules.hpp"
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <switch.h>
namespace app {
namespace {
std::string titleId(unsigned long long id) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llX", id);
    return text;
}
std::string backup(unsigned long long id) { return path("patches/" + titleId(id)); }
} // namespace
std::string gamePatchRoot(unsigned long long id) { return "sdmc:/atmosphere/contents/" + titleId(id) + "/romfs"; }
bool gamePatched(unsigned long long id) { return hasGamePatch(backup(id)); }
bool removeInstalledGamePatch(unsigned long long id, std::string &error) {
    if (!gameFilesWritable(error)) return false;
    return removeGamePatch(gamePatchRoot(id), backup(id), error);
}
bool updateInstalledPatches(const std::string &address, bool remove, std::string &error) {
    if (!gameFilesWritable(error)) return false;
    std::vector<unsigned long long> ids;
    if (DIR *d = opendir(path("patches").c_str())) {
        while (auto *e = readdir(d)) {
            std::string name = e->d_name;
            if (name.size() != 16 || name.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                continue;
            auto id = std::strtoull(name.c_str(), nullptr, 16);
            if (gamePatched(id))
                ids.push_back(id);
        }
        closedir(d);
    }
    for (auto id : ids)
        if (remove ? !removeInstalledGamePatch(id, error)
                   : !updateGamePatch(gamePatchRoot(id), backup(id), address, error))
            return false;
    return true;
}
bool patchInstalledGame(const Game &game, const Settings &settings, const Progress &progress, std::string &error) {
    if (!gameFilesWritable(error)) return false;
    const std::string address = settings.serverMode == "remote" ? settings.remoteServer : "127.0.0.1";
    if (gamePatched(game.id) && currentGamePatch(backup(game.id)))
        return updateGamePatch(gamePatchRoot(game.id), backup(game.id), address, error);
    progress("Читаю файлы установленной игры…");
    std::vector<std::string> roots{gamePatchRoot(game.id)};
    const std::string modBin = "sdmc:/atmosphere/contents/" + titleId(game.id) + "/romfs.bin";
    bool modMounted = false, installedMounted = false;
    struct Mounts {
        bool &mod;
        bool &installed;
        ~Mounts() {
            if (installed)
                fsdevUnmountDevice("lbxgame");
            if (mod)
                romfsUnmount("lbxmod");
        }
    } mounts{modMounted, installedMounted};
    if (exists(modBin)) {
        Result rc = romfsMountFromFsdev(modBin.c_str(), 0, "lbxmod");
        if (R_FAILED(rc)) {
            error = "не удалось прочитать romfs.bin установленного мода";
            return false;
        }
        modMounted = true;
        roots.push_back("lbxmod:");
    }
    FsFileSystem fs{};
    Result rc = fsOpenFileSystemWithPatch(&fs, game.id, FsFileSystemType_ContentData);
    if (R_FAILED(rc))
        rc = fsOpenDataFileSystemByProgramId(&fs, game.id);
    if (R_SUCCEEDED(rc)) {
        if (fsdevMountDevice("lbxgame", fs) >= 0) {
            installedMounted = true;
            roots.push_back("lbxgame:");
        }
    }
    const std::string imported = path("import/" + titleId(game.id));
    if (exists(imported))
        roots.push_back(imported);
    if (!installedMounted && !modMounted && !exists(imported)) {
        char code[32];
        std::snprintf(code, sizeof(code), "2%03u-%04u", R_MODULE(rc), R_DESCRIPTION(rc));
        error = std::string("не удалось открыть RomFS игры (") + code +
                "). Запустите LocalBox через R; либо скопируйте извлечённый RomFS в /switch/localbox/import/" +
                titleId(game.id);
        return false;
    }
    progress("Готовлю патч HTTP и WebSocket…");
    std::vector<PatchFile> plan;
    if (!planGamePatch(roots, address, plan, error))
        return false;
    progress("Сохраняю патч игры…");
    return applyGamePatch(gamePatchRoot(game.id), backup(game.id), plan, error);
}
} // namespace app
