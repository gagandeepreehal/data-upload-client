#include "upload/logging/upload_log.h"

#include <iomanip>
#include <iostream>
#include <mutex>

namespace data_upload {

namespace {
std::mutex output_mutex;

std::string csv(const std::string& field) {
    std::string result = "\"";
    for (const char c : field) {
        result += c;
        if (c == '"') result += '"';
    }
    return result + '"';
}
}

void report(const std::string& message, bool error) {
    const std::lock_guard lock(output_mutex);
    (error ? std::cerr : std::cout) << message << std::endl;
}

UploadLog::UploadLog(const std::filesystem::path& path) {
    if (path.empty()) return;
    const bool header = !std::filesystem::exists(path) || std::filesystem::file_size(path) == 0;
    log_.open(path, std::ios::app);
    if (!log_) throw std::runtime_error("Cannot open upload status log: " + path.string());
    if (header) log_ << "file,status,bytes,seconds\n" << std::flush;
}

void UploadLog::record(const std::string& file, const std::string& status, std::uint64_t size, double seconds) {
    if (!log_.is_open()) return;
    log_ << csv(file) << ',' << status << ',' << size << ',' << std::fixed << std::setprecision(3)
         << seconds << '\n' << std::flush;
    if (!log_) throw std::runtime_error("Cannot write upload status log");
}

}
