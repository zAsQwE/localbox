// LocalBox for Switch — sockets for the Linux test build and the Switch (libnx) build.
// The server is one event loop over non-blocking sockets: libnx serves only a few blocking
// socket calls at a time, so a thread per connection would stall with several phones.
#pragma once

#include <string>

namespace lbx {

// A non-blocking listening socket on all interfaces, or -1 with `error` set.
int listenOn(int port, std::string& error);
bool setNonBlocking(int fd);
void closeSocket(int fd);
// This device's LAN IPv4 address as text, or "" if unknown.
std::string localAddress();

}  // namespace lbx
