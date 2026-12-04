#include "client/client.h"
#include "crawler/crawler.h"
#include "db/upload_status_manager.h"
#include "network/monitor.h"
#include "upload/http/http_client/http_client.h"
#include "upload/logging/upload_log.h"
#include "upload/uploader_client/azure_client.h"
#include "upload/uploader_client/s3_client.h"
#include "upload/uploader_client/uploader_client.h"
#include "verifier/sha256/sha256_verifier.h"
#include "workers/thread_pool.h"

#include <map>
#include <memory>
#include <mutex>

namespace data_upload {

namespace {

namespace fs = std::filesystem;

void check_artifact_path(const fs::path& root, const fs::path& path) {
    if (path.empty()) return;
    const auto artifact = fs::weakly_canonical(fs::absolute(path));
    const auto relative = artifact.lexically_relative(root);
    if (artifact == root || (fs::is_directory(root) && !relative.empty() && *relative.begin() != "..")) {
        throw std::runtime_error("Place state, status database, and status logs outside the upload source");
    }
}

std::string status_for(Result result) {
    switch (result) {
        case Result::uploaded: return "uploaded";
        case Result::skipped: return "skipped";
        case Result::planned: return "planned";
    }
    throw std::logic_error("Unknown upload status");
}

}

int run(const Config& config) {
    initialize_http();
    const bool azure = config.destination.starts_with("azure://");
    const bool s3 = config.destination.starts_with("s3://");
    if (config.dry_run && !azure) throw std::runtime_error("--dry-run is supported for Azure only");

    const auto root = fs::canonical(config.source);
    if (!config.dry_run) {
        check_artifact_path(root, config.status_db);
        check_artifact_path(root, config.status_log);
    }
    if (!azure && !s3) check_artifact_path(root, config.state_dir);
    std::unique_ptr<IUploaderClient> uploader;
    if (azure) {
        uploader = std::make_unique<AzureClient>(config);
    } else if (s3) {
        uploader = std::make_unique<S3Client>(config);
    } else {
        uploader = std::make_unique<UploaderClient>(config);
    }
    const UploadStatusManager database(config.dry_run ? fs::path{} : config.status_db);
    UploadLog log(config.dry_run ? fs::path{} : config.status_log);
    const auto destination_id = sha256(config.destination);
    std::map<fs::path, FileSnapshot> successes;
    std::mutex result_mutex;
    do {
        const auto files = crawl(root);
        if (files.empty() && !config.watch) throw std::runtime_error("Source directory contains no regular files");
        std::size_t errors = 0;
        run_tasks(files.size(), config.workers, [&](std::size_t index) {
            const auto& file = files[index];
            const auto start = std::chrono::steady_clock::now();
            FileSnapshot initial{};
            bool status_started = false;
            try {
                initial = snapshot(file.path);
                if (config.watch) {
                    const std::lock_guard lock(result_mutex);
                    const auto previous = successes.find(file.path);
                    if (previous != successes.end() && previous->second == initial) return true;
                }
                status_started = true;
                database.update(destination_id, file, initial, "uploading");
                if (!s3 && !config.dry_run) {
                    report("Checking " + file.relative + " (" + std::to_string(initial.size) + " bytes)");
                }
                const auto result = uploader->upload(file, initial);
                const auto status = status_for(result);
                const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                database.update(destination_id, file, initial, status);
                {
                    const std::lock_guard lock(result_mutex);
                    if (config.watch) successes[file.path] = initial;
                    log.record(file.relative, status, initial.size, seconds);
                }
                if (result == Result::uploaded) report("Uploaded " + file.relative);
                if (result == Result::skipped) report("Skipping existing " + file.relative);
                return true;
            } catch (const std::exception& error) {
                report("data-upload: " + file.relative + ": " + error.what(), true);
                const std::lock_guard lock(result_mutex);
                ++errors;
                if (status_started) {
                    try {
                        database.update(destination_id, file, initial, "failed");
                        const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                        log.record(file.relative, "failed", initial.size, seconds);
                    } catch (const std::exception& status_error) {
                        report("data-upload: " + std::string(status_error.what()), true);
                    }
                }
                return false;
            }
        }, !config.watch);
        if (!config.watch) return errors == 0 ? 0 : 1;
        wait_or_cancel(config.scan_interval);
    } while (!interrupted());
    return 0;
}

}
