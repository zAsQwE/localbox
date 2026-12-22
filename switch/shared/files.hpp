#pragma once
#include <cerrno>
#include <cstdio>
#include <string>

namespace app {
// Horizon's RenameFile cannot overwrite a destination. Keep the previous file
// recoverable until the new one is in place; POSIX uses its atomic rename.
inline bool replaceFile(const std::string& temporary, const std::string& target) {
    if (std::rename(temporary.c_str(), target.c_str()) == 0) return true;
    if (errno != EEXIST) return false;
    const std::string backup = target + ".bak";
    if (std::remove(backup.c_str()) != 0 && errno != ENOENT) return false;
    if (std::rename(target.c_str(), backup.c_str()) != 0) return false;
    if (std::rename(temporary.c_str(), target.c_str()) != 0) {
        std::rename(backup.c_str(), target.c_str());
        return false;
    }
    std::remove(backup.c_str());
    return true;
}
} // namespace app
