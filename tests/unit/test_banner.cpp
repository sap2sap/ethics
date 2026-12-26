#include "version.hpp"
#include "wm/app/banner.hpp"
#include "wm/app/lifecycle.hpp"
#include "wm/config/config.hpp"
#include "wm/util/log.hpp"
#include "wm/util/os_release.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

void check(bool condition, const char* expr, int line, const std::string& detail = {}) {
    if (condition) {
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << expr;
    if (!detail.empty()) {
        std::cerr << " (" << detail << ")";
    }
    std::cerr << '\n';
}

#define CHECK(cond) check((cond), #cond, __LINE__)
#define CHECK_MSG(cond, msg) check((cond), #cond, __LINE__, (msg))

std::string visible(const std::string& text) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\\': out += "\\\\"; break;
        default:
            if (c < 0x20 || c == 0x7f) {
                out += "\\x";
                out.push_back(hex[(c >> 4) & 0xf]);
                out.push_back(hex[c & 0xf]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

void check_equal(const char* label, const std::string& actual, const std::string& expected, int line) {
    if (actual == expected) {
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << label << '\n'
              << "  expected: " << visible(expected) << '\n'
              << "  actual:   " << visible(actual) << '\n';
}

#define CHECK_EQ(label, actual, expected) check_equal((label), (actual), (expected), __LINE__)

std::string strip_ansi(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size()) {
        const unsigned char c = static_cast<unsigned char>(input[i]);
        if (c == 0x1b && i + 1 < input.size() && input[i + 1] == '[') {
            i += 2;
            while (i < input.size()) {
                const unsigned char seq = static_cast<unsigned char>(input[i]);
                if (seq >= '@' && seq <= '~') {
                    break;
                }
                ++i;
            }
            if (i < input.size()) {
                ++i;
            }
            continue;
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

std::string capture_stdout(const std::function<void()>& fn) {
    std::fflush(stdout);
    int pipefd[2];
    if (::pipe(pipefd) != 0) {
        std::perror("pipe");
        std::exit(1);
    }
    const int saved = ::dup(STDOUT_FILENO);
    if (saved < 0) {
        std::perror("dup");
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        std::exit(1);
    }
    if (::dup2(pipefd[1], STDOUT_FILENO) < 0) {
        std::perror("dup2");
        std::exit(1);
    }
    ::close(pipefd[1]);

    fn();
    std::fflush(stdout);

    if (::dup2(saved, STDOUT_FILENO) < 0) {
        std::perror("dup2 restore");
        std::exit(1);
    }
    ::close(saved);

    std::string output;
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            output.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        std::perror("read");
        std::exit(1);
    }
    ::close(pipefd[0]);
    return output;
}

std::string standard_runtime_dir() {
    return "/run/user/" + std::to_string(static_cast<unsigned long>(::getuid()));
}

std::string expected_info_block(long pid) {
    std::string out = "---\n";
    out += std::string("issues : ") + wm::kIssuesUrl + "\n";
    out += std::string("bug report : ") + wm::kBugReportUrl + "\n";
    out += std::string("repo : ") + wm::kRepoUrl + "\n";
    out += "gpu : unknown\n";
    out += "gles + opengl : unknown\n";
    out += std::string("wc : ") + wm::kVersion + "\n";
    out += std::string("os : ") + wm::os_pretty_name() + "\n";
    out += std::string("pid : ") + std::to_string(pid) + "\n";
    out += "--\n";
    return out;
}

std::string expected_tail_block(const std::string& ring_lines, bool nonstandard_xdg) {
    std::string out;
    if (nonstandard_xdg) {
        out += "xdg_runtime_dir looks non-standart, proceeding anyways..\n";
    }
    out += "debug stuff ::\n";
    out += ring_lines;
    out += "No fatal errors, here we go ;P\n";
    return out;
}

struct EnvGuard {
    std::string name;
    std::optional<std::string> old;

    explicit EnvGuard(const char* env_name) : name(env_name) {
        const char* value = std::getenv(env_name);
        if (value != nullptr) {
            old = value;
        }
    }

    ~EnvGuard() {
        if (old.has_value()) {
            ::setenv(name.c_str(), old->c_str(), 1);
        } else {
            ::unsetenv(name.c_str());
        }
    }
};

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const std::string name =
            "ethics-banner-test-" + std::to_string(static_cast<long long>(::getpid()));
        path = base / name;
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

bool write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << text;
    out.flush();
    return static_cast<bool>(out);
}

struct ChildResult {
    pid_t pid = -1;
    int status = -1;
    std::string output;
    bool ready = false;
    bool socket_exists = false;
    bool stop_sent = false;
};

ChildResult run_command(const std::vector<std::string>& args,
                        const std::filesystem::path& runtime_dir,
                        const std::string& socket_name,
                        int stop_signal = SIGTERM) {
    ChildResult result;
    int pipefd[2];
    if (::pipe(pipefd) != 0) {
        std::perror("pipe");
        return result;
    }
    const pid_t pid = ::fork();
    if (pid < 0) {
        std::perror("fork");
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        return result;
    }
    if (pid == 0) {
        ::close(pipefd[0]);
        if (::dup2(pipefd[1], STDOUT_FILENO) < 0 || ::dup2(pipefd[1], STDERR_FILENO) < 0) {
            ::_exit(127);
        }
        ::close(pipefd[1]);
        ::unsetenv("ETHICS_LOG_FILE");
        ::setenv("ETHICS_LOG", "warn", 1);
        ::setenv("NO_COLOR", "1", 1);
        ::setenv("WLR_BACKENDS", "headless", 1);
        ::setenv("XDG_RUNTIME_DIR", runtime_dir.c_str(), 1);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const std::string& arg : args) {
            argv.push_back(const_cast<char*>(arg.c_str()));
        }
        argv.push_back(nullptr);
        ::execv(argv[0], argv.data());
        ::_exit(127);
    }

    ::close(pipefd[1]);
    const std::string sentinel = "No fatal errors, here we go ;P\n";
    char buf[4096];
    std::size_t search_from = 0;

    while (!result.ready) {
        struct pollfd pfd {};
        pfd.fd = pipefd[0];
        pfd.events = POLLIN;
        const int polled = ::poll(&pfd, 1, 5000);
        if (polled < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (polled == 0) {
            break;
        }
        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            result.output.append(buf, static_cast<std::size_t>(n));
            if (result.output.find(sentinel, search_from) != std::string::npos) {
                result.ready = true;
            } else if (result.output.size() > sentinel.size()) {
                search_from = result.output.size() - sentinel.size();
            }
            continue;
        }
        if (n == 0) {
            break;
        }
        if (errno != EINTR) {
            break;
        }
    }

    if (result.ready) {
        struct stat st {};
        const std::filesystem::path socket_path = runtime_dir / socket_name;
        result.socket_exists =
            ::stat(socket_path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
    }
    result.stop_sent = ::kill(pid, stop_signal) == 0;

    for (;;) {
        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            result.output.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        break;
    }
    ::close(pipefd[0]);

    int status = -1;
    for (;;) {
        const pid_t waited = ::waitpid(pid, &status, 0);
        if (waited == pid) {
            break;
        }
        if (waited < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    result.pid = pid;
    result.status = status;
    return result;
}

void test_ansi_strip() {
    CHECK_EQ("strip ansi warn", strip_ansi("\x1b[33m!! WARN !!\x1b[0m"), "!! WARN !!");
    CHECK_EQ("strip ansi mixed", strip_ansi("a\x1b[1;33mb\x1b[0mc"), "abc");
}

void test_clean_banner() {
    EnvGuard xdg("XDG_RUNTIME_DIR");
    const std::string runtime_dir = standard_runtime_dir();
    ::setenv("XDG_RUNTIME_DIR", runtime_dir.c_str(), 1);

    wm::log::ring_clear();
    LOG_I("banner-test", "ring line one");
    LOG_W("banner-test", "ring line two");

    const std::string raw = capture_stdout([] {
        wm::lifecycle_start();
        wm::lifecycle_config_loaded("/path/to/ethics.toml", {});
        wm::lifecycle_renderer_ready("unknown", "unknown");
        wm::lifecycle_backend_ready();
    });

    std::string expected = "ethics starting...\n--\n";
    expected += expected_info_block(static_cast<long>(::getpid()));
    expected += expected_tail_block(
        "[info][banner-test] ring line one\n[warn][banner-test] ring line two\n", false);
    CHECK_EQ("clean banner", strip_ansi(raw), expected);
}

void test_broken_banner() {
    EnvGuard xdg("XDG_RUNTIME_DIR");
    const std::string runtime_dir = standard_runtime_dir();
    ::setenv("XDG_RUNTIME_DIR", runtime_dir.c_str(), 1);

    std::vector<wm::ConfigError> errors;
    for (int line : {11, 23, 84, 33, 23, 11}) {
        wm::ConfigError error;
        error.line = line;
        error.key = "test.key";
        error.message = "invalid";
        errors.push_back(std::move(error));
    }

    wm::log::ring_clear();
    const std::string raw = capture_stdout([&errors] {
        wm::lifecycle_start();
        wm::lifecycle_config_loaded("/path/to/ethics.toml", errors);
        wm::lifecycle_renderer_ready("unknown", "unknown");
        wm::lifecycle_backend_ready();
    });

    std::string expected = "ethics starting...\n--\n!! WARN !!\n";
    expected += "check the /path/to/ethics.toml, it have an errors into lines: 11; 23; 84; 33\n";
    expected += expected_info_block(static_cast<long>(::getpid()));
    expected += expected_tail_block("", false);
    CHECK_EQ("broken banner", strip_ansi(raw), expected);
}

void test_xdg_runtime_tail() {
    EnvGuard xdg("XDG_RUNTIME_DIR");

    const std::string ring = "[info][banner-test] tail line\n";

    ::unsetenv("XDG_RUNTIME_DIR");
    wm::log::ring_clear();
    LOG_I("banner-test", "tail line");
    std::string raw = capture_stdout([] { wm::lifecycle_backend_ready(); });
    CHECK_EQ("tail unset XDG_RUNTIME_DIR", strip_ansi(raw), expected_tail_block(ring, true));

    ::setenv("XDG_RUNTIME_DIR", "/tmp/ethics-not-standard-runtime", 1);
    wm::log::ring_clear();
    LOG_I("banner-test", "tail line");
    raw = capture_stdout([] { wm::lifecycle_backend_ready(); });
    CHECK_EQ("tail nonstandard XDG_RUNTIME_DIR", strip_ansi(raw), expected_tail_block(ring, true));

    ::setenv("XDG_RUNTIME_DIR", standard_runtime_dir().c_str(), 1);
    wm::log::ring_clear();
    LOG_I("banner-test", "tail line");
    raw = capture_stdout([] { wm::lifecycle_backend_ready(); });
    CHECK_EQ("tail standard XDG_RUNTIME_DIR", strip_ansi(raw), expected_tail_block(ring, false));
}

void test_cli_broken_config(const std::filesystem::path& dir) {
    CHECK_MSG(::access("./build/ethics", X_OK) == 0,
              "missing executable ./build/ethics (run from repo root)");
    if (::access("./build/ethics", X_OK) != 0) {
        return;
    }

    const std::filesystem::path config_path = dir / "broken.toml";
    const std::string text =
        "[layout]\n"
        "default = 123\n"
        "\n"
        "[camera]\n"
        "zoom_min = \"fast\"\n"
        "\n"
        "[animation]\n"
        "duration_ms = 6000\n";
    CHECK_MSG(write_text(config_path, text), "failed to write broken.toml");

    ::chmod(dir.c_str(), 0700);
    const std::filesystem::path runtime_dir = dir / "runtime";
    std::error_code ec;
    std::filesystem::create_directory(runtime_dir, ec);
    CHECK_MSG(std::filesystem::is_directory(runtime_dir),
              "failed to create temp XDG_RUNTIME_DIR");
    ::chmod(runtime_dir.c_str(), 0700);

    const std::string socket_name =
        "ethics-banner-test-" + std::to_string(static_cast<long long>(::getpid()));
    const ChildResult result = run_command(
        {"./build/ethics", "--config", config_path.string(), "--socket", socket_name},
        runtime_dir, socket_name);

    CHECK(result.pid > 0);
    CHECK_MSG(result.ready, "CLI did not reach server-ready banner before timeout");
    CHECK_MSG(result.socket_exists,
              "server did not create wayland socket in XDG_RUNTIME_DIR");
    CHECK_MSG(result.stop_sent, "server process was not alive at stop");
    CHECK_MSG(result.status != -1 && WIFEXITED(result.status) &&
                  WEXITSTATUS(result.status) == 0,
              "expected server process to exit cleanly with status 0 on SIGTERM");

    const std::string stripped = strip_ansi(result.output);
    const std::string warn_line =
        "check the " + config_path.string() + ", it have an errors into lines: 2; 5; 8\n";
    CHECK_MSG(stripped.rfind("ethics starting...\n", 0) == 0,
              "output does not start with banner start");
    CHECK_MSG(stripped.find(warn_line) != std::string::npos, "missing exact config WARN line");
    CHECK_MSG(stripped.find("No fatal errors, here we go ;P\n") != std::string::npos,
              "missing final banner line");

    std::string expected = "ethics starting...\n";
    expected += "[warn][config] config rejected at lines: 2; 5; 8\n";
    expected += "--\n!! WARN !!\n";
    expected += warn_line;
    expected += expected_info_block(static_cast<long>(result.pid));
    expected += "xdg_runtime_dir looks non-standart, proceeding anyways..\n";
    expected += expected_tail_block("[warn][config] config rejected at lines: 2; 5; 8\n", false);
    CHECK_EQ("cli broken config output", stripped, expected);
}

void test_cli_sigint(const std::filesystem::path& dir) {
    CHECK_MSG(::access("./build/ethics", X_OK) == 0,
              "missing executable ./build/ethics (run from repo root)");
    if (::access("./build/ethics", X_OK) != 0) {
        return;
    }

    const std::filesystem::path config_path = dir / "sigint.toml";
    CHECK_MSG(write_text(config_path, "[layout]\n"), "failed to write sigint.toml");

    const std::filesystem::path runtime_dir = dir / "runtime-sigint";
    std::error_code ec;
    std::filesystem::create_directory(runtime_dir, ec);
    CHECK_MSG(std::filesystem::is_directory(runtime_dir),
              "failed to create temp XDG_RUNTIME_DIR for SIGINT test");
    ::chmod(runtime_dir.c_str(), 0700);

    const std::string socket_name =
        "ethics-sigint-test-" + std::to_string(static_cast<long long>(::getpid()));
    const ChildResult result = run_command(
        {"./build/ethics", "--config", config_path.string(), "--socket", socket_name},
        runtime_dir, socket_name, SIGINT);

    CHECK(result.pid > 0);
    CHECK_MSG(result.ready, "CLI did not reach server-ready banner before SIGINT timeout");
    CHECK_MSG(result.socket_exists,
              "server did not create wayland socket in XDG_RUNTIME_DIR");
    CHECK_MSG(result.stop_sent, "server process was not alive for SIGINT");
    CHECK_MSG(result.status != -1 && WIFEXITED(result.status) &&
                  WEXITSTATUS(result.status) == 0,
              "expected server process to exit cleanly with status 0 on SIGINT");
}

} // namespace

int main() {
    ::unsetenv("ETHICS_LOG");
    ::unsetenv("ETHICS_LOG_FILE");
    ::setenv("NO_COLOR", "1", 1);

    TempDir temp;
    if (!std::filesystem::is_directory(temp.path)) {
        std::cerr << "FAIL: could not create temp dir " << temp.path << '\n';
        return 1;
    }

    test_ansi_strip();
    test_clean_banner();
    test_broken_banner();
    test_xdg_runtime_tail();
    test_cli_broken_config(temp.path);
    test_cli_sigint(temp.path);

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all banner tests passed\n";
    return 0;
}
