// LocalBox for Switch — downloading the web client to the SD card (needs internet once;
// afterwards the server works offline).
#pragma once

#include <atomic>
#include <mutex>
#include <string>

namespace app {

struct DownloadState {
    std::mutex mu;
    std::string stage;              // what is happening, for the screen
    long long now = 0, total = 0;   // bytes of the current step
    bool running = false, finished = false, ok = false;
    std::string error;
    std::atomic<bool> cancel{false};

    void set(const std::string& text, long long done = 0, long long size = 0) {
        std::lock_guard<std::mutex> lock(mu);
        stage = text; now = done; total = size;
    }
};

// English client (always: the Russian one falls back to it for missing files) and, when
// `russian`, the Russian client from the LocalBox release with its SHA-256 checked.
void downloadClients(bool russian, bool english, DownloadState& state);

}  // namespace app
