/*
 * Copyright (c) Mary Guillemard <mary@mary.zone>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "networkmitm_ssl_for_system_service_impl.hpp"
#include "networkmitm_ssl_service_impl.hpp"
#include "networkmitm_utils.hpp"
#include "jackbox_titles.hpp"
#include <stratosphere.hpp>
#include <cstdlib>

namespace ams {
namespace impl {
#define AMS_DEFINE_SYSTEM_THREAD(__AMS_THREAD_PRIORITY__, __AMS_MODULE__,      \
                                 __AMS_THREAD_NAME__)                          \
    constexpr inline const ::ams::impl::SystemThreadDefinition                 \
        SystemThreadDefinition_##__AMS_MODULE__##_##__AMS_THREAD_NAME__ = {    \
            __AMS_THREAD_PRIORITY__,                                           \
            "ams." #__AMS_MODULE__ "." #__AMS_THREAD_NAME__}

AMS_DEFINE_SYSTEM_THREAD(10, network_mitm, Main);

#undef AMS_DEFINE_SYSTEM_THREAD
} // namespace impl

namespace diag::impl {
void ReplaceDefaultLogObserver(LogObserver observer);
void ResetDefaultLogObserver();
} // namespace diag::impl

namespace ssl {

constinit u8 g_fs_heap_memory[32_KB];
constinit lmem::HeapHandle g_fs_heap_handle;

void *AllocateForFs(size_t size) {
    return lmem::AllocateFromExpHeap(g_fs_heap_handle, size);
}

void DeallocateForFs(void *p, size_t size) {
    AMS_UNUSED(size);
    return lmem::FreeToExpHeap(g_fs_heap_handle, p);
}

void InitializeFsHeap() {
    g_fs_heap_handle = lmem::CreateExpHeap(
        g_fs_heap_memory, sizeof(g_fs_heap_memory), lmem::CreateOption_None);
}

void FinalizeFsHeap() { lmem::DestroyExpHeap(g_fs_heap_handle); }
} // namespace ssl

namespace {
static fs::FileHandle g_logger_file;
static s64 g_logger_file_ofs;
constinit os::SdkMutex g_logger_file_mutex;

void LogFileLogObserver(const diag::LogMetaData &meta,
                        const diag::LogBody &body, void *) {
    AMS_UNUSED(meta);

    std::scoped_lock lk(g_logger_file_mutex);

    R_ABORT_UNLESS(fs::WriteFile(g_logger_file, g_logger_file_ofs, body.message,
                                 body.message_size, fs::WriteOption::Flush));
    g_logger_file_ofs += body.message_size;
}

void InitializeFileLogger() {
    bool dir_exists;
    char path[ams::fs::EntryNameLengthMax + 1];
    util::SNPrintf(path, sizeof(path), "%s:/switch/localbox/",
                   ams::fs::impl::SdCardFileSystemMountName);

    auto result = fs::HasDirectory(&dir_exists, path);
    if (R_FAILED(result)) {
        AMS_ABORT("Cannot access the sdcard!");
    }

    if (!dir_exists) {
        result = fs::CreateDirectory(path);
        if (R_FAILED(result)) {
            AMS_ABORT("Cannot create logs directory on the scard!");
        }
    }

    util::SNPrintf(path, sizeof(path),
                   "%s:/switch/localbox/ssl-trust.log",
                   ams::fs::impl::SdCardFileSystemMountName);

    result = fs::CreateFile(path, 0);
    if (R_FAILED(result) && !fs::ResultPathAlreadyExists::Includes(result)) {
        AMS_ABORT("Cannot create log file!");
    }

    R_ABORT_UNLESS(
        fs::OpenFile(std::addressof(g_logger_file), path, fs::OpenMode_All));

    /* LocalBox: a fresh log every boot. */
    R_ABORT_UNLESS(fs::SetFileSize(g_logger_file, 0));
    g_logger_file_ofs = 0;

    diag::impl::ReplaceDefaultLogObserver(LogFileLogObserver);
}

void FinalizeFileLogger() {
    diag::impl::ResetDefaultLogObserver();

    fs::CloseFile(g_logger_file);
}
} // namespace

namespace {
/* TODO: Use an ExpHeap and see if we need less/more */
/* LocalBox: only Jackbox games are intercepted, so a smaller heap and fewer threads are enough
   (the system memory pool is shared with Nintendo's services). */
constexpr size_t MallocBufferSize = 512_KB;
alignas(os::MemoryPageSize) constinit u8 g_malloc_buffer[MallocBufferSize];
} // namespace

namespace init {

void InitializeSystemModule() {
    /* Initialize fs heap. */
    ssl::InitializeFsHeap();

    /* Initialize our connection to sm. */
    R_ABORT_UNLESS(sm::Initialize());

    /* Initialize fs. */
    fs::InitializeForSystem();
    fs::SetAllocator(ssl::AllocateForFs, ssl::DeallocateForFs);
    fs::SetEnabledAutoAbort(false);

    cfg::WaitSdCardInitialized();

    R_ABORT_UNLESS(fs::MountSdCard(ams::fs::impl::SdCardFileSystemMountName));

    /* Initialize logger early */
    // FIXME: Broken rn and cause memory corruption even on hello world.
    // ams::lm::Initialize();
    InitializeFileLogger();

    /* Initialize settings */
    R_ABORT_UNLESS((Result)::setsysInitialize());

    /* Initialize time for file dating :3 */
    R_ABORT_UNLESS((Result)::timeInitialize());
}

void FinalizeSystemModule() {
    timeExit();

    setsysExit();

    FinalizeFileLogger();

    // TODO: fs finalize?

    // ams::lm::Finalize();

    /* Close sm session */
    R_ABORT_UNLESS(sm::Finalize());

    /* Finalize the fs heap */
    ssl::FinalizeFsHeap();
}

void Startup() {
    /* Initialize the global malloc allocator. */
    init::InitializeAllocator(g_malloc_buffer, sizeof(g_malloc_buffer));
}

} // namespace init

/* LocalBox: the module only adds the LocalBox CA for Jackbox games. It never records traffic,
   never intercepts other programs and never switches certificate verification off. */
bool ShouldSslMitm() { return true; }
bool ShouldDumpSslTraffic() { return false; }
bool ShouldMitmAll() { return false; }
bool ShouldDisableSslVerification() { return false; }

namespace ssl::sf::impl {
const int CAKeyStorageSize = 0x1000;
constinit u8 g_ca_public_key_storage_pem[CAKeyStorageSize];
constinit u8 g_ca_public_key_storage_der[CAKeyStorageSize];
Span<uint8_t> g_ca_certificate_public_key_pem;
Span<uint8_t> g_ca_certificate_public_key_der = Span<uint8_t>();
bool g_should_dump_ssl_traffic;
bool g_should_mitm_all;
bool g_should_disable_ssl_verification;
PcapLinkType g_link_type;

enum PortIndex {
    PortIndex_SslMitm,
    PortIndex_SslSystemMitm,
    PortIndex_Count,
};

constexpr sm::ServiceName MitmSslServiceName = sm::ServiceName::Encode("ssl");
constexpr sm::ServiceName MitmSslSystemServiceName =
    sm::ServiceName::Encode("ssl:s");

/* LocalBox: sized for a few Jackbox games, not every program on the console (network_mitm's
   0x10000-byte pointer buffers for 62 sessions in two managers took ~10 MB of the small system
   memory pool, so the module could not even start). Clients ask for the pointer buffer size and
   send bigger buffers another way. */
constexpr size_t MaxMitmSessions = 16;
struct ServerOptions {
    static constexpr size_t PointerBufferSize = 0x1000;
    static constexpr size_t MaxDomains = 0x10;
    static constexpr size_t MaxDomainObjects = 0x400;
    static constexpr bool CanDeferInvokeRequest = false;
    static constexpr bool CanManageMitmServers = true;
};

class ServerManager final
    : public ams::sf::hipc::ServerManager<PortIndex_Count, ServerOptions, MaxMitmSessions> {
  private:
    virtual Result OnNeedsToAccept(int port_index, Server *server) override;
};

ServerManager g_server_manager_for_user;
ServerManager g_server_manager_for_system;

Result ServerManager::OnNeedsToAccept(int port_index, Server *server) {
    AMS_LOG("OnNeedsToAccept\n");

    /* Acknowledge the mitm session. */
    std::shared_ptr<::Service> forward_service;
    sm::MitmProcessInfo client_info;
    server->AcknowledgeMitmSession(std::addressof(forward_service),
                                   std::addressof(client_info));

    switch (port_index) {
    case PortIndex_SslMitm:
        AMS_LOG("AcceptMitmImpl SSL titleid: %lx\n",
                (u64)client_info.program_id);
        R_RETURN(this->AcceptMitmImpl(
            server,
            ams::sf::CreateSharedObjectEmplaced<ISslService, SslServiceImpl>(
                decltype(forward_service)(forward_service), client_info,
                g_should_dump_ssl_traffic, g_link_type,
                g_ca_certificate_public_key_der),
            forward_service));
    case PortIndex_SslSystemMitm:
        AMS_LOG("AcceptMitmImpl SSL SYSTEM titleid: %lx\n",
                (u64)client_info.program_id);
        R_RETURN(this->AcceptMitmImpl(
            server,
            ams::sf::CreateSharedObjectEmplaced<ISslServiceForSystem,
                                                SslServiceForSystemImpl>(
                decltype(forward_service)(forward_service), client_info,
                g_should_dump_ssl_traffic, g_link_type,
                g_ca_certificate_public_key_der),
            forward_service));
        AMS_UNREACHABLE_DEFAULT_CASE();
    }
}

constexpr size_t TotalThreads = 3;
static_assert(TotalThreads >= 1, "TotalThreads");
constexpr size_t NumExtraThreads = TotalThreads - 1;
constexpr size_t ThreadStackSize = 0x8000;
alignas(os::MemoryPageSize) u8
    g_extra_thread_stacks[NumExtraThreads][ThreadStackSize];

os::ThreadType g_extra_threads[NumExtraThreads];

void LoopServerThreadForUser(void *) {
    /* Loop forever, servicing our user service. */
    g_server_manager_for_user.LoopProcess();
}

void LoopServerThreadForSystem(void *) {
    /* Loop forever, servicing our system service. */
    g_server_manager_for_system.LoopProcess();
}

void ProcessForServerOnAllThreads() {
    bool has_system_manager = hos::GetVersion() >= hos::Version_15_0_0;

    /* Initialize threads. */
    if constexpr (NumExtraThreads > 0) {
        const s32 priority =
            os::GetThreadCurrentPriority(os::GetCurrentThread());
        for (size_t i = 0; i < NumExtraThreads; i++) {
            if (has_system_manager) {
                R_ABORT_UNLESS(os::CreateThread(
                    g_extra_threads + i,
                    i % 2 ? LoopServerThreadForUser : LoopServerThreadForSystem,
                    nullptr, g_extra_thread_stacks[i], ThreadStackSize,
                    priority));
            } else {
                R_ABORT_UNLESS(os::CreateThread(
                    g_extra_threads + i, LoopServerThreadForUser, nullptr,
                    g_extra_thread_stacks[i], ThreadStackSize, priority));
            }
        }
    }

    /* Start extra threads. */
    if constexpr (NumExtraThreads > 0) {
        for (size_t i = 0; i < NumExtraThreads; i++) {
            os::StartThread(g_extra_threads + i);
        }
    }

    /* Loop this thread. */
    if (has_system_manager)
        LoopServerThreadForSystem(nullptr);
    else
        LoopServerThreadForUser(nullptr);

    /* Wait for extra threads to finish. */
    if constexpr (NumExtraThreads > 0) {
        for (size_t i = 0; i < NumExtraThreads; i++) {
            os::WaitThread(g_extra_threads + i);
        }
    }
}

Result ReadFileToBuffer(const char *path, void *buffer, size_t buffer_size,
                        size_t &out_size) {
    /* Open the value file. */
    fs::FileHandle file;
    R_TRY(fs::OpenFile(std::addressof(file), path, fs::OpenMode_Read));
    ON_SCOPE_EXIT { fs::CloseFile(file); };

    /* Get the value size. */
    s64 file_size;
    R_TRY(fs::GetFileSize(std::addressof(file_size), file));

    /* Ensure there's enough space for the value. */
    R_UNLESS(file_size <= static_cast<s64>(buffer_size),
             kvdb::ResultBufferInsufficient());

    /* Read the value. */
    const size_t value_size = static_cast<size_t>(file_size);
    R_TRY(fs::ReadFile(file, 0, buffer, value_size));
    out_size = value_size;

    R_SUCCEED();
}

void LoadTrustedTitles();

void Initialize(bool should_dump_ssl_traffic, bool should_mitm_all,
                bool should_disable_ssl_verification) {
    g_ca_certificate_public_key_pem = MakeSpan(
        g_ca_public_key_storage_pem, sizeof(g_ca_public_key_storage_pem));
    g_should_dump_ssl_traffic = should_dump_ssl_traffic;
    g_should_mitm_all = should_mitm_all;
    g_should_disable_ssl_verification = should_disable_ssl_verification;
    g_link_type = PcapLinkType::User;

    char pcap_link_type[16];
    auto read_size = settings::fwdbg::GetSettingsItemValue(
        pcap_link_type, sizeof(pcap_link_type), "network_mitm",
        "pcap_link_type");

    if (read_size != 0) {
        if (!strcmp(pcap_link_type, "user")) {
            g_link_type = PcapLinkType::User;
        } else if (!strcmp(pcap_link_type, "ip")) {
            g_link_type = PcapLinkType::Ip;
        } else if (!strcmp(pcap_link_type, "ethernet")) {
            g_link_type = PcapLinkType::Ethernet;
        }
    }

    LoadTrustedTitles();
    GetLocalBoxCa();
}

/* Jackbox games released on the Switch: LocalBox's shared table (switch/shared/jackbox_titles.hpp).
   More ids can be added, one hex id per line, in ssl-trust-titles.txt (the launcher does this for
   Jackbox games it finds by name). */
constexpr size_t MaxExtraTitles = 64;
constinit u64 g_extra_titles[MaxExtraTitles];
constinit size_t g_extra_title_count = 0;

void LoadTrustedTitles() {
    char text[0x1000];
    size_t size = 0;
    char path[ams::fs::EntryNameLengthMax + 1];
    util::SNPrintf(path, sizeof(path), "%s:/switch/localbox/ssl-trust-titles.txt",
                   ams::fs::impl::SdCardFileSystemMountName);
    if (R_FAILED(ReadFileToBuffer(path, text, sizeof(text) - 1, size))) {
        return;
    }
    text[size] = 0;
    char *p = text;
    while (*p && g_extra_title_count < MaxExtraTitles) {
        char *end = nullptr;
        u64 id = std::strtoull(p, std::addressof(end), 16);
        if (end != p && id != 0) {
            g_extra_titles[g_extra_title_count++] = id;
            AMS_LOG("Extra title from ssl-trust-titles.txt: %016lx\n", id);
        }
        while (*end && *end != '\n') end++;
        p = *end ? end + 1 : end;
    }
}

constinit os::SdkMutex g_titles_mutex;

bool IsTrustedTitle(u64 program_id) {
    std::scoped_lock lk(g_titles_mutex);
    if (::app::findJackboxTitle(program_id) != nullptr) return true;
    // The launcher can discover another title while this module is already running.
    g_extra_title_count = 0;
    LoadTrustedTitles();
    for (size_t i = 0; i < g_extra_title_count; i++) {
        if (g_extra_titles[i] == program_id) return true;
    }
    return false;
}

constinit os::SdkMutex g_ca_mutex;

std::vector<uint8_t> GetLocalBoxCa() {
    std::scoped_lock lk(g_ca_mutex);
    // Reload for new TLS contexts when the overlay switches local/remote CA.
    char path[ams::fs::EntryNameLengthMax + 1];
    util::SNPrintf(path, sizeof(path), "%s:/switch/localbox/certs/active-ca.pem",
                   ams::fs::impl::SdCardFileSystemMountName);
    size_t out_size = 0;
    if (R_FAILED(ReadFileToBuffer(path, g_ca_public_key_storage_pem,
                                  sizeof(g_ca_public_key_storage_pem), out_size))) {
        return {};   /* not made yet: try again on the next context */
    }
    Span<uint8_t> der = MakeSpan(g_ca_public_key_storage_der, sizeof(g_ca_public_key_storage_der));
    size_t der_size = 0;
    if (!ConvertPemToDer(MakeSpan(g_ca_public_key_storage_pem, out_size), der, der_size)) {
        AMS_LOG("localbox-ca.pem is not a PEM certificate\n");
        return {};
    }
    AMS_LOG("LocalBox CA loaded (%zu bytes)\n", der_size);
    return {g_ca_public_key_storage_der, g_ca_public_key_storage_der + der_size};
}
} // namespace ssl::sf::impl

void Main() {
    /* Set thread name. */
    os::SetThreadNamePointer(os::GetCurrentThread(),
                             AMS_GET_SYSTEM_THREAD_NAME(network_mitm, Main));
    AMS_ASSERT(os::GetThreadPriority(os::GetCurrentThread()) ==
               AMS_GET_SYSTEM_THREAD_PRIORITY(network_mitm, Main));

    if (!ShouldSslMitm()) {
        AMS_LOG("network_mitm is disabled by configuration.\n");

        return;
    }

    using namespace ams::ssl::sf::impl;

    AMS_LOG("LocalBox ssl-trust (based on network_mitm) enabled\n");
    const bool should_dump_ssl_traffic = ShouldDumpSslTraffic();
    const bool should_mitm_all = ShouldMitmAll();
    const bool should_disable_ssl_verification = ShouldDisableSslVerification();
    Initialize(should_dump_ssl_traffic, should_mitm_all,
               should_disable_ssl_verification);

    if (should_mitm_all) {
        AMS_LOG("MITM enabled on all users\n");
    }

    if (should_disable_ssl_verification) {
        AMS_LOG("SSL verification will be forcefully disabled\n");
    }

    if (!should_dump_ssl_traffic) {
        AMS_LOG("SSL service traffic dumping disabled\n");
    }

    /* Create mitm servers. */
    R_ABORT_UNLESS(
        (g_server_manager_for_user.RegisterMitmServer<SslServiceImpl>(
            PortIndex_SslMitm, MitmSslServiceName)));

    if (hos::GetVersion() >= hos::Version_15_0_0) {
        R_ABORT_UNLESS(
            (g_server_manager_for_system.RegisterMitmServer<SslServiceImpl>(
                PortIndex_SslSystemMitm, MitmSslSystemServiceName)));
    }

    /* Loop forever, servicing our services. */
    AMS_LOG("Accepting requests.\n");
    ProcessForServerOnAllThreads();
}

} // namespace ams
