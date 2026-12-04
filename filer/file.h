#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace data_upload {

struct FileSnapshot {
    std::uint64_t size;
    std::int64_t mtime_ns;
    bool operator==(const FileSnapshot&) const = default;
};

struct File {
    std::filesystem::path path;
    std::string relative;
};

FileSnapshot snapshot(const std::filesystem::path& path);
void verify_unchanged(const File& file, FileSnapshot initial);

}
