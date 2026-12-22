#pragma once
#include <cstdint>
using u64 = unsigned long long;
using u32 = unsigned;
using Result = unsigned;
constexpr unsigned INVALID_HANDLE = 0;
constexpr unsigned CUR_PROCESS_HANDLE = 1;
Result svcGetProcessId(u64 *, unsigned);
Result pmdmntGetApplicationProcessId(u64 *);
constexpr unsigned NcmStorageId_None = 0;
struct NcmProgramLocation {
    u64 program_id;
    unsigned storageID;
};
struct Service {};
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_MODULE(rc) ((rc) & 511)
#define R_DESCRIPTION(rc) ((rc) >> 9)
Result svcGetSystemInfo(u64 *, unsigned, unsigned, unsigned);
Result pmdmntGetProcessId(u64 *, u64);
Result pmshellLaunchProgram(unsigned, const NcmProgramLocation *, u64 *);
Result pmshellTerminateProgram(u64);
Result smGetService(Service *, const char *);
Result serviceDispatch(Service *, unsigned);
void serviceClose(Service *);

using SplConfigItem = unsigned;
Result splInitialize();
void splExit();
Result splGetConfig(SplConfigItem, u64 *);
