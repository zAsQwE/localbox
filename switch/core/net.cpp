#include "net.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace lbx {

bool setNonBlocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void closeSocket(int fd) {
    if (fd < 0) return;
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);
}

int listenOn(int port, std::string& error) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { error = std::strerror(errno); return -1; }
    int yes = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 || ::listen(fd, 64) < 0 || !setNonBlocking(fd)) {
        error = std::strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

std::string localAddress() {
#ifdef __SWITCH__
    in_addr address{};
    address.s_addr = static_cast<in_addr_t>(gethostid());
    if (address.s_addr == 0 || address.s_addr == htonl(INADDR_LOOPBACK)) return "";
    char text[INET_ADDRSTRLEN] = {0};
    ::inet_ntop(AF_INET, &address, text, sizeof(text));
    return text;
#else
    // The address used to reach the LAN, found without sending anything (UDP connect only routes).
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return "";
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(53);
    ::inet_pton(AF_INET, "192.168.0.1", &target.sin_addr);
    std::string result;
    if (::connect(fd, reinterpret_cast<sockaddr*>(&target), sizeof(target)) == 0) {
        sockaddr_in self{};
        socklen_t length = sizeof(self);
        if (::getsockname(fd, reinterpret_cast<sockaddr*>(&self), &length) == 0) {
            char text[INET_ADDRSTRLEN] = {0};
            ::inet_ntop(AF_INET, &self.sin_addr, text, sizeof(text));
            result = text;
        }
    }
    ::close(fd);
    return result;
#endif
}

}  // namespace lbx
