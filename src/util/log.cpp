#include "wm/util/log.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <unistd.h>

namespace wm::log {
namespace {

struct Ring {
    std::string lines[kRingCapacity];
    std::size_t start = 0;
    std::size_t count = 0;

    void push(const std::string& line) {
        std::string stored = line.size() > kMaxLineBytes ? line.substr(0, kMaxLineBytes) : line;
        if (count < kRingCapacity) {
            lines[(start + count) % kRingCapacity] = std::move(stored);
            ++count;
        } else {
            lines[start] = std::move(stored);
            start = (start + 1) % kRingCapacity;
        }
    }
};

struct State {
    bool initialized = false;
    Level threshold = Level::Info;
    bool colors = false;
    std::FILE* file = nullptr;
    Ring ring;

    ~State() {
        if (file) {
            std::fclose(file);
            file = nullptr;
        }
    }
};

State& state() {
    static State s;
    return s;
}

const char* level_name(Level lvl) {
    switch (lvl) {
    case Level::Trace: return "trace";
    case Level::Debug: return "debug";
    case Level::Info: return "info";
    case Level::Warn: return "warn";
    case Level::Error: return "error";
    }
    return "info";
}

const char* level_color(Level lvl) {
    switch (lvl) {
    case Level::Warn: return "\x1b[33m";
    case Level::Error: return "\x1b[31m";
    default: return "";
    }
}

bool color_enabled() {
    const char* no_color = std::getenv("NO_COLOR");
    if (no_color != nullptr) {
        return false;
    }
    return ::isatty(STDERR_FILENO) == 1;
}

std::string lowercase(const char* text) {
    std::string out;
    if (!text) {
        return out;
    }
    for (const char* p = text; *p; ++p) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        out.push_back(c);
    }
    return out;
}

void write_all(std::FILE* stream, const std::string& data) {
    if (!stream || data.empty()) {
        return;
    }
    (void)std::fwrite(data.data(), 1, data.size(), stream);
    (void)std::fflush(stream);
}

void init_locked(State& s) {
    if (s.initialized) {
        return;
    }
    s.initialized = true;
    s.threshold = Level::Info;

    const char* env_level = std::getenv("ETHICS_LOG");
    if (env_level != nullptr && *env_level != '\0') {
        Level parsed = Level::Info;
        if (parse_level(env_level, parsed)) {
            s.threshold = parsed;
        }
    }

    s.colors = color_enabled();

    const char* log_path = std::getenv("ETHICS_LOG_FILE");
    if (log_path != nullptr && *log_path != '\0') {
        s.file = std::fopen(log_path, "a");
        if (!s.file) {
            const std::string warn = "[warn][log] failed to open log file: " + std::string(log_path) + "\n";
            write_all(stderr, warn);
        }
    }
}

} // namespace

bool parse_level(const char* text, Level& out) {
    if (!text) {
        return false;
    }
    if (std::strcmp(text, "trace") == 0) {
        out = Level::Trace;
        return true;
    }
    if (std::strcmp(text, "debug") == 0) {
        out = Level::Debug;
        return true;
    }
    if (std::strcmp(text, "info") == 0) {
        out = Level::Info;
        return true;
    }
    if (std::strcmp(text, "warn") == 0) {
        out = Level::Warn;
        return true;
    }
    if (std::strcmp(text, "error") == 0) {
        out = Level::Error;
        return true;
    }
    return false;
}

void init_from_env() {
    init_locked(state());
}

Level level() {
    State& s = state();
    init_locked(s);
    return s.threshold;
}

void write_v(Level lvl, const char* tag, const char* fmt, std::va_list ap) {
    State& s = state();
    init_locked(s);
    if (static_cast<int>(lvl) < static_cast<int>(s.threshold)) {
        return;
    }

    std::va_list copy;
    va_copy(copy, ap);
    int needed = fmt ? std::vsnprintf(nullptr, 0, fmt, copy) : 0;
    va_end(copy);

    std::string message;
    if (fmt && needed > 0) {
        std::size_t size = static_cast<std::size_t>(needed);
        if (size > kMaxLineBytes * 2) {
            size = kMaxLineBytes * 2;
        }
        message.resize(size + 1);
        int written = std::vsnprintf(message.data(), message.size(), fmt, ap);
        if (written < 0) {
            message.clear();
        } else {
            message.resize(static_cast<std::size_t>(written) < size ? static_cast<std::size_t>(written) : size);
        }
    }

    const char* name = level_name(lvl);
    const std::string tag_lc = lowercase(tag);
    const std::string plain = "[" + std::string(name) + "][" + tag_lc + "] " + message;

    std::string line;
    if (s.colors) {
        const char* color = level_color(lvl);
        line += '[';
        if (*color) {
            line += color;
        }
        line += name;
        if (*color) {
            line += "\x1b[0m";
        }
        line += "][\x1b[2m";
        line += tag_lc;
        line += "\x1b[0m] ";
        line += message;
    } else {
        line = plain;
    }
    line += '\n';

    write_all(stderr, line);
    if (s.file) {
        write_all(s.file, plain + "\n");
    }
    s.ring.push(plain);
}

void write(Level lvl, const char* tag, const char* fmt, ...) {
    std::va_list ap;
    va_start(ap, fmt);
    write_v(lvl, tag, fmt, ap);
    va_end(ap);
}

RingLines ring_snapshot() {
    State& s = state();
    init_locked(s);
    RingLines out;
    out.reserve(s.ring.count);
    for (std::size_t i = 0; i < s.ring.count; ++i) {
        out.push_back(s.ring.lines[(s.ring.start + i) % kRingCapacity]);
    }
    return out;
}

std::size_t ring_count() {
    State& s = state();
    init_locked(s);
    return s.ring.count;
}

void ring_clear() {
    State& s = state();
    init_locked(s);
    s.ring.start = 0;
    s.ring.count = 0;
}

} // namespace wm::log
