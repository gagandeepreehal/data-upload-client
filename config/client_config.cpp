#include "config/client_config.h"
#include "common/helper.h"

#include <array>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

namespace data_upload {

namespace fs = std::filesystem;
using Json = nlohmann::json;

static fs::path expand_home(fs::path path) {
    const auto value = path.generic_string();
    if (value == "~" || value.starts_with("~/")) {
        const auto home = environment("HOME");
        if (home.empty()) {
            throw std::runtime_error("Set HOME to use ~ in a path");
        }
        return value.size() == 1 ? fs::path(home) : fs::path(home) / value.substr(2);
    }
    return path;
}

static void read_config(const fs::path& filename, Config& config) {
    const auto config_path = fs::absolute(expand_home(filename));
    std::ifstream input(config_path);
    if (!input) {
        throw std::runtime_error("Cannot open configuration file: " + config_path.string());
    }
    Json root;
    try {
        root = Json::parse(input, nullptr, false);
        if (!root.is_object()) {
            throw std::runtime_error("Configuration must contain a JSON object");
        }
        const auto client = root.value("ClientConfig", Json::object());
        const auto uploader = root.value("UploaderConfig", Json::object());
        const auto thread_pool = root.value("ThreadPoolConfig", Json::object());
        for (const auto* section : {&client, &uploader, &thread_pool}) {
            if (!section->is_object()) {
                throw std::runtime_error("ClientConfig, UploaderConfig, and ThreadPoolConfig must be objects");
            }
        }
        auto local_path = [&](const char* name) {
            auto path = expand_home(client.value(name, std::string{}));
            if (!path.empty() && path.is_relative()) {
                path = config_path.parent_path() / path;
            }
            return path;
        };
        config.source = local_path("root_folder_path");
        config.destination = client.value("destination", std::string{});
        config.status_db = local_path("local_db_path");
        if (client.value("enable_file_status_dump", false)) {
            config.status_log = local_path("log_file_path");
            if (config.status_log.empty()) {
                config.status_log = config_path.parent_path() / "upload.log";
            }
        }
        if (client.contains("state_dir")) {
            config.state_dir = local_path("state_dir");
        }
        config.token_env = client.value("token_env", config.token_env);
        config.azure_connection_env = client.value("azure_connection_string_env", config.azure_connection_env);
        config.allow_http = client.value("allow_http", false);
        config.dry_run = client.value("dry_run", false);
        config.watch = client.value("watch", false);
        if (client.contains("root_folder_scan_interval")) {
            const auto interval = client.at("root_folder_scan_interval");
            if (!interval.is_number_integer() || interval < 1 || interval > 86400000) {
                throw std::runtime_error("Scan interval must be between 1 and 86400000 milliseconds");
            }
            config.scan_interval = std::chrono::milliseconds(interval.get<int>());
        }

        if (thread_pool.contains("worker_thread_num")) {
            const auto workers = thread_pool.at("worker_thread_num");
            if (!workers.is_number_integer() || workers < 1 || workers > 64) {
                throw std::runtime_error("Worker count must be between 1 and 64");
            }
            config.workers = workers.get<std::size_t>();
        }
        if (uploader.contains("chunk_size")) {
            constexpr std::array<std::uint64_t, 8> legacy_mb{500, 250, 50, 10, 5, 2, 1, 0};
            const auto size = uploader.at("chunk_size");
            if (!size.is_number_integer() || size < 0 || size > 7) {
                throw std::runtime_error("UploaderConfig.chunk_size must be between 0 and 7");
            }
            config.chunk_bytes = legacy_mb[size.get<std::size_t>()] * 1000000;
        }
    } catch (const Json::exception&) {
        throw std::runtime_error("Invalid field type in configuration: " + config_path.string());
    }
}

Config parse_arguments(int argc, char** argv) {
    Config config;
    config.chunk_bytes = 8 * mib;
    const auto home = environment("HOME");
    if (!home.empty()) {
        config.state_dir = fs::path(home) / ".local/state/data-upload-client";
    } else {
        config.state_dir = ".data-upload-state";
    }
    std::vector<std::string> positional;
    std::vector<std::pair<std::string, std::string>> overrides;
    fs::path config_file;
    bool end_options = false;
    for (int i = 1; i < argc; ++i) {
        std::string option = argv[i];
        if (end_options || !option.starts_with("-")) {
            positional.push_back(std::move(option));
            continue;
        }
        if (option == "--") {
            end_options = true;
            continue;
        }
        if (option == "-h" || option == "--help") {
            config.help = true;
            return config;
        }
        bool inline_value = false;
        std::string argument;
        const auto equal = option.find('=');
        if (equal != std::string::npos) {
            argument = option.substr(equal + 1);
            option.resize(equal);
            inline_value = true;
        }
        if (option == "--allow-http" || option == "--dry-run" || option == "--watch") {
            if (inline_value) {
                throw std::runtime_error("Flag does not take a value: " + option);
            }
            overrides.emplace_back(option, "");
            continue;
        }
        if (option != "--config" && option != "--state-dir" && option != "--chunk-size-mib" &&
            option != "--token-env" && option != "--azure-connection-string-env") {
            throw std::runtime_error("Unknown option: " + option);
        }
        if (!inline_value && i + 1 < argc) {
            argument = argv[++i];
        }
        if (argument.empty()) {
            throw std::runtime_error("Missing value for " + option);
        }
        if (option == "--config") {
            config_file = argument;
        } else {
            overrides.emplace_back(option, argument);
        }
    }
    if (config_file.empty() && positional.size() == 1 && fs::path(positional[0]).extension() == ".json") {
        config_file = positional.front();
        positional.clear();
    }
    if (!config_file.empty()) {
        read_config(config_file, config);
    }
    if (!positional.empty()) {
        if (positional.size() != 2) {
            throw std::runtime_error("Expected SOURCE and DESTINATION, or a configuration JSON file");
        }
        config.source = expand_home(positional.front());
        config.destination = positional.back();
    }
    for (const auto& [option, argument] : overrides) {
        if (option == "--allow-http") {
            config.allow_http = true;
        } else if (option == "--dry-run") {
            config.dry_run = true;
        } else if (option == "--watch") {
            config.watch = true;
        } else if (option == "--state-dir") {
            config.state_dir = expand_home(argument);
        } else if (option == "--token-env") {
            config.token_env = argument;
        } else if (option == "--azure-connection-string-env") {
            config.azure_connection_env = argument;
        } else if (option == "--chunk-size-mib") {
            const auto amount = number(argument, option);
            if (amount == 0 || amount > 5120) {
                throw std::runtime_error("--chunk-size-mib must be between 1 and 5120");
            }
            config.chunk_bytes = amount * mib;
        }
    }
    if (config.source.empty() || config.destination.empty() || config.state_dir.empty()) {
        throw std::runtime_error("Source, explicit destination, and state directory are required. See --help.");
    }
    if (config.watch && config.dry_run) {
        throw std::runtime_error("Use --dry-run with a one-shot Azure upload");
    }
    return config;
}

const char* usage() {
    return R"(Usage: data-upload SOURCE DESTINATION [OPTIONS]
       data_upload params.json [OPTIONS]
       data-upload --config PATH [SOURCE DESTINATION] [OPTIONS]

DESTINATION              HTTPS tus creation URL, s3://bucket/prefix, or azure://container/prefix
--chunk-size-mib N       Upload chunk size in MiB (default 8)
--state-dir PATH         Directory for tus resume records
--token-env NAME         Environment variable holding a tus bearer token (DATA_UPLOAD_TOKEN)
--azure-connection-string-env NAME
                         Variable holding the Azure connection string (AZURE_STORAGE_CONNECTION_STRING)
--allow-http             Permit an unencrypted tus or Azure endpoint
--dry-run                Check existing blobs and show planned uploads (Azure only)
--watch                  Rescan the source for new or changed files until interrupted
-h, --help               Show help
)";
}
}
