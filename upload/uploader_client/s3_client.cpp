#include "upload/uploader_client/s3_client.h"
#include "common/helper.h"
#include "network/monitor.h"
#include "upload/chunk/file_chunker.h"
#include "upload/logging/upload_log.h"

#include <algorithm>
#include <array>
#include <memory>
#include <thread>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace data_upload {

namespace {

using Json = nlohmann::json;
namespace fs = std::filesystem;

class StagingDirectory {
public:
    StagingDirectory() {
        auto name = (fs::temp_directory_path() / "data-upload-s3.XXXXXX").string();
        if (!mkdtemp(name.data())) throw std::runtime_error("Cannot create local S3 staging directory");
        path = name;
    }
    ~StagingDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    fs::path path;
};

Json aws(const std::string& operation, const std::string& bucket, const std::string& key,
         Json parameters = Json::object(), const fs::path& body_path = {}, bool cleanup = false) {
    if (!cleanup && interrupted()) throw std::runtime_error("Upload interrupted");
    parameters["Bucket"] = bucket;
    parameters["Key"] = key;
    const StagingDirectory invocation;
    const auto input = invocation.path / "request.json";
    std::ofstream request_file(input);
    request_file << parameters.dump();
    request_file.close();
    if (!request_file) throw std::runtime_error("Cannot write AWS CLI request");

    std::vector<std::string> command{"aws", "s3api", operation,
                                     "--cli-input-json", "file://" + input.string(),
                                     "--output", "json", "--no-cli-pager", "--no-cli-auto-prompt"};
    if (!body_path.empty()) {
        command.insert(command.end(), {"--body", body_path.string()});
    }
    std::vector<char*> argv;
    for (auto& argument : command) argv.push_back(argument.data());
    argv.push_back(nullptr);
    using File = std::unique_ptr<FILE, decltype(&fclose)>;
    File output(tmpfile(), fclose);
    if (!output) throw std::runtime_error("Cannot capture AWS CLI result");
    posix_spawn_file_actions_t actions;
    const auto init = posix_spawn_file_actions_init(&actions);
    if (init != 0) throw std::system_error(init, std::generic_category(), "Cannot initialize AWS CLI process");
    const auto redirect = posix_spawn_file_actions_adddup2(&actions, fileno(output.get()), STDOUT_FILENO);
    pid_t process = 0;
    const auto start = redirect != 0 ? redirect :
        posix_spawnp(&process, "aws", &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (start == ENOENT) throw std::runtime_error("S3 support requires AWS CLI v2 (aws) on PATH");
    if (start != 0) throw std::system_error(start, std::generic_category(), "Cannot launch AWS CLI");
    int status = 0;
    pid_t result;
    do {
        if (!cleanup && interrupted()) kill(process, SIGTERM);
        result = waitpid(process, &status, WNOHANG);
        if (result == 0) std::this_thread::sleep_for(std::chrono::milliseconds(25));
    } while (result == 0 || (result < 0 && errno == EINTR));
    if (result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw std::runtime_error("AWS CLI operation failed: " + operation);
    }
    rewind(output.get());
    std::string body;
    std::array<char, 4096> buffer{};
    std::size_t count;
    while ((count = fread(buffer.data(), 1, buffer.size(), output.get())) != 0) {
        body.append(buffer.data(), count);
    }
    if (body.find_first_not_of(" \r\n\t") == std::string::npos) return Json::object();
    auto response = Json::parse(body, nullptr, false);
    if (!response.is_object()) throw std::runtime_error("AWS CLI returned invalid JSON: " + operation);
    return response;
}

}

S3Client::S3Client(const Config& config)
    : chunk_bytes_(config.chunk_bytes), target_(cloud_target(config.destination, "s3")) {
    if (chunk_bytes_ != 0 && chunk_bytes_ < 5 * mib) {
        throw std::runtime_error("S3 requires --chunk-size-mib of at least 5");
    }
}

Result S3Client::upload(const File& file, FileSnapshot initial) const {
    constexpr std::uint64_t max_part = 5 * 1024 * mib;
    auto chunk = chunk_bytes_ == 0 ? adaptive_chunk_size(initial.size) : chunk_bytes_;
    chunk = std::max({chunk, 5 * mib, initial.size / 10000 + (initial.size % 10000 > 0)});
    if (chunk > max_part) throw std::runtime_error("S3 parts cannot exceed 5 GiB");
    const auto key = target_.key(file.relative);
    report("Uploading " + file.relative + " to s3://" + target_.container + "/" + key);
    if (initial.size < chunk) {
        aws("put-object", target_.container, key, Json::object(), file.path);
        verify_unchanged(file, initial);
        return Result::uploaded;
    }

    const StagingDirectory staging;
    const auto part_file = staging.path / "part";
    std::ifstream input(file.path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + file.relative);
    const auto start = aws("create-multipart-upload", target_.container, key);
    const auto upload_id = start.value("UploadId", std::string{});
    if (upload_id.empty()) throw std::runtime_error("AWS CLI returned no multipart upload ID");
    const Json upload_args{{"UploadId", upload_id}};
    try {
        auto parts = Json::array();
        auto remaining = initial.size;
        for (std::uint64_t number = 1; remaining > 0; ++number) {
            if (interrupted()) throw std::runtime_error("Upload interrupted");
            const auto count = std::min(chunk, remaining);
            copy_chunk(input, count, part_file);
            auto arguments = upload_args;
            arguments["PartNumber"] = number;
            const auto result = aws("upload-part", target_.container, key, arguments, part_file);
            const auto etag = result.value("ETag", std::string{});
            if (etag.empty()) throw std::runtime_error("AWS CLI returned no multipart ETag");
            Json part{{"ETag", etag}, {"PartNumber", number}};
            for (const auto* field : {"ChecksumCRC32", "ChecksumCRC32C", "ChecksumCRC64NVME",
                                       "ChecksumSHA1", "ChecksumSHA256"}) {
                if (result.contains(field)) part[field] = result[field];
            }
            parts.push_back(std::move(part));
            remaining -= count;
        }
        verify_unchanged(file, initial);
        auto arguments = upload_args;
        arguments["MultipartUpload"] = Json{{"Parts", std::move(parts)}};
        aws("complete-multipart-upload", target_.container, key, arguments);
    } catch (...) {
        try {
            aws("abort-multipart-upload", target_.container, key, upload_args, {}, true);
        } catch (const std::exception&) {
            report("Could not abort S3 multipart upload for " + file.relative, true);
        }
        throw;
    }
    return Result::uploaded;
}
}
