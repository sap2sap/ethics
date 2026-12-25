#pragma once

#include <cstdarg>
#include <cstddef>
#include <string>
#include <vector>

namespace wm::log {

enum class Level : int {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
};

inline constexpr std::size_t kRingCapacity = 256;
inline constexpr std::size_t kMaxLineBytes = 1024;

void init_from_env();
Level level();
bool parse_level(const char* text, Level& out);
void write(Level lvl, const char* tag, const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;
void write_v(Level lvl, const char* tag, const char* fmt, std::va_list ap);

using RingLines = std::vector<std::string>;
RingLines ring_snapshot();
std::size_t ring_count();
void ring_clear();

} // namespace wm::log

#define LOG_T(tag, ...) ::wm::log::write(::wm::log::Level::Trace, tag, __VA_ARGS__)
#define LOG_D(tag, ...) ::wm::log::write(::wm::log::Level::Debug, tag, __VA_ARGS__)
#define LOG_I(tag, ...) ::wm::log::write(::wm::log::Level::Info, tag, __VA_ARGS__)
#define LOG_W(tag, ...) ::wm::log::write(::wm::log::Level::Warn, tag, __VA_ARGS__)
#define LOG_E(tag, ...) ::wm::log::write(::wm::log::Level::Error, tag, __VA_ARGS__)
