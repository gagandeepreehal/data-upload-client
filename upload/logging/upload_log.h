#pragma once

#include <filesystem>
#include <fstream>
#include <string>

namespace data_upload {

void report(const std::string& message, bool error = false);

class UploadLog {
public:
    explicit UploadLog(const std::filesystem::path& path);
    void record(const std::string& file, const std::string& status, std::uint64_t size, double seconds);

private:
    std::ofstream log_;
};

}
