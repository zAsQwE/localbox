#pragma once
#include <string>
namespace lbx {
namespace client_detail {
inline constexpr const char *kRewriteHosts[] = {
    "ecast-prod-use2.jackboxgames.com",
    "ecast.jackboxgames.com",
    "blobcast.jackboxgames.com",
    "jb-ecast.klucva.ru",
    "server.rujackbox.loamfy.com",
    "jack.nevpn2.fenst4r.live",
    "jack.fenst4r.live",
    "ecast.jackbox.tv",
    "blobcast.jackbox.tv",
    "api.jackbox.tv",
    "bc.jackbox.tv",
    "dev.jackbox.tv",
    "www.jackbox.tv",
    "jackbox.tv",
    "www.jackbox.ru",
    "jackbox.ru",
    "www.jackbox.fun",
    "jackbox.fun",
    "www.jackbox.su",
    "jackbox.su",
};

}
// Rewrites through bounded buffers and temporary files, never loading a complete bundle.
bool rewriteClientFile(const std::string &source, const std::string &destination, const std::string &authority,
                       bool secure, std::string &error);
} // namespace lbx
