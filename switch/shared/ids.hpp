// LocalBox for Switch — what the launcher and the background modules agree on.
#pragma once

namespace app {

// Background server (sysmodule): sdmc:/atmosphere/contents/4200000000004C42/
constexpr unsigned long long kServerProgramId = 0x4200000000004C42ULL;
// Trust for Jackbox games on this console (ssl mitm): sdmc:/atmosphere/contents/4200000000004C43/
constexpr unsigned long long kSslTrustProgramId = 0x4200000000004C43ULL;

constexpr const char* kServerControlLog = "sdmc:/switch/localbox/server-control.log";
constexpr const char* kServerLog = "sdmc:/switch/localbox/server.log";
// Written by the server on every start/stop: address, open ports and whether 127.0.0.1 answers.
// The launcher reads it instead of asking the server over the network.
constexpr const char* kServerStatus = "sdmc:/switch/localbox/server-status.json";
constexpr const char* kSslTrustLog = "sdmc:/switch/localbox/ssl-trust.log";
// Extra games the trust module adds the CA for (one hex id per line), e.g. Jackbox games not in
// shared/jackbox_titles.hpp that the launcher found by name.
constexpr const char* kSslTrustTitles = "sdmc:/switch/localbox/ssl-trust-titles.txt";
// The trust module is built with Atmosphère-libs for this Atmosphère release and aborts on older
// ones (libstratosphere CheckApiVersion). Keep in step with ssl-trust/build.sh.
constexpr unsigned kSslTrustMinAms[3] = {1, 11, 2};
constexpr const char* kCaCert = "sdmc:/switch/localbox/certs/localbox-ca.pem";
constexpr const char* kCaKey = "sdmc:/switch/localbox/certs/localbox-ca-key.pem";
constexpr const char* kRemoteCaCert = "sdmc:/switch/localbox/certs/remote-ca.pem";
constexpr const char* kActiveCaCert = "sdmc:/switch/localbox/certs/active-ca.pem";

}  // namespace app
