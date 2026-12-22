// LocalBox for Switch — background server (sysmodule 4200000000004C42).
// Runs the same server core as the Linux test build, but keeps serving while a Jackbox game runs
// on this console: phones connect over Wi-Fi, the game itself over 127.0.0.1 (Atmosphère hosts).
// It waits for the network, restarts when the address or the settings change, and logs to
// sdmc:/switch/localbox/server.log (the launcher shows the end of it).
#include <switch.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "games_json.h"
#include "files.hpp"
#include "ids.hpp"
#include "server.hpp"
#include "settings.hpp"
#include "tls.hpp"
#include "version.hpp"

extern "C" {

// Background modules must not use applets and need only one FS session.
u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;

// Rooms, TLS sessions and socket buffers. Background modules share the console's small system
// memory pool with Nintendo's own services, so the module starts small (its code only) and takes
// its heap from what is free, leaving at least 8 MB to the system: 2–6 MB.
size_t g_heap_size = 0;
u32 g_socket_factor = 0;   // sb_efficiency that socketInitialize accepted (0: none)

void __libnx_initheap(void) {
    extern void* fake_heap_start;
    extern void* fake_heap_end;
    const u64 MB = 0x100000;
    u64 total = 0, used = 0;
    u64 room = 6 * MB;
    // System pool (partition 2): total and used physical memory.
    if (R_SUCCEEDED(svcGetSystemInfo(&total, 0, INVALID_HANDLE, 2)) && R_SUCCEEDED(svcGetSystemInfo(&used, 1, INVALID_HANDLE, 2)) && total > used) {
        u64 spare = total - used;
        room = spare > 10 * MB ? std::min<u64>(6 * MB, spare - 8 * MB) : 2 * MB;   // at least 8 MB stay free for the system
    }
    room = std::max<u64>(2 * MB, room & ~(2 * MB - 1));   // the kernel grows the heap in 2 MB steps
    void* address = nullptr;
    for (u64 size = room; size >= 2 * MB; size -= 2 * MB) {
        if (R_SUCCEEDED(svcSetHeapSize(&address, size))) { g_heap_size = size; break; }
    }
    if (g_heap_size == 0) {
        // Not even 2 MB: run on a small built-in heap, the server says so in its log.
        static u8 fallback[512 * 1024];
        address = fallback;
        g_heap_size = sizeof(fallback);
    }
    fake_heap_start = address;
    fake_heap_end = static_cast<u8*>(address) + g_heap_size;
}

void __libnx_init_time(void);

void __appInit(void) {
    if (R_FAILED(smInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
        setsysExit();
    }
    if (R_FAILED(fsInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
    fsdevMountSdmc();
    // Certificates need the real date; mbedtls takes its randomness from csrng.
    if (R_SUCCEEDED(timeInitialize())) __libnx_init_time();
    csrngInitialize();
    nifmInitialize(NifmServiceType_User);
    // Socket buffers. libnx sizes the pool as sb_efficiency x (one socket's maximum buffers), and
    // each open socket takes its starting buffers from it. Small starting buffers (an idle phone
    // sends next to nothing) and a large factor give room for many sockets: phones open ~6 at
    // once while loading the web client. Larger factors first, in case Horizon refuses one.
    SocketInitConfig sockets = *socketGetDefaultInitConfig();
    sockets.tcp_tx_buf_size = 0x1000;
    sockets.tcp_rx_buf_size = 0x1000;
    sockets.tcp_tx_buf_max_size = 0x8000;
    sockets.tcp_rx_buf_max_size = 0x8000;
    sockets.udp_tx_buf_size = 0x800;
    sockets.udp_rx_buf_size = 0x800;
    sockets.num_bsd_sessions = 3;
    // Games and phones expect ports 80 and 443; the user socket service (bsd:u) refuses ports below
    // 1024, the system one (bsd:s) is tried first and bsd:u is the fallback.
    sockets.bsd_service_type = BsdServiceType_Auto;
    for (u32 factor : {32u, 16u, 8u, 4u}) {
        // ~2.2 MB at 32: leave the server at least 2 MB of its heap.
        if (u64(factor) * 0x11000 + 2 * 1024 * 1024 > g_heap_size && factor > 4) continue;
        sockets.sb_efficiency = factor;
        if (R_SUCCEEDED(socketInitialize(&sockets))) { g_socket_factor = factor; break; }
    }
    smExit();
}

void __appExit(void) {
    socketExit();
    nifmExit();
    csrngExit();
    timeExit();
    fsdevUnmountAll();
    fsExit();
}

}  // extern "C"

namespace {

const long kLogLimit = 256 * 1024;
std::mutex logMu;

void log(const std::string& line) {
    std::lock_guard<std::mutex> lock(logMu);
    FILE* f = std::fopen(app::kServerLog, "ab");
    if (!f) return;
    time_t now = std::time(nullptr);
    std::tm parts{};
    localtime_r(&now, &parts);
    char stamp[16];
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &parts);
    std::fprintf(f, "%s %s\n", stamp, line.c_str());
    std::fclose(f);
}

// Keeps the log small: on start, a log over the limit begins again.
void trimLog() {
    struct stat info{};
    if (::stat(app::kServerLog, &info) == 0 && info.st_size > kLogLimit) std::remove(app::kServerLog);
}

// Can a program on this console reach the server at 127.0.0.1:port? That is how Jackbox games here
// (the LayeredFS patch uses 127.0.0.1) and the launcher connect.
bool loopbackAnswers(int port, std::string& why) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { why = std::string("socket: ") + std::strerror(errno); return false; }
    timeval timeout{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool ok = ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    if (!ok) why = std::strerror(errno);
    ::close(fd);
    return ok;
}

void writeStatus(nlohmann::json status) {
    status["version"] = LOCALBOX_VERSION;
    u64 pid = 0; svcGetProcessId(&pid, CUR_PROCESS_HANDLE);
    status["pid"] = pid;
    std::string text = status.dump();
    std::string temporary = std::string(app::kServerStatus) + ".tmp";
    if (FILE* f = std::fopen(temporary.c_str(), "wb")) {
        bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        ok = std::fclose(f) == 0 && ok;
        if (ok) app::replaceFile(temporary, app::kServerStatus);
    }
}

void reportStarted(lbx::Server& server) {
    nlohmann::json status = server.status();
    status["running"] = true;
    status["heap"] = g_heap_size;
    u64 pid = 0;
    svcGetProcessId(&pid, CUR_PROCESS_HANDLE);
    status["pid"] = pid;
    status["version"] = LOCALBOX_VERSION;
    status["heartbeatTick"] = armGetSystemTick();
    nlohmann::json loopback = nlohmann::json::object();
    std::string checks;
    for (auto& p : status.value("ports", nlohmann::json::array())) {
        int port = p.get<int>();
        std::string why;
        bool ok = loopbackAnswers(port, why);
        loopback[std::to_string(port)] = ok;
        checks += " " + std::to_string(port) + (ok ? " да" : " НЕТ (" + why + ")") + ";";
    }
    status["loopback"] = loopback;
    log("Проверка 127.0.0.1:" + checks);
    // Startup must not consume the socket pool with a 30-connection stress test.
    writeStatus(status);
}

u32 currentIp() {
    u32 ip = 0;
    return R_SUCCEEDED(nifmGetCurrentIpAddress(&ip)) ? ip : 0;
}

lbx::ServerOptions optionsFor(const app::Settings& settings, const app::ClientChoice& client) {
    lbx::ServerOptions options;
    options.httpPorts = {80};
    if (settings.port != 80) options.httpPorts.push_back(settings.port);
    options.httpPorts.push_back(38202);
    // Games (on this Switch or on a PC) connect by HTTPS with a certificate signed by the LocalBox CA.
    options.tlsPorts = settings.pcTls ? std::vector<int>{443, 38203} : std::vector<int>{};
    options.caCert = app::kCaCert;
    options.caKey = app::kCaKey;
    options.certDir = app::path("certs/server");
    // Clients from sdmc:/localbox: downloaded by the launcher or copied there by hand.
    options.clientDir = client.selected;
    options.clientFallbacks = client.fallbacks;
    options.storageDir = app::path("storage");
    options.gamesJson.assign(reinterpret_cast<const char*>(games_json), games_json_size);
    // Limits scaled to the heap: phones send small messages; drawings stay well under these.
    options.maxMessage = g_heap_size / 6;
    options.maxBody = g_heap_size / 6;
    options.maxQueued = g_heap_size / 8;
    // Sockets are the scarce resource here: close idle plain-HTTP connections soon (the browser
    // opens a new one when needed) and refuse the ones the socket pool cannot hold anyway.
    options.httpIdleSeconds = 5;
    options.maxConnections = g_socket_factor >= 32 ? 160 : g_socket_factor >= 16 ? 96 : 48;
    options.log = log;
    return options;
}

}  // namespace

int main(int, char**) {
    app::makeDirs(app::path("certs"));
    app::prepareClientsDir();
    trimLog();
    writeStatus({{"running", false}});
    {
        u64 total = 0, used = 0;
        std::string spare;
        if (R_SUCCEEDED(svcGetSystemInfo(&total, 0, INVALID_HANDLE, 2)) && R_SUCCEEDED(svcGetSystemInfo(&used, 1, INVALID_HANDLE, 2)) && total >= used)
            spare = ", свободно в системе " + std::to_string((total - used) / 1024) + " КБ";
        log("LocalBox " LOCALBOX_VERSION ": фоновый сервер запущен, память " + std::to_string(g_heap_size / 1024) + " КБ" + spare +
            ", буферы сокетов x" + std::to_string(g_socket_factor));
        if (g_socket_factor == 0) log("Сокеты не запустились: сеть недоступна для сервера");
    }
    if (g_heap_size < 2 * 1024 * 1024) log("Мало системной памяти: выключите другие фоновые модули (sys-clk, MissionControl и т.п.)");
    u64 processId = 0;
    svcGetProcessId(&processId, CUR_PROCESS_HANDLE);
    log("Процесс сервера PID=" + std::to_string(processId));
    lbx::Server server;
    u64 heartbeatAt = 0;
    const u64 started = armGetSystemTick();
    u32 address = 0;
    std::string settingsText = "\x01";   // never equal to a real file at the first check
    std::string clientKey;
    auto keyOf = [](const app::ClientChoice& c) { std::string k = c.selected; for (auto& f : c.fallbacks) k += "|" + f; return k; };
    u64 retryAt = 0;
    bool waitingLogged = false, pausedReported = false;
    while (true) {
        u32 now = currentIp();
        // A client downloaded or copied to sdmc:/localbox while the server runs is picked up too.
        app::Settings current;
        current.load();
        if (!current.serverEnabled || current.serverMode != "local") {
            if (server.running()) {
                log("Получена команда остановки; закрываю комнаты и соединения");
                server.stop();
            }
            if (!pausedReported) writeStatus({{"running", false}, {"paused", true}, {"pid", processId},
                         {"version", LOCALBOX_VERSION}, {"heartbeatTick", armGetSystemTick()}});
            pausedReported = true;
            retryAt = 0;
            heartbeatAt = 0;
            svcSleepThread(2000000000ULL);
            continue;
        }
        pausedReported = false;
        // UI-only preferences must not disconnect an active party.
        std::string changed = std::to_string(current.port) + (current.pcTls ? "|tls" : "|http");
        std::string clients = keyOf(app::chooseClient(current.client));
        if (server.running() && (now != address || changed != settingsText || clients != clientKey)) {
            log(now == 0 ? "Сеть пропала — сервер ждёт её возвращения" : now != address ? "Адрес консоли изменился — перезапускаю сервер"
                : changed != settingsText ? "Настройки изменились — перезапускаю сервер" : "Веб-клиент на SD-карте изменился — перезапускаю сервер");
            server.stop();
            writeStatus({{"running", false}});
            retryAt = 0;
        }
        if (!server.running() && now == 0 && !waitingLogged) { log("Жду подключения к Wi-Fi…"); waitingLogged = true; }
        if (!server.running() && now != 0 && armGetSystemTick() >= retryAt) {
            waitingLogged = false;
            app::Settings settings;
            settings.load();
            app::ClientChoice client = app::chooseClient(settings.client);
            settingsText = changed;
            clientKey = keyOf(client);
            address = now;
            std::string error;
            // Optional PC support; patched Switch games do not use TLS or this CA.
            if (settings.pcTls && !lbx::ensureCertificateAuthority(app::kCaCert, app::kCaKey, error)) log("CA LocalBox: " + error);
            if (!server.start(optionsFor(settings, client), error)) {
                log("Не удалось запустить сервер: " + error + " — повтор через 15 с");
                writeStatus({{"running", false}, {"error", error}});
                retryAt = armGetSystemTick() + armNsToTicks(15000000000ULL);
            } else {
                reportStarted(server);
            }
        }
        if (server.running() && armGetSystemTick() >= heartbeatAt) {
            auto state = server.status();
            state["pid"] = processId;
            state["version"] = LOCALBOX_VERSION;
            state["heartbeatTick"] = armGetSystemTick();
            state["uptimeSeconds"] = armTicksToNs(armGetSystemTick() - started) / 1000000000ULL;
            state["heap"] = g_heap_size;
            writeStatus(state);
            log("Сервер работает: PID=" + std::to_string(processId) + ", комнат=" + std::to_string(state["rooms"].size()));
            heartbeatAt = armGetSystemTick() + armNsToTicks(30000000000ULL);
        }
        svcSleepThread(2000000000ULL);
    }
    return 0;
}
