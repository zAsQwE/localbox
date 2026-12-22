#include "modules.hpp"
#include "ids.hpp"
#include "games.hpp"
#include "version.hpp"
#include "settings.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <switch.h>
#include <thread>
#include <chrono>
static u64 applicationId = 0;
static Result applicationResult = 0;
static int patchWrites = 0;
namespace app {
bool updateInstalledPatches(const std::string&, bool, std::string&) { ++patchWrites; return true; }
}
Result splInitialize() { return 1; }
void splExit() {}
Result splGetConfig(SplConfigItem, u64*) { return 1; }
Result svcGetProcessId(u64 *out, unsigned) { *out = 42; return 0; }
Result pmdmntGetApplicationProcessId(u64 *out) { *out = applicationId; return applicationResult; }
static bool running = false;
static int starts = 0, stops = 0;
Result svcGetSystemInfo(u64 *out, unsigned, unsigned, unsigned) {
    *out = 64 * 1024 * 1024;
    return 0;
}
Result pmdmntGetProcessId(u64 *out, u64) {
    if (!running)
        return 1;
    *out = 77;
    return 0;
}
Result pmshellLaunchProgram(unsigned, const NcmProgramLocation *, u64 *out) {
    ++starts;
    running = true;
    *out = 77;
    return 0;
}
Result pmshellTerminateProgram(u64) {
    ++stops;
    running = false;
    return 0;
}
Result smGetService(Service *, const char *) { return 0; }
Result serviceDispatch(Service *, unsigned) { return 0; }
void serviceClose(Service *) {}
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c))                                                                                                      \
            throw std::runtime_error(#c);                                                                              \
    } while (false)
void put(const std::string &path, const std::string &value) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << value;
}
std::string read(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream out;
    out << file.rdbuf();
    return out.str();
}
int main() {
    char temp[] = "/tmp/localbox-module-XXXXXX";
    CHECK(mkdtemp(temp));
    auto previous = std::filesystem::current_path();
    struct Clean {
        std::filesystem::path previous;
        std::string temp;
        ~Clean() {
            std::filesystem::current_path(previous);
            std::filesystem::remove_all(temp);
        }
    } clean{previous, temp};
    std::filesystem::current_path(temp);
    std::filesystem::create_directories("sdmc:/switch/localbox");
    const std::string bundle = "romfs:/modules/localbox-server.nsp",
                      installed = "sdmc:/atmosphere/contents/4200000000004C42/exefs.nsp",
                      pending = "sdmc:/atmosphere/contents/4200000000004C42/localbox-update-pending";
    std::string error;
    CHECK(app::gameFilesWritable(error));
    applicationId = 42; CHECK(app::gameFilesWritable(error));
    applicationId = 99; CHECK(!app::gameFilesWritable(error));
    applicationId = 0;
    applicationResult = 15 | (1 << 9); CHECK(app::gameFilesWritable(error));
    applicationResult = 1; CHECK(!app::gameFilesWritable(error));
    applicationResult = 0;
    put(bundle, "first version");
    CHECK(app::installModule(app::kServerModule, error));
    CHECK(starts == 0 && stops == 0);
    CHECK(app::startModule(app::kServerModule, error));
    CHECK(starts == 1);
    CHECK(app::installModule(app::kServerModule, error));
    CHECK(starts == 1 && stops == 0);
    put(bundle, "updated version");
    CHECK(app::installModule(app::kServerModule, error));
    CHECK(starts == 1 && stops == 0 && running);
    CHECK(read(installed) == "updated version");
    CHECK(std::filesystem::exists(pending));
    CHECK(app::startModule(app::kServerModule, error));
    CHECK(starts == 1 && stops == 0);
    CHECK(app::stopModule(app::kServerModule, error));
    CHECK(stops == 1 && !running);
    CHECK(app::startModule(app::kServerModule, error));
    CHECK(starts == 2 && !std::filesystem::exists(pending));
    CHECK(read(app::kServerControlLog).find("Явная остановка") != std::string::npos);
    app::Settings target;
    target.save();
    put(app::kServerStatus, R"({"running":true,"ports":[80],"version":")" LOCALBOX_VERSION R"("})");
    put("sdmc:/atmosphere/contents/01007F30113A6000/romfs/game.swf", "active game file");
    auto acknowledge = [](bool enabled) {
        for (int i = 0; i < 1000; ++i) {
            app::Settings received; received.load();
            if (received.serverEnabled == enabled) {
                put(app::kServerStatus, enabled ? R"({"running":true,"ports":[80],"version":")" LOCALBOX_VERSION R"("})" :
                                                R"({"running":false,"paused":true,"version":")" LOCALBOX_VERSION R"("})");
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    applicationId = 99; // Tesla runs while a different application is alive.
    target.serverEnabled = false;
    std::thread pause(acknowledge, false);
    bool ok = app::controlServer(target, [](const std::string&) {}, error);
    pause.join();
    CHECK(ok && stops == 1 && starts == 2 && patchWrites == 0);
    CHECK(!app::serverListening());
    CHECK(read("sdmc:/atmosphere/contents/01007F30113A6000/romfs/game.swf") == "active game file");
    target.serverEnabled = true;
    std::thread resume(acknowledge, true);
    ok = app::controlServer(target, [](const std::string&) {}, error);
    resume.join();
    CHECK(ok && stops == 1 && starts == 2 && patchWrites == 0 && app::serverListening());
    put(app::kServerStatus, R"({"running":true,"version":"0.4.1"})");
    target.serverEnabled = false;
    CHECK(!app::controlServer(target, [](const std::string&) {}, error));
    app::Settings unchanged; unchanged.load(); CHECK(unchanged.serverEnabled);
    CHECK(stops == 1 && starts == 2 && patchWrites == 0);
    std::cout << "Graceful Tesla pause/resume preserves active game files and never terminates the module.\n";
    std::cout << "Opening/reinstalling the launcher preserves a running server; update applies after explicit stop\n";
}
