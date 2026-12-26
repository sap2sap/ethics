#pragma once

#include <filesystem>
#include <string>

namespace wm {

struct ConfigWatcher {
    int fd = -1;
    std::filesystem::path dir_path;
    std::string target_name;
    int debounce_ms = 100;
    bool pending = false;
    long long pending_since_ms = 0;
};

bool watcher_init(ConfigWatcher& w, const std::filesystem::path& target_path, int debounce_ms = 100);
void watcher_destroy(ConfigWatcher& w);
int watcher_fd(const ConfigWatcher& w);
bool watcher_dispatch(ConfigWatcher& w);
int watcher_timeout_ms(const ConfigWatcher& w);

} // namespace wm
