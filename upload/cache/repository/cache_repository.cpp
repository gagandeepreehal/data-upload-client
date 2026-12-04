#include "upload/cache/repository/cache_repository.h"
#include "network/monitor.h"
#include "verifier/sha256/sha256_verifier.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sys/file.h>
#include <unistd.h>

namespace data_upload {

namespace fs = std::filesystem;
using Json = nlohmann::json;

ResumeRecord::ResumeRecord(const fs::path& directory, const std::string& endpoint, const File& file) {
    if (fs::create_directories(directory)) {
        fs::permissions(directory, fs::perms::owner_all, fs::perm_options::replace);
    }
    const auto identity = Json::array({endpoint, file.path.string(), file.relative}).dump(-1, ' ', true);
    path_ = directory / (sha256(identity) + ".json");
    const auto lock_path = path_.string() + ".lock";
    lock_ = open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (lock_ < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot open tus resume lock");
    }
    try {
        while (flock(lock_, LOCK_EX | LOCK_NB) != 0) {
            if (errno != EWOULDBLOCK && errno != EINTR) {
                throw std::system_error(errno, std::generic_category(), "Cannot acquire tus resume lock");
            }
            wait_or_cancel(std::chrono::milliseconds(100));
        }
    } catch (...) {
        close(lock_);
        throw;
    }
}

ResumeRecord::~ResumeRecord() {
    close(lock_);
}

std::string ResumeRecord::load(FileSnapshot initial) const {
    if (!fs::is_regular_file(fs::symlink_status(path_)) || fs::file_size(path_) > 65536) return {};
    std::ifstream input(path_);
    const auto data = Json::parse(input, nullptr, false);
    if (!data.is_object() || !data.contains("size") || !data.contains("mtime_ns") || !data.contains("url") ||
        data["size"] != initial.size || data["mtime_ns"] != initial.mtime_ns || !data["url"].is_string()) {
        return {};
    }
    return data["url"].get<std::string>();
}

void ResumeRecord::save(const std::string& url, FileSnapshot initial) const {
    const auto payload = Json{{"url", url}, {"size", initial.size}, {"mtime_ns", initial.mtime_ns}}.dump();
    auto temporary = path_.string() + ".XXXXXX";
    const int descriptor = mkstemp(temporary.data());
    if (descriptor < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot create tus resume record");
    }
    FILE* stream = fdopen(descriptor, "wb");
    if (!stream) {
        close(descriptor);
        fs::remove(temporary);
        throw std::runtime_error("Cannot open tus resume record");
    }
    const bool written = fwrite(payload.data(), 1, payload.size(), stream) == payload.size() &&
        fflush(stream) == 0 && fsync(descriptor) == 0;
    const bool closed = fclose(stream) == 0;
    if (!written || !closed || rename(temporary.c_str(), path_.c_str()) != 0) {
        fs::remove(temporary);
        throw std::runtime_error("Cannot save tus resume record");
    }
}

}
