#include "filer/file.h"

#include <cerrno>
#include <system_error>
#include <sys/stat.h>

namespace data_upload {

FileSnapshot snapshot(const std::filesystem::path& path) {
    struct stat info{};
    if (lstat(path.c_str(), &info) < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot stat " + path.string());
    }
    if (!S_ISREG(info.st_mode)) {
        throw std::runtime_error("Source is no longer a regular file: " + path.string());
    }
#ifdef __APPLE__
    const auto modified = info.st_mtimespec;
#else
    const auto modified = info.st_mtim;
#endif
    return {static_cast<std::uint64_t>(info.st_size), modified.tv_sec * 1000000000LL + modified.tv_nsec};
}

void verify_unchanged(const File& file, FileSnapshot initial) {
    if (initial != snapshot(file.path)) {
        throw std::runtime_error("Local file changed during upload: " + file.relative);
    }
}

}
