#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace data_upload {

struct Config {
    std::filesystem::path source;
    std::filesystem::path state_dir;
    std::filesystem::path status_db;
    std::filesystem::path status_log;
    std::string destination;
    std::string token_env = "DATA_UPLOAD_TOKEN";
    std::string azure_connection_env = "AZURE_STORAGE_CONNECTION_STRING";
    std::uint64_t chunk_bytes;
    std::size_t workers = 1;
    std::chrono::milliseconds scan_interval{10000};
    bool allow_http = false;
    bool dry_run = false;
    bool watch = false;
    bool help = false;
};

Config parse_arguments(int argc, char** argv);
const char* usage();

}
