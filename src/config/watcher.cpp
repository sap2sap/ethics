#include "wm/config/watcher.hpp"

#include <cerrno>
#include <cstring>
#include <ctime>
#include <sys/inotify.h>
#include <unistd.h>

namespace wm {

namespace {

long long monotonic_now_ms() {
    struct timespec ts {};
    if (::clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return static_cast<long long>(ts.tv_sec) * 1000LL + ts.tv_nsec / 1000000LL;
}

bool name_matches(const char* name, std::size_t len, const std::string& target_name) {
    if (len == 0) {
        return false;
    }
    const std::size_t actual = ::strnlen(name, len);
    return actual == target_name.size() && std::memcmp(name, target_name.data(), actual) == 0;
}

bool init_impl(ConfigWatcher& w, const std::filesystem::path& target_path, int debounce_ms) {
    watcher_destroy(w);

    if (target_path.filename().empty()) {
        return false;
    }

    std::filesystem::path parent = target_path.parent_path();
    if (parent.empty()) {
        parent = ".";
    }

    const int fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) {
        return false;
    }

    const int wd = ::inotify_add_watch(fd, parent.c_str(),
                                       IN_MOVED_TO | IN_CLOSE_WRITE | IN_CREATE);
    if (wd < 0) {
        ::close(fd);
        return false;
    }

    w.fd = fd;
    w.dir_path = parent;
    w.target_name = target_path.filename().string();
    w.debounce_ms = debounce_ms;
    w.pending = false;
    w.pending_since_ms = 0;
    return true;
}

void drain_events(ConfigWatcher& w) {
    alignas(struct inotify_event) char buffer[4096];
    for (;;) {
        const ssize_t n = ::read(w.fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            break;
        }
        if (n == 0) {
            break;
        }

        std::size_t offset = 0;
        while (offset + sizeof(struct inotify_event) <= static_cast<std::size_t>(n)) {
            struct inotify_event header;
            std::memcpy(&header, buffer + offset, sizeof(header));
            const std::size_t event_size = sizeof(header) + header.len;
            if (offset + event_size > static_cast<std::size_t>(n)) {
                break;
            }
            if (header.len > 0) {
                const char* name = buffer + offset + sizeof(header);
                if (name_matches(name, header.len, w.target_name)) {
                    w.pending = true;
                    w.pending_since_ms = monotonic_now_ms();
                }
            }
            offset += event_size;
        }
    }
}

bool dispatch_impl(ConfigWatcher& w) {
    if (w.fd < 0) {
        return false;
    }
    drain_events(w);
    if (!w.pending) {
        return false;
    }
    const long long elapsed = monotonic_now_ms() - w.pending_since_ms;
    if (elapsed >= static_cast<long long>(w.debounce_ms)) {
        w.pending = false;
        return true;
    }
    return false;
}

int timeout_impl(const ConfigWatcher& w) {
    if (!w.pending) {
        return -1;
    }
    const long long elapsed = monotonic_now_ms() - w.pending_since_ms;
    const long long remaining = static_cast<long long>(w.debounce_ms) - elapsed;
    if (remaining <= 0) {
        return 0;
    }
    if (remaining > 2147483647LL) {
        return 2147483647;
    }
    return static_cast<int>(remaining);
}

} // namespace

bool watcher_init(ConfigWatcher& w, const std::filesystem::path& target_path, int debounce_ms) {
    try {
        return init_impl(w, target_path, debounce_ms);
    } catch (...) {
        watcher_destroy(w);
        return false;
    }
}

void watcher_destroy(ConfigWatcher& w) {
    try {
        if (w.fd >= 0) {
            ::close(w.fd);
        }
    } catch (...) {
    }
    w.fd = -1;
    w.dir_path.clear();
    w.target_name.clear();
    w.debounce_ms = 100;
    w.pending = false;
    w.pending_since_ms = 0;
}

int watcher_fd(const ConfigWatcher& w) {
    return w.fd;
}

bool watcher_dispatch(ConfigWatcher& w) {
    try {
        return dispatch_impl(w);
    } catch (...) {
        return false;
    }
}

int watcher_timeout_ms(const ConfigWatcher& w) {
    try {
        return timeout_impl(w);
    } catch (...) {
        return -1;
    }
}

} // namespace wm
