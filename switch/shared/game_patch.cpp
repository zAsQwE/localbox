#include "game_patch.hpp"
#include "files.hpp"
#include "routing.hpp"
#include "settings.hpp"
#include "third_party/json.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <map>
#include <set>
#include <sys/stat.h>

namespace app {
namespace {
using json = nlohmann::json;
bool safe(const std::string &path) {
    if (path.empty() || path.front() == '/' || path.find('\\') != std::string::npos ||
        path.find(':') != std::string::npos)
        return false;
    size_t p = 0;
    while (p <= path.size()) {
        size_t end = path.find('/', p);
        auto part = path.substr(p, end - p);
        if (part.empty() || part == "." || part == "..")
            return false;
        if (end == std::string::npos)
            break;
        p = end + 1;
    }
    return true;
}
bool write(const std::string &path, const std::string &data) {
    if (!makeDirs(path.substr(0, path.find_last_of('/'))))
        return false;
    auto tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = std::fclose(f) == 0 && ok;
    return ok && replaceFile(tmp, path);
}
bool sameFile(const std::string &a, const std::string &b) {
    struct stat first{}, second{};
    if (::stat(a.c_str(), &first) != 0 || ::stat(b.c_str(), &second) != 0 || first.st_size != second.st_size)
        return false;
    FILE *left = std::fopen(a.c_str(), "rb");
    FILE *right = std::fopen(b.c_str(), "rb");
    if (!left || !right) {
        if (left)
            std::fclose(left);
        if (right)
            std::fclose(right);
        return false;
    }
    char x[4096], y[4096];
    bool equal = true;
    for (;;) {
        size_t n = std::fread(x, 1, sizeof(x), left), m = std::fread(y, 1, sizeof(y), right);
        if (n != m || std::memcmp(x, y, n) != 0) {
            equal = false;
            break;
        }
        if (n == 0)
            break;
    }
    equal = equal && !std::ferror(left) && !std::ferror(right);
    std::fclose(left);
    std::fclose(right);
    return equal;
}
bool copyFile(const std::string &source, const std::string &destination) {
    if (!makeDirs(destination.substr(0, destination.find_last_of('/'))))
        return false;
    FILE *in = std::fopen(source.c_str(), "rb");
    if (!in)
        return false;
    auto temporary = destination + ".tmp";
    FILE *out = std::fopen(temporary.c_str(), "wb");
    if (!out) {
        std::fclose(in);
        return false;
    }
    char buffer[4096];
    size_t n;
    bool ok = true;
    while ((n = std::fread(buffer, 1, sizeof(buffer), in)) > 0)
        if (std::fwrite(buffer, 1, n, out) != n) {
            ok = false;
            break;
        }
    ok = ok && !std::ferror(in);
    std::fclose(in);
    ok = std::fclose(out) == 0 && ok;
    if (!ok) {
        std::remove(temporary.c_str());
        return false;
    }
    return replaceFile(temporary, destination);
}
std::vector<std::string> children(const std::string &path, bool dirs) {
    std::vector<std::string> out;
    if (DIR *d = opendir(path.c_str())) {
        while (auto *e = readdir(d)) {
            if (e->d_name[0] == '.')
                continue;
            struct stat s{};
            std::string p = path + "/" + e->d_name;
            if (stat(p.c_str(), &s) == 0 && bool(S_ISDIR(s.st_mode)) == dirs)
                out.push_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}
std::string effective(const std::vector<std::string> &roots, const std::string &relative) {
    for (const auto &root : roots)
        if (exists(root + "/" + relative))
            return root + "/" + relative;
    return {};
}
json manifest(const std::string &backup, std::string &error) {
    std::string text;
    if (!readPatchFile(backup + "/manifest.json", text, 128 * 1024)) {
        error = "не удалось прочитать журнал патча";
        return {};
    }
    auto data = json::parse(text, nullptr, false);
    if (!data.is_object() || !data.contains("files") || !data["files"].is_array() || data["files"].size() > 128) {
        error = "повреждён журнал патча";
        return {};
    }
    std::set<std::string> seen;
    for (const auto &f : data["files"])
        if (!f.is_object() || !f.contains("path") || !f["path"].is_string() || !safe(f["path"].get<std::string>()) ||
            !seen.insert(f["path"].get<std::string>()).second || !f.contains("original") ||
            !f["original"].is_boolean()) {
            error = "неверный путь в журнале патча";
            return {};
        }
    return data;
}
} // namespace
bool readPatchFile(const std::string &file, std::string &data, size_t limit) {
    FILE *f = std::fopen(file.c_str(), "rb");
    if (!f)
        return false;
    data.clear();
    char b[16384];
    size_t n;
    while ((n = std::fread(b, 1, sizeof(b), f)) > 0) {
        if (n > limit - data.size()) {
            std::fclose(f);
            return false;
        }
        data.append(b, n);
    }
    bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}
bool patchGameConfig(const std::string &input, const std::string &address, std::string &output, std::string &error) {
    if (!validServerAddress(address)) {
        error = "нужен IPv4 без порта";
        return false;
    }
    auto cfg = json::parse(input, nullptr, false);
    if (!cfg.is_object() || (!cfg.contains("serverUrl") && !cfg.contains("gameName"))) {
        error = "неизвестная конфигурация игры";
        return false;
    }
    cfg["serverUrl"] = address;
    cfg["protocol"] = "http";
    output = cfg.dump(2) + "\n";
    return true;
}
bool planGamePatch(const std::vector<std::string> &roots, const std::string &address, std::vector<PatchFile> &plan,
                   std::string &error) {
    plan.clear();
    std::set<std::string> dirs{""};
    for (const auto &root : roots)
        for (const auto &game : children(root + "/games", true))
            dirs.insert("games/" + game);
    unsigned swfs = 0, configs = 0;
    for (const auto &dir : dirs) {
        std::string prefix = dir.empty() ? "" : dir + "/";
        for (const auto *name : {"config.jet", "jbg.config.jet"}) {
            auto rel = prefix + name;
            auto file = effective(roots, rel);
            if (file.empty())
                continue;
            std::string in, out;
            if (!readPatchFile(file, in, 1024 * 1024) || !patchGameConfig(in, address, out, error)) {
                error = rel + ": " + error;
                return false;
            }
            plan.push_back({rel, std::move(out)});
            ++configs;
        }
        std::set<std::string> files;
        for (const auto &root : roots)
            for (const auto &name : children(root + "/" + dir, false))
                if (name.size() > 4 && name.compare(name.size() - 4, 4, ".swf") == 0)
                    files.insert(name);
        for (const auto &name : files) {
            auto rel = prefix + name;
            std::string in, out, why;
            unsigned changes = 0;
            if (!readPatchFile(effective(roots, rel), in)) {
                error = "не удалось прочитать " + rel;
                return false;
            }
            if (patchSwf(in, out, changes, why)) {
                plan.push_back({rel, std::move(out)});
                ++swfs;
            } else if (why != "совместимый WSClient не найден") {
                error = rel + ": " + why;
                return false;
            }
        }
    }
    if (!configs || !swfs) {
        error = "не найдены обе части патча: конфигурация и совместимый WebSocket-клиент";
        plan.clear();
        return false;
    }
    size_t totalBytes = 0;
    for (const auto &file : plan)
        totalBytes += file.data.size();
    if (totalBytes > 64 * 1024 * 1024) {
        error = "патч превышает 64 МБ; используйте сборку на ПК";
        plan.clear();
        return false;
    }
    if (plan.size() > 128) {
        error = "слишком много файлов патча";
        plan.clear();
        return false;
    }
    return true;
}
bool currentGamePatch(const std::string &backup) {
    std::string error;
    auto data = manifest(backup, error);
    return data.is_object() && data.contains("profile") && data["profile"] == 2;
}
bool hasGamePatch(const std::string &backup) { return exists(backup + "/manifest.json"); }
bool removeGamePatch(const std::string &romfs, const std::string &backup, std::string &error) {
    if (!hasGamePatch(backup))
        return true;
    auto data = manifest(backup, error);
    if (!data.is_object())
        return false;
    struct Restore {
        std::string relative;
        bool existed;
    };
    std::vector<Restore> files;
    for (const auto &f : data["files"]) {
        std::string rel = f["path"];
        bool had = f["original"];
        const auto applied = backup + "/applied/" + rel;
        const auto original = backup + "/original/" + rel;
        const auto current = romfs + "/" + rel;
        if (!exists(applied) || (had && !exists(original))) {
            error = "отсутствует резервная копия " + rel;
            return false;
        }
        if (exists(current) && !sameFile(current, applied) && (!had || !sameFile(current, original)) &&
            !sameFile(current, backup + "/pending/" + rel)) {
            error = "файл изменён после LocalBox: " + rel + ". Сохраните его отдельно перед снятием патча";
            return false;
        }
        files.push_back({rel, had});
    }
    for (const auto &f : files) {
        auto file = romfs + "/" + f.relative;
        if (f.existed ? !copyFile(backup + "/original/" + f.relative, file)
                      : (exists(file) && std::remove(file.c_str()) != 0)) {
            error = "не удалось восстановить " + f.relative;
            return false;
        }
    }
    if (!removeTree(backup)) {
        error = "не удалось очистить журнал патча";
        return false;
    }
    return true;
}
bool applyGamePatch(const std::string &romfs, const std::string &backup, const std::vector<PatchFile> &plan,
                    std::string &error) {
    if (plan.empty() || plan.size() > 128) {
        error = "пустой или слишком большой патч";
        return false;
    }
    std::set<std::string> paths;
    for (const auto &f : plan)
        if (!safe(f.relative) || !paths.insert(f.relative).second) {
            error = "неверный путь патча";
            return false;
        }
    if (!removeGamePatch(romfs, backup, error))
        return false;
    json data = {{"format", 1}, {"profile", 2}, {"files", json::array()}};
    for (const auto &f : plan) {
        std::string original;
        bool had = exists(romfs + "/" + f.relative);
        if ((had && (!readPatchFile(romfs + "/" + f.relative, original) ||
                     !write(backup + "/original/" + f.relative, original))) ||
            !write(backup + "/applied/" + f.relative, f.data)) {
            error = "не удалось сохранить резервную копию " + f.relative;
            return false;
        }
        data["files"].push_back({{"path", f.relative}, {"original", had}});
    }
    if (!write(backup + "/manifest.json", data.dump(2))) {
        error = "не удалось записать журнал патча";
        return false;
    }
    for (const auto &f : plan)
        if (!write(romfs + "/" + f.relative, f.data)) {
            error = "не удалось записать патч " + f.relative;
            std::string rollback;
            if (!removeGamePatch(romfs, backup, rollback))
                error += "; " + rollback;
            return false;
        }
    return true;
}
bool updateGamePatch(const std::string &romfs, const std::string &backup, const std::string &address,
                     std::string &error) {
    auto data = manifest(backup, error);
    if (!data.is_object())
        return false;
    if (exists(backup + "/update.json")) {
        error = "незавершённая смена сервера: сначала отключите LocalBox для восстановления патча";
        return false;
    }
    struct Update {
        std::string relative, content;
    };
    std::vector<Update> updates;
    for (const auto &f : data["files"]) {
        std::string rel = f["path"];
        const auto applied = backup + "/applied/" + rel, current = romfs + "/" + rel;
        if (!sameFile(current, applied)) {
            error = "файл патча отсутствует или изменён: " + rel + ". Сначала снимите патч в LocalBox";
            return false;
        }
        if (rel.size() > 4 && rel.compare(rel.size() - 4, 4, ".jet") == 0) {
            std::string content, patched;
            if (!readPatchFile(applied, content, 1024 * 1024) || !patchGameConfig(content, address, patched, error))
                return false;
            if (content != patched)
                updates.push_back({rel, std::move(patched)});
        }
    }
    if (updates.empty())
        return true;
    const auto pending = backup + "/pending";
    if (exists(pending) && !removeTree(pending)) {
        error = "не удалось очистить временный патч";
        return false;
    }
    json journal = json::array();
    for (const auto &u : updates) {
        if (!write(pending + "/" + u.relative, u.content)) {
            error = "не удалось подготовить смену сервера";
            return false;
        }
        journal.push_back(u.relative);
    }
    if (!write(backup + "/update.json", journal.dump())) {
        error = "не удалось сохранить журнал смены сервера";
        return false;
    }
    for (const auto &u : updates) {
        if (!copyFile(pending + "/" + u.relative, romfs + "/" + u.relative) ||
            !copyFile(pending + "/" + u.relative, backup + "/applied/" + u.relative)) {
            error = "не удалось сменить сервер: " + u.relative + ". Отключите LocalBox для восстановления";
            return false;
        }
    }
    if (std::remove((backup + "/update.json").c_str()) != 0) {
        error = "не удалось завершить журнал смены сервера";
        return false;
    }
    removeTree(pending);
    return true;
}
} // namespace app
