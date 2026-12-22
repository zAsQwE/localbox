#include "modules.hpp"

#include <switch.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>

#include "ids.hpp"
#include "settings.hpp"
#include "files.hpp"
#include "routing.hpp"
#include "tesla_config.hpp"

namespace app {

const Module kServerModule = {"сервер", kServerProgramId, "romfs:/modules/localbox-server.nsp", nullptr};
const Module kSslTrustModule = {"модуль доверия", kSslTrustProgramId, "romfs:/modules/localbox-ssl-trust.nsp", "ssl"};

long long systemMemoryFree() {
    u64 total = 0, used = 0;
    if (R_FAILED(svcGetSystemInfo(&total, 0, INVALID_HANDLE, 2)) || R_FAILED(svcGetSystemInfo(&used, 1, INVALID_HANDLE, 2)) || used > total) return -1;
    return static_cast<long long>(total - used);
}

namespace {

std::string contentsDir(const Module& module) {
    char id[17];
    std::snprintf(id, sizeof(id), "%016llX", module.programId);
    return std::string("sdmc:/atmosphere/contents/") + id;
}

bool readAll(const std::string& file, std::string& out) {
    FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buffer[65536];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0) out.append(buffer, n);
    bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool writeAll(const std::string& file, const std::string& data) {
    std::string temporary = file + ".tmp";
    FILE* f = std::fopen(temporary.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok) { ::unlink(temporary.c_str()); return false; }
    return replaceFile(temporary, file);
}

void controlLog(const std::string& line) {
    FILE* file = std::fopen(kServerControlLog, "ab");
    if (!file) return;
    std::time_t now = std::time(nullptr);
    std::tm clock{}; localtime_r(&now, &clock);
    char stamp[16]; std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &clock);
    std::fprintf(file, "%s %s\n", stamp, line.c_str());
    std::fclose(file);
}

std::string resultText(Result rc) {
    char text[32];
    std::snprintf(text, sizeof(text), "2%03u-%04u", R_MODULE(rc), R_DESCRIPTION(rc));
    return text;
}

}  // namespace

bool moduleBundled(const Module& module) { return exists(module.romfsFile); }

bool moduleInstalled(const Module& module) { return exists(contentsDir(module) + "/exefs.nsp"); }

bool moduleRunning(const Module& module) {
    u64 pid = 0;
    return R_SUCCEEDED(pmdmntGetProcessId(&pid, module.programId));
}

bool gameFilesWritable(std::string& error) {
    u64 application = 0, self = 0;
    Result rc = pmdmntGetApplicationProcessId(&application);
    // pm:dmnt returns 2015-0001 when no application is active. Other failures are not proof.
    if (R_FAILED(rc) && R_MODULE(rc) == 15 && R_DESCRIPTION(rc) == 1) return true;
    if (R_FAILED(rc) || R_FAILED(svcGetProcessId(&self, CUR_PROCESS_HANDLE))) {
        error = "не удалось проверить запущенную игру; закройте её и запустите LocalBox через R";
        return false;
    }
    if (application != 0 && application != self) {
        error = "сначала закройте игру через HOME → X. Патч запущенной игры менять нельзя";
        return false;
    }
    return true;
}

bool installModule(const Module& module, std::string& error) {
    std::string bundled, installed;
    if (!readAll(module.romfsFile, bundled)) { error = "модуль не найден в программе"; return false; }
    std::string dir = contentsDir(module);
    const std::string pending = dir + "/localbox-update-pending";
    if (exists(pending)) {
        if (moduleRunning(module)) {
            if (module.mitm) { error = "модуль доверия обновлён — перезагрузите консоль"; return false; }
        } else ::unlink(pending.c_str());
    }
    if (readAll(dir + "/exefs.nsp", installed) && installed == bundled) return true;
    bool wasRunning = moduleRunning(module);
    // A running module keeps its old code until restarted; mitm modules are only replaced at boot.
    if (wasRunning && module.mitm) {
        error = "обновлён модуль доверия: закройте игру и перезагрузите консоль";
        if (!writeAll(pending, "reboot required\n") || !writeAll(dir + "/exefs.nsp", bundled)) error = "не удалось записать " + dir;
        return false;
    }
    if (wasRunning) {
        if (!writeAll(pending, "update staged; restart explicitly\n") || !writeAll(dir + "/exefs.nsp", bundled)) {
            error = "не удалось подготовить обновление " + dir; return false;
        }
        controlLog(std::string("Обновление ") + module.name + " записано на SD; работающий процесс оставлен до явной остановки");
        return true;
    }
    if (!makeDirs(dir + "/flags") || !writeAll(dir + "/exefs.nsp", bundled)) { error = "не удалось записать " + dir; return false; }
    if (module.mitm && !writeAll(dir + "/mitm.lst", std::string(module.mitm) + "\n")) { error = "не удалось записать mitm.lst"; return false; }
    return true;
}

bool startModule(const Module& module, std::string& error) {
    const std::string pending = contentsDir(module) + "/localbox-update-pending";
    if (exists(pending) && (module.mitm || !moduleRunning(module))) {
        if (moduleRunning(module)) { error = "модуль доверия обновлён — перезагрузите консоль"; return false; }
        if (::unlink(pending.c_str()) != 0) { error = "не удалось снять отметку обновления модуля"; return false; }
    }
    if (moduleRunning(module)) return true;
    NcmProgramLocation location{};
    location.program_id = module.programId;
    location.storageID = NcmStorageId_None;
    u64 pid = 0;
    controlLog(std::string("Запрошен запуск: ") + module.name);
    Result rc = pmshellLaunchProgram(0, &location, &pid);
    if (R_FAILED(rc)) {
        error = std::string("не удалось запустить ") + module.name + " (" + resultText(rc) + ")";
        controlLog(error);
        // Kernel 132 (LimitReached): the system memory pool is full.
        if (R_MODULE(rc) == 1 && R_DESCRIPTION(rc) == 132) {
            long long spare = systemMemoryFree();
            error += ": не хватает системной памяти консоли";
            if (spare >= 0) error += " (свободно " + std::to_string(spare / 1024) + " КБ)";
            error += ". Выключите другие фоновые модули (sys-clk, MissionControl, ldn_mitm и т.п.) и перезагрузите консоль";
        }
        return false;
    }
    controlLog(std::string("Запущен ") + module.name + ", PID=" + std::to_string(pid));
    return true;
}

bool stopModule(const Module& module, std::string& error) {
    if (!moduleRunning(module)) return true;
    controlLog(std::string("Явная остановка из LocalBox/Tesla: ") + module.name);
    Result rc = pmshellTerminateProgram(module.programId);
    if (R_FAILED(rc)) { error = std::string("не удалось остановить ") + module.name + " (" + resultText(rc) + ")"; controlLog(error); return false; }
    return true;
}

bool bootFlag(const Module& module) { return exists(contentsDir(module) + "/flags/boot2.flag"); }

bool setBootFlag(const Module& module, bool on) {
    std::string flag = contentsDir(module) + "/flags/boot2.flag";
    if (!on) return ::unlink(flag.c_str()) == 0 || !exists(flag);
    if (!makeDirs(contentsDir(module) + "/flags")) return false;
    FILE* f = std::fopen(flag.c_str(), "wb");
    return f && std::fclose(f) == 0;
}

// ---------------- hosts ----------------

namespace {

// Atmosphère reads the first of emummc_XXXX.txt / emummc.txt (emuMMC), sysmmc.txt (sysMMC) or
// default.txt that exists. Every existing one is kept in step, so both setups behave the same.
std::vector<std::string> hostsFiles() {
    std::vector<std::string> files;
    const std::string dir = "sdmc:/atmosphere/hosts";
    if (DIR* d = ::opendir(dir.c_str())) {
        while (dirent* entry = ::readdir(d)) {
            std::string name = entry->d_name;
            bool emummcId = name.size() == 15 && name.compare(0, 7, "emummc_") == 0 && name.compare(11, 4, ".txt") == 0;
            if (emummcId || name == "emummc.txt" || name == "sysmmc.txt" || name == "default.txt") files.push_back(dir + "/" + name);
        }
        ::closedir(d);
    }
    const std::string fallback = dir + "/default.txt";
    if (std::find(files.begin(), files.end(), fallback) == files.end()) files.push_back(fallback);
    return files;
}

}  // namespace

bool hostsEnabled() {
    for (auto& file : hostsFiles()) {
        std::string text;
        if (!readAll(file, text) || text.find(kHostsBegin) == std::string::npos) return false;
    }
    return true;
}

bool setHosts(bool on, std::string& error, const std::string& address) {
    if (on && !validServerAddress(address)) { error = "нужен IPv4-адрес сервера без порта (HTTPS:443)"; return false; }
    if (!makeDirs("sdmc:/atmosphere/hosts")) { error = "нет папки /atmosphere/hosts"; return false; }
    std::vector<std::pair<std::string, std::string>> originals;
    for (auto& file : hostsFiles()) {
        std::string text;
        if (exists(file) && !readAll(file, text)) { error = "не удалось прочитать " + file; return false; }
        originals.emplace_back(file, text);
    }
    for (size_t i = 0; i < originals.size(); ++i) {
        auto& entry = originals[i];
        if (!writeAll(entry.first, localBoxHosts(entry.second, on ? address : ""))) {
            error = "не удалось записать " + entry.first;
            for (size_t j = 0; j < i; ++j)
                if (!writeAll(originals[j].first, originals[j].second)) error += "; не удалось восстановить " + originals[j].first;
            return false;
        }
    }
    return true;
}

bool reloadHosts() {
    Service dns;
    if (R_FAILED(smGetService(&dns, "sfdnsres"))) return false;
    // Atmosphère extension 65000: AtmosphereReloadHostsFile.
    Result rc = serviceDispatch(&dns, 65000);
    serviceClose(&dns);
    return R_SUCCEEDED(rc);
}

bool installOverlay(std::string& error) {
    std::string bundled, installed;
    if (!readAll("romfs:/modules/localbox.ovl", bundled)) { error = "в сборке нет Tesla overlay"; return false; }
    const std::string destination = "sdmc:/switch/.overlays/localbox.ovl";
    if (!makeDirs("sdmc:/switch/.overlays") ||
        ((!readAll(destination, installed) || installed != bundled) && !writeAll(destination, bundled))) {
        error = "не удалось установить localbox.ovl"; return false;
    }
    const std::string config = "sdmc:/config/tesla/config.ini";
    std::string original;
    if (exists(config) && !readAll(config, original)) { error = "не удалось прочитать конфигурацию Tesla"; return false; }
    std::string updated = teslaComboConfig(original);
    if (updated == original) return true;
    if (!makeDirs("sdmc:/config/tesla") ||
        (exists(config) && !exists(config + ".localbox-backup") && !writeAll(config + ".localbox-backup", original)) ||
        !writeAll(config, updated)) { error = "не удалось настроить комбинацию Tesla"; return false; }
    return true;
}

}  // namespace app
