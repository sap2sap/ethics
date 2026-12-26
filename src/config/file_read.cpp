#include "wm/config/file_read.hpp"

#include <cerrno>
#include <fcntl.h>
#include <system_error>
#include <unistd.h>

namespace wm {

namespace {

FileReadResult make_error(FileErrorKind kind, int err_no, const std::filesystem::path& path) {
    FileReadResult result;
    result.ok = false;
    result.error.kind = kind;
    result.error.err_no = err_no;
    result.error.path = path;
    result.error.message = std::error_code(err_no, std::generic_category()).message();
    return result;
}

} // namespace

FileReadResult read_file(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        const int err = errno;
        return make_error(err == ENOENT ? FileErrorKind::Missing : FileErrorKind::Unreadable,
                          err, path);
    }

    FileReadResult result;
    result.ok = true;
    result.error.kind = FileErrorKind::None;

    char buffer[8192];
    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) {
            result.contents.append(buffer, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        const int err = errno;
        ::close(fd);
        return make_error(FileErrorKind::Unreadable, err, path);
    }

    ::close(fd);
    return result;
}

} // namespace wm
