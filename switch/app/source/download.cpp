#include "download.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#include <mbedtls/sha256.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "settings.hpp"
#include "third_party/json.hpp"

namespace app {

namespace {

using json = nlohmann::json;

const char* kEnglishUrl = "https://codeload.github.com/DdejjCAT/jackbox.tv/zip/refs/heads/main";
const char* kReleasesApi = "https://api.github.com/repos/zAsQwE/localbox/releases?per_page=30";
const long long kMaxDownload = 3LL * 1024 * 1024 * 1024;    // 3 GB
const long long kMaxUnpacked = 6LL * 1024 * 1024 * 1024;
const size_t kMaxEntries = 300000;
const char* kMarker = ".localbox-release.json";

struct Transfer {
    DownloadState* state;
    FILE* file = nullptr;
    std::string* text = nullptr;
    mbedtls_sha256_context sha;
    bool hashing = false;
    long long size = 0;
    std::string label;
};

size_t onData(char* data, size_t one, size_t count, void* user) {
    auto* t = static_cast<Transfer*>(user);
    size_t n = one * count;
    t->size += static_cast<long long>(n);
    if (t->size > kMaxDownload) return 0;
    if (t->hashing) mbedtls_sha256_update_ret(&t->sha, reinterpret_cast<const unsigned char*>(data), n);
    if (t->text) { if (t->text->size() + n > 8 * 1024 * 1024) return 0; t->text->append(data, n); return n; }
    return std::fwrite(data, 1, n, t->file);
}

int onProgress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    auto* t = static_cast<Transfer*>(user);
    if (t->file) t->state->set(t->label, static_cast<long long>(now), static_cast<long long>(total));
    return t->state->cancel ? 1 : 0;
}

// GET into a file (and SHA-256) or a string. Empty result = success, otherwise the error.
std::string fetch(const std::string& url, Transfer& t) {
    CURL* curl = curl_easy_init();
    if (!curl) return "curl";
    char error[CURL_ERROR_SIZE] = {0};
    curl_slist* headers = curl_slist_append(nullptr, "Accept: application/vnd.github+json");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LocalBox-Switch");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);   // stalled for a minute = failed
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onData);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &t);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &t);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
    CURLcode code = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (code == CURLE_OK) return "";
    if (t.state->cancel) return "отменено";
    return error[0] ? error : curl_easy_strerror(code);
}

std::string hex(const unsigned char* bytes, size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; i++) { out += digits[bytes[i] >> 4]; out += digits[bytes[i] & 15]; }
    return out;
}

// Downloads `url` to `file`; returns "" or the error. `sha256` receives the hex digest.
std::string downloadFile(const std::string& url, const std::string& file, const std::string& label, DownloadState& state, std::string& sha256) {
    Transfer t;
    t.state = &state;
    t.label = label;
    t.file = std::fopen((file + ".part").c_str(), "wb");
    if (!t.file) return "не удалось записать на SD-карту: " + file;
    mbedtls_sha256_init(&t.sha);
    mbedtls_sha256_starts_ret(&t.sha, 0);
    t.hashing = true;
    std::string error = fetch(url, t);
    unsigned char digest[32];
    mbedtls_sha256_finish_ret(&t.sha, digest);
    mbedtls_sha256_free(&t.sha);
    bool written = std::fclose(t.file) == 0;
    if (error.empty() && !written) error = "SD-карта: ошибка записи";
    if (!error.empty()) { ::remove((file + ".part").c_str()); return error; }
    ::remove(file.c_str());
    if (::rename((file + ".part").c_str(), file.c_str()) != 0) return "SD-карта: не удалось сохранить " + file;
    sha256 = hex(digest, 32);
    return "";
}

// A safe relative path inside the archive (no absolute paths, "..", drive letters, control chars).
bool safeName(const std::string& name) {
    if (name.empty() || name[0] == '/' || name.find('\\') != std::string::npos || name.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start < name.size()) {
        size_t slash = name.find('/', start);
        if (slash == std::string::npos) slash = name.size();
        std::string part = name.substr(start, slash - start);
        if (part == "." || part == "..") return false;
        for (unsigned char c : part) if (c < 0x20) return false;
        start = slash + 1;
    }
    return true;
}

bool ignored(const std::string& name) {
    for (const char* skip : {".git/", "__MACOSX/", "node_modules/"})
        if (name.rfind(skip, 0) == 0 || name.find(std::string("/") + skip) != std::string::npos) return true;
    return name.size() >= 9 && name.compare(name.size() - 9, 9, ".DS_Store") == 0;
}

archive* openZip(const std::string& file) {
    archive* a = archive_read_new();
    archive_read_support_format_zip(a);
    if (archive_read_open_filename(a, file.c_str(), 1 << 16) != ARCHIVE_OK) { archive_read_free(a); return nullptr; }
    return a;
}

// Finds the one folder that holds index.html and main/ (the zip may wrap it in a folder).
std::string findRoot(const std::string& file, std::string& error) {
    archive* a = openZip(file);
    if (!a) { error = "архив повреждён"; return ""; }
    std::set<std::string> names;
    long long unpacked = 0;
    archive_entry* entry;
    int status;
    while ((status = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        std::string name = archive_entry_pathname(entry) ? archive_entry_pathname(entry) : "";
        if (!safeName(name)) { error = "недопустимый путь в архиве: " + name; break; }
        if (archive_entry_filetype(entry) == AE_IFLNK) { error = "архив содержит ссылку: " + name; break; }
        unpacked += archive_entry_size(entry);
        if (names.size() > kMaxEntries || unpacked > kMaxUnpacked) { error = "архив слишком большой"; break; }
        names.insert(name);
        archive_read_data_skip(a);
    }
    if (error.empty() && status != ARCHIVE_EOF) error = std::string("архив повреждён: ") + (archive_error_string(a) ? archive_error_string(a) : "");
    archive_read_free(a);
    if (!error.empty()) return "";
    std::vector<std::string> roots;
    for (auto& name : names) {
        size_t n = name.size();
        if (n >= 10 && name.compare(n - 10, 10, "index.html") == 0 && (n == 10 || name[n - 11] == '/')) {
            std::string prefix = name.substr(0, n - 10);
            auto it = names.lower_bound(prefix + "main/");
            if (it != names.end() && it->rfind(prefix + "main/", 0) == 0) roots.push_back(prefix);
        }
    }
    if (roots.size() != 1) { error = "в архиве нужна одна папка с index.html и main/"; return ""; }
    return roots[0];
}

std::string extract(const std::string& file, const std::string& root, const std::string& target, const std::string& label, DownloadState& state) {
    archive* a = openZip(file);
    if (!a) return "архив повреждён";
    removeTree(target);
    if (!makeDirs(target)) { archive_read_free(a); return "не удалось создать " + target; }
    archive_entry* entry;
    std::vector<char> buffer(1 << 16);
    long long count = 0;
    std::string error;
    while (archive_read_next_header(a, &entry) == ARCHIVE_OK) {
        if (state.cancel) { error = "отменено"; break; }
        std::string name = archive_entry_pathname(entry) ? archive_entry_pathname(entry) : "";
        if (name.rfind(root, 0) != 0 || ignored(name)) { archive_read_data_skip(a); continue; }
        std::string relative = name.substr(root.size());
        if (relative.empty()) continue;
        std::string out = target + "/" + relative;
        if (archive_entry_filetype(entry) == AE_IFDIR) { makeDirs(out); continue; }
        if (archive_entry_filetype(entry) != AE_IFREG) { archive_read_data_skip(a); continue; }
        size_t slash = out.find_last_of('/');
        makeDirs(out.substr(0, slash));
        FILE* f = std::fopen(out.c_str(), "wb");
        if (!f) { error = "не удалось записать " + relative; break; }
        la_ssize_t n;
        while ((n = archive_read_data(a, buffer.data(), buffer.size())) > 0) {
            if (std::fwrite(buffer.data(), 1, size_t(n), f) != size_t(n)) { n = -1; break; }
        }
        bool ok = std::fclose(f) == 0 && n == 0;
        if (!ok) { error = "ошибка распаковки: " + relative; break; }
        if (++count % 200 == 0) state.set(label + ": распаковано " + std::to_string(count) + " файлов");
    }
    archive_read_free(a);
    if (!error.empty()) { removeTree(target); return error; }
    return "";
}

// Unpacks a checked client archive into sdmc:/localbox/<folder>, replacing the old one only on success.
std::string unpack(const std::string& zip, const std::string& folder, const std::string& marker, const std::string& label, DownloadState& state) {
    state.set(label + ": проверка архива…");
    std::string error;
    std::string root = findRoot(zip, error);
    if (!error.empty()) return label + ": " + error;
    std::string stage = clientPath(folder + ".new");
    error = extract(zip, root, stage, label, state);
    if (!error.empty()) return label + ": " + error;
    removeTree(clientPath(folder));
    if (::rename(stage.c_str(), clientPath(folder).c_str()) != 0) return label + ": не удалось заменить папку " + folder;
    if (!marker.empty()) {
        if (FILE* f = std::fopen(clientPath(folder + "/" + marker).c_str(), "wb")) std::fclose(f);
    }
    return "";
}

// Downloads, checks and installs one client.
std::string install(const std::string& url, const std::string& expectedSha, const std::string& folder, const std::string& label, DownloadState& state) {
    std::string zip = path("downloads/" + folder + ".zip"), sha;
    makeDirs(path("downloads"));
    std::string error = downloadFile(url, zip, label + ": скачивание", state, sha);
    if (!error.empty()) return label + ": " + error;
    if (!expectedSha.empty() && sha != expectedSha) { ::remove(zip.c_str()); return label + ": SHA-256 не совпала, архив удалён"; }
    error = unpack(zip, folder, ".localbox-download", label, state);
    ::remove(zip.c_str());   // free the SD card
    if (!error.empty()) return error;
    if (!expectedSha.empty()) {
        if (FILE* f = std::fopen(clientPath(folder + "/" + kMarker).c_str(), "wb")) {
            std::string marker = json{{"sha256", expectedSha}}.dump();
            std::fwrite(marker.data(), 1, marker.size(), f);
            std::fclose(f);
        }
    }
    return "";
}

// A client-ru.zip / client.zip the user put into sdmc:/localbox: unpacked without internet,
// then removed (it is as big as the client itself).
bool localArchive(const std::string& folder, const std::string& label, DownloadState& state, std::string& error) {
    std::string zip = clientPath(folder + ".zip");
    if (!exists(zip)) return false;
    error = unpack(zip, folder, "", label + " (из " + folder + ".zip)", state);
    if (error.empty()) ::remove(zip.c_str());
    return true;
}

// A client copied by hand (no LocalBox marker) is the user's: downloads never replace it.
bool ownClient(const std::string& folder) {
    std::string dir = findClient(folder);
    return !dir.empty() && !downloadedClient(dir);
}

// The newest stable LocalBox release with client-ru.zip and its GitHub SHA-256.
std::string russianRelease(DownloadState& state, std::string& url, std::string& sha, std::string& tag) {
    state.set("Русский клиент: ищу последний Release…");
    std::string text;
    Transfer t;
    t.state = &state;
    t.text = &text;
    std::string error = fetch(kReleasesApi, t);
    if (!error.empty()) return "GitHub: " + error;
    json releases = json::parse(text, nullptr, false);
    if (!releases.is_array()) return "GitHub: неожиданный ответ";
    for (auto& release : releases) {
        if (!release.is_object() || release.value("draft", false) || release.value("prerelease", false)) continue;
        for (auto& asset : release.value("assets", json::array())) {
            if (!asset.is_object() || asset.value("name", "") != "client-ru.zip") continue;
            std::string digest = asset.value("digest", "");
            std::string link = asset.value("browser_download_url", "");
            if (digest.rfind("sha256:", 0) != 0 || digest.size() != 71 || link.rfind("https://github.com/zAsQwE/localbox/releases/download/", 0) != 0)
                continue;
            url = link;
            sha = digest.substr(7);
            tag = release.value("tag_name", "");
            return "";
        }
    }
    return "в Releases LocalBox нет client-ru.zip с SHA-256";
}

std::string installedSha(const std::string& folder) {
    std::string dir = findClient(folder);
    if (dir.empty()) return "";
    FILE* f = std::fopen((dir + "/" + kMarker).c_str(), "rb");
    if (!f) return "";
    char buffer[256] = {0};
    size_t n = std::fread(buffer, 1, sizeof(buffer) - 1, f);
    std::fclose(f);
    json marker = json::parse(std::string(buffer, n), nullptr, false);
    return marker.is_object() ? marker.value("sha256", "") : "";
}

}  // namespace

void downloadClients(bool russian, bool english, DownloadState& state) {
    {
        std::lock_guard<std::mutex> lock(state.mu);
        state.running = true; state.finished = false; state.ok = false; state.error.clear();
    }
    state.cancel = false;
    std::string error, done;
    prepareClientsDir();
    if (!makeDirs(kClientsDir)) error = "не удалось создать папку " + std::string(kClientsDir);
    if (error.empty() && english) {
        if (localArchive("client", "Английский клиент", state, error)) done += "английский из архива; ";
        else if (ownClient("client")) done += "английский — свой; ";
        else if (!findClient("client").empty()) done += "английский уже есть; ";
        else if ((error = install(kEnglishUrl, "", "client", "Английский клиент", state)).empty()) done += "английский скачан; ";
    }
    if (error.empty() && russian) {
        if (localArchive("client-ru", "Русский клиент", state, error)) done += "русский из архива";
        else if (ownClient("client-ru")) done += "русский — свой";
        else {
            std::string url, sha, tag;
            error = russianRelease(state, url, sha, tag);
            if (error.empty()) {
                if (installedSha("client-ru") == sha) done += "русский " + tag + " уже установлен";
                else if ((error = install(url, sha, "client-ru", "Русский клиент " + tag, state)).empty()) done += "русский " + tag + " скачан";
            }
        }
    }
    std::lock_guard<std::mutex> lock(state.mu);
    state.running = false;
    state.finished = true;
    state.ok = error.empty();
    state.error = error;
    state.stage = error.empty() ? "Готово: " + done : "Ошибка: " + error;
}

}  // namespace app
