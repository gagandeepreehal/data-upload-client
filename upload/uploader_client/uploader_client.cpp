#include "upload/uploader_client/uploader_client.h"
#include "common/helper.h"
#include "network/monitor.h"
#include "upload/cache/repository/cache_repository.h"
#include "upload/chunk/file_chunker.h"
#include "verifier/sha256/sha256_verifier.h"

#include <algorithm>

namespace data_upload {

UploaderClient::UploaderClient(Config config) :
    config_(std::move(config)), endpoint_(http_url(config_.destination, config_.allow_http)) {
    if (!config_.destination.starts_with("https://") && !config_.destination.starts_with("http://")) {
        throw std::runtime_error("An explicit HTTP(S) URL is required for tus");
    }
    headers_["Tus-Resumable"] = "1.0.0";
    const auto token = environment(config_.token_env);
    if (!token.empty()) headers_["Authorization"] = "Bearer " + token;
}

std::string UploaderClient::location(const std::string& value) const {
    if (value.empty()) throw std::runtime_error("Tus creation response lacks Location");
    const auto next = http_url(value, config_.allow_http, endpoint_.full);
    if (next.scheme != endpoint_.scheme || next.host != endpoint_.host || next.port != endpoint_.port) {
        throw std::runtime_error("Tus Location changed origin");
    }
    return next.full;
}

std::string UploaderClient::create(const File& file, std::uint64_t size) const {
    auto headers = headers_;
    headers["Upload-Length"] = std::to_string(size);
    headers["Upload-Metadata"] = "filename " + base64(file.path.filename().string()) +
        ",path " + base64(file.relative);
    headers["Content-Length"] = "0";
    auto response = request("POST", endpoint_.full, headers);
    if (response.status != 201) {
        throw std::runtime_error("Tus creation failed: HTTP " + std::to_string(response.status));
    }
    return location(response.header("location"));
}

std::optional<std::pair<std::uint64_t, std::uint64_t>>
UploaderClient::offset(const std::string& url) const {
    for (int attempt = 0; ; ++attempt) {
        try {
            const auto response = request("HEAD", url, headers_);
            if (response.status == 404) return std::nullopt;
            if (response.status == 200 || response.status == 204) {
                return {{number(response.header("upload-offset"), "Upload-Offset"),
                         number(response.header("upload-length"), "Upload-Length")}};
            }
            if (!retryable(response.status) || attempt == 3) {
                throw std::runtime_error("Tus HEAD failed: HTTP " + std::to_string(response.status));
            }
        } catch (const HttpTransportError&) {
            if (attempt == 3) throw;
        }
        wait_or_cancel(std::chrono::seconds(1 << attempt));
    }
}

std::optional<std::uint64_t> UploaderClient::patch(const std::string& url, std::uint64_t position,
                                                    std::string_view data) const {
    auto headers = headers_;
    headers["Content-Type"] = "application/offset+octet-stream";
    headers["Upload-Offset"] = std::to_string(position);
    try {
        const auto response = request("PATCH", url, headers, data);
        if (response.status == 204) {
            const auto next = response.header("upload-offset");
            if (!next.empty()) {
                try {
                    return number(next, "Upload-Offset");
                } catch (const std::runtime_error&) {
                    return std::nullopt;
                }
            }
            return std::nullopt;
        }
        if (retryable(response.status) || response.status == 409) return std::nullopt;
        throw std::runtime_error("Tus PATCH failed: HTTP " + std::to_string(response.status));
    } catch (const HttpTransportError&) {
        return std::nullopt;
    }
}

Result UploaderClient::upload(const File& file, FileSnapshot initial) const {
    ResumeRecord record(config_.state_dir, config_.destination, file);
    verify_unchanged(file, initial);
    auto url = record.load(initial);
    std::optional<std::pair<std::uint64_t, std::uint64_t>> known;
    if (!url.empty()) {
        url = location(url);
        known = offset(url);
    }
    if (!known) {
        url = create(file, initial.size);
        record.save(url, initial);
        known = offset(url);
    }
    if (!known) {
        throw std::runtime_error("Tus server lost the upload after creation: " + file.relative);
    }
    auto [position, length] = known.value();
    if (length != initial.size || position > length) {
        throw std::runtime_error("Server upload length or offset disagrees with local file: " + file.relative);
    }
    std::ifstream input(file.path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + file.relative);
    const auto chunk_bytes = config_.chunk_bytes == 0 ? adaptive_chunk_size(length) : config_.chunk_bytes;
    int failures = 0;
    while (position < length) {
        const auto body = read_chunk(input, position, std::min(chunk_bytes, length - position));
        const auto expected_offset = position + body.size();
        const auto next = patch(url, position, body);
        if (next == expected_offset) {
            position = expected_offset;
            failures = 0;
            continue;
        }

        const auto current = offset(url);
        if (!current || current->second != length || current->first < position || current->first > expected_offset) {
            throw std::runtime_error("Server reported an unexpected upload offset: " + file.relative);
        }
        if (current->first > position) {
            position = current->first;
            failures = 0;
            continue;
        }
        if (++failures >= 5) {
            throw std::runtime_error("Could not advance upload after five attempts: " + file.relative);
        }
        wait_or_cancel(std::chrono::seconds(1 << (failures - 1)));
    }
    verify_unchanged(file, initial);
    return Result::uploaded;
}

}
