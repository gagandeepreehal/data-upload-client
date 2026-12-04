#include "upload/uploader_client/azure_client.h"
#include "common/helper.h"
#include "network/monitor.h"
#include "upload/chunk/file_chunker.h"
#include "upload/logging/upload_log.h"
#include "verifier/sha256/sha256_verifier.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <future>
#include <openssl/rand.h>

namespace data_upload {

namespace {

std::map<std::string, std::string> parse_connection(const std::string& connection) {
    std::map<std::string, std::string> fields;
    std::size_t cursor = 0;
    while (cursor < connection.size()) {
        const auto end = connection.find(';', cursor);
        const auto field = connection.substr(cursor, end - cursor);
        if (!field.empty()) {
            const auto split = field.find('=');
            if (split == 0 || split == std::string::npos) {
                throw std::runtime_error("Invalid Azure Storage connection string");
            }
            if (!fields.emplace(field.substr(0, split), field.substr(split + 1)).second) {
                throw std::runtime_error("Duplicate Azure Storage connection string field");
            }
        }
        if (end == std::string::npos) break;
        cursor = end + 1;
    }
    return fields;
}

std::string utc_date() {
    const auto now = std::time(nullptr);
    std::tm date{};
    gmtime_r(&now, &date);
    std::array<char, 32> text{};
    if (!std::strftime(text.data(), text.size(), "%a, %d %b %Y %H:%M:%S GMT", &date)) {
        throw std::runtime_error("Cannot format request time");
    }
    return text.data();
}

void require_success(const Response& response, long expected, std::string_view action) {
    if (response.status != expected) {
        throw std::runtime_error("Azure " + std::string(action) + " failed: HTTP " +
                                 std::to_string(response.status));
    }
}

}

AzureClient::AzureClient(Config config)
    : config_(std::move(config)), target_(cloud_target(config_.destination, "azure")) {
    const auto connection = environment(config_.azure_connection_env);
    if (connection.empty()) {
        throw std::runtime_error("Set " + config_.azure_connection_env + " to an Azure Storage connection string");
    }
    auto settings = parse_connection(connection);
    account_ = settings["AccountName"];
    sas_ = settings["SharedAccessSignature"];
    if (sas_.starts_with("?")) sas_.erase(0, 1);
    if (sas_.find_first_of("#\r\n\t ") != std::string::npos) {
        throw std::runtime_error("Invalid Azure shared access signature");
    }
    if (sas_.empty()) {
        if (account_.empty() || account_.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") != std::string::npos ||
            settings["AccountKey"].empty()) {
            throw std::runtime_error("Connection string needs AccountName and AccountKey, or SharedAccessSignature");
        }
        key_ = base64_decode(settings["AccountKey"]);
    }
    auto endpoint = settings["BlobEndpoint"];
    if (endpoint.empty()) {
        if (account_.empty() || account_.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") != std::string::npos) {
            throw std::runtime_error("Connection string needs AccountName or BlobEndpoint");
        }
        auto protocol = settings["DefaultEndpointsProtocol"];
        auto suffix = settings["EndpointSuffix"];
        if (protocol.empty()) protocol = "https";
        if (suffix.empty()) suffix = "core.windows.net";
        endpoint = protocol + "://" + account_ + ".blob." + suffix;
    }
    endpoint_ = http_url(endpoint, config_.allow_http);
    if (!endpoint_.query.empty() || endpoint.find('?') != std::string::npos) {
        throw std::runtime_error("Provide a SAS in SharedAccessSignature instead of BlobEndpoint");
    }
    while (endpoint_.full.ends_with("/")) endpoint_.full.pop_back();
    while (endpoint_.path.ends_with("/")) endpoint_.path.pop_back();
}

Response AzureClient::send(const std::string& method, const std::string& blob,
                           const Parameters& query, Headers headers, std::string_view body) const {
    std::string route = "/" + target_.container + "/" + encode_url(blob, true);
    auto url = endpoint_.full + route;
    for (const auto& [name, value] : query) {
        url += (url.find('?') == std::string::npos ? "?" : "&") + name + "=" + encode_url(value);
    }
    if (!sas_.empty()) {
        url += (url.find('?') == std::string::npos ? "?" : "&") + sas_;
    }

    for (int attempt = 0; ; ++attempt) {
        headers["x-ms-version"] = "2021-12-02";
        headers["x-ms-date"] = utc_date();
        if (!key_.empty()) {
            const auto length = body.empty() ? "" : std::to_string(body.size());
            const auto value = [&](const char* name) {
                const auto found = headers.find(name);
                return found == headers.end() ? "" : found->second;
            };
            std::string sign = method + "\n\n\n" + length + "\n\n" + value("Content-Type") +
                "\n\n\n\n" + value("If-None-Match") + "\n\n\n";
            for (const auto& [name, field] : headers) {
                if (name.starts_with("x-ms-")) sign += name + ":" + field + "\n";
            }
            sign += "/" + account_ + endpoint_.path + route;
            for (const auto& [name, field] : query) {
                sign += "\n" + name + ":" + field;
            }
            headers["Authorization"] = "SharedKey " + account_ + ":" + hmac_sha256_base64(key_, sign);
        }

        const bool safe_retry = method == "HEAD" || (query.contains("comp") && query.at("comp") == "block");
        try {
            auto response = request(method, url, headers, body);
            if (!safe_retry || !retryable(response.status) || attempt == 3) return response;
        } catch (const HttpTransportError&) {
            if (!safe_retry || attempt == 3) throw;
        }
        wait_or_cancel(std::chrono::seconds(1 << attempt));
    }
}

Result AzureClient::upload(const File& file, FileSnapshot initial) const {
    const auto blob = target_.key(file.relative);
    const auto display = "azure://" + target_.container + "/" + blob;
    const auto remote = send("HEAD", blob, {}, {}, {});
    if (remote.status == 200) {
        if (number(remote.header("Content-Length"), "Content-Length") != initial.size) {
            throw std::runtime_error("Azure blob already exists with a different size: " + display);
        }
        return Result::skipped;
    }
    if (remote.status != 404) require_success(remote, 404, "blob properties");
    if (config_.dry_run) {
        report("Would upload " + file.relative + " to " + display +
               " (" + std::to_string(initial.size) + " bytes)");
        return Result::planned;
    }

    auto chunk = config_.chunk_bytes == 0 ? adaptive_chunk_size(initial.size) : config_.chunk_bytes;
    chunk = std::max(chunk, initial.size / 50000 + (initial.size % 50000 > 0));
    if (chunk > 4000 * mib) throw std::runtime_error("Azure blocks cannot exceed 4000 MiB");
    std::ifstream input(file.path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + file.relative);
    const Headers no_overwrite{{"If-None-Match", "*"}};
    if (initial.size <= chunk) {
        const auto bytes = read_chunk(input, 0, initial.size);
        verify_unchanged(file, initial);
        auto headers = no_overwrite;
        headers["x-ms-blob-type"] = "BlockBlob";
        headers["Content-Type"] = "application/octet-stream";
        require_success(send("PUT", blob, {}, headers, bytes), 201, "put blob");
        verify_unchanged(file, initial);
        return Result::uploaded;
    }

    std::array<unsigned char, 16> random{};
    if (RAND_bytes(random.data(), random.size()) != 1) {
        throw std::runtime_error("Could not generate Azure block identifier");
    }
    const std::string nonce(reinterpret_cast<const char*>(random.data()), random.size());
    std::string block_xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?><BlockList>";
    std::vector<std::future<void>> pending;
    std::uint64_t position = 0;
    for (std::size_t index = 0; position < initial.size; ++index) {
        if (interrupted()) throw std::runtime_error("Upload interrupted");
        const auto id = base64(nonce + std::to_string(100000 + index));
        const auto length = std::min(chunk, initial.size - position);
        auto bytes = read_chunk(input, position, length);
        position += length;
        block_xml += "<Latest>" + id + "</Latest>";
        pending.push_back(std::async(std::launch::async, [this, &blob, id, bytes = std::move(bytes)] {
            const Headers headers{{"Content-Type", "application/octet-stream"}};
            require_success(send("PUT", blob, {{"blockid", id}, {"comp", "block"}}, headers, bytes), 201, "put block");
        }));
        if (pending.size() == 4 || position == initial.size) {
            for (auto& block : pending) block.get();
            pending.clear();
        }
    }
    block_xml += "</BlockList>";
    verify_unchanged(file, initial);
    auto headers = no_overwrite;
    headers["Content-Type"] = "application/xml";
    headers["x-ms-blob-content-type"] = "application/octet-stream";
    require_success(send("PUT", blob, {{"comp", "blocklist"}}, headers, block_xml), 201, "commit block list");
    verify_unchanged(file, initial);
    return Result::uploaded;
}

}
