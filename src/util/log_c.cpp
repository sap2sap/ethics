#include "wm/util/log_c.h"
#include "wm/util/log.hpp"

#include <cstdarg>
#include <cstdio>

extern "C" void wm_log_c(int level, const char* tag, const char* fmt, ...) {
    constexpr std::size_t kBufferBytes = 1024;
    char buffer[kBufferBytes];
    buffer[0] = '\0';

    if (fmt != nullptr) {
        va_list ap;
        va_start(ap, fmt);
        int written = std::vsnprintf(buffer, sizeof(buffer), fmt, ap);
        va_end(ap);
        if (written < 0) {
            buffer[0] = '\0';
        }
    }

    try {
        wm::log::Level mapped = wm::log::Level::Info;
        switch (level) {
        case WM_LOG_C_TRACE: mapped = wm::log::Level::Trace; break;
        case WM_LOG_C_DEBUG: mapped = wm::log::Level::Debug; break;
        case WM_LOG_C_INFO: mapped = wm::log::Level::Info; break;
        case WM_LOG_C_WARN: mapped = wm::log::Level::Warn; break;
        case WM_LOG_C_ERROR: mapped = wm::log::Level::Error; break;
        default: mapped = wm::log::Level::Info; break;
        }
        wm::log::write(mapped, tag ? tag : "", "%s", buffer);
    } catch (...) {
        std::fprintf(stderr, "[warn][%s] %s\n", tag ? tag : "", buffer);
    }
}
