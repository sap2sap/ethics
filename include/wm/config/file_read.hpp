#pragma once

#include <filesystem>
#include <string>

namespace wm {

enum class FileErrorKind {
    None,
    Missing,
    Unreadable,
};

struct FileError {
    FileErrorKind kind = FileErrorKind::None;
    int err_no = 0;
    std::filesystem::path path;
    std::string message;
};

struct FileReadResult {
    bool ok = false;
    std::string contents;
    FileError error;
};

FileReadResult read_file(const std::filesystem::path& path);

} // namespace wm
