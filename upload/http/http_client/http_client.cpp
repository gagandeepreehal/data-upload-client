#include "upload/http/http_client/http_client.h"
#include "network/monitor.h"

#include <algorithm>
#include <cctype>
#include <curl/curl.h>
#include <memory>

namespace data_upload {

namespace {

class CurlRuntime {
public:
    CurlRuntime() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("Cannot initialize libcurl");
        }
    }
    ~CurlRuntime() { curl_global_cleanup(); }
};

std::string lower(std::string_view value) {
    std::string result(value);
    std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

std::size_t handle_header(char* bytes, std::size_t size, std::size_t count, void* storage) {
    auto& headers = *static_cast<Headers*>(storage);
    std::string_view line(bytes, size * count);
    try {
        if (line.starts_with("HTTP/")) {
            headers.clear();
        } else if (const auto sep = line.find(':'); sep != std::string_view::npos) {
            auto value = line.substr(sep + 1);
            const auto first = value.find_first_not_of(" \t");
            const auto last = value.find_last_not_of(" \r\n\t");
            headers[lower(line.substr(0, sep))] =
                first == std::string_view::npos || last < first ? "" : value.substr(first, last - first + 1);
        }
        return line.size();
    } catch (...) {
        return 0;
    }
}

std::size_t discard_body(char*, std::size_t size, std::size_t count, void*) {
    return size * count;
}

int cancel_request(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return interrupted() ? 1 : 0;
}

class HeaderList {
public:
    ~HeaderList() { curl_slist_free_all(values); }
    void append(const std::string& line) {
        auto* result = curl_slist_append(values, line.c_str());
        if (!result) throw std::bad_alloc();
        values = result;
    }
    curl_slist* values = nullptr;
};

}

void initialize_http() {
    static const CurlRuntime runtime;
}

std::string Response::header(std::string_view name) const {
    const auto found = headers.find(lower(name));
    return found == headers.end() ? "" : found->second;
}

Response request(const std::string& method, const std::string& url,
                 const Headers& headers, std::string_view body) {
    initialize_http();
    if (interrupted()) throw std::runtime_error("Upload interrupted");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) throw std::runtime_error("Cannot start HTTP request");
    auto* handle = curl.get();
    HeaderList list;
    list.append("Expect:");
    for (const auto& [name, value] : headers) {
        if (value.find_first_of("\r\n") != std::string::npos || value.find('\0') != std::string::npos) {
            throw std::runtime_error("Invalid HTTP header value: " + name);
        }
        list.append(name + ": " + value);
    }
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(handle, CURLOPT_PATH_AS_IS, 1L);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 120L);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list.values);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, cancel_request);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    if (method == "HEAD") {
        curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
    } else {
        curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
        curl_easy_setopt(handle, CURLOPT_POSTFIELDS, body.empty() ? "" : body.data());
    }

    Response response;
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, handle_header);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &response.headers);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, discard_body);
    const auto code = curl_easy_perform(handle);
    if (code != CURLE_OK) {
        if (interrupted()) throw std::runtime_error("Upload interrupted");
        throw HttpTransportError(method + " request failed: " + curl_easy_strerror(code));
    }
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
    return response;
}

bool retryable(long status) {
    return status == 408 || status == 429 || status >= 500;
}

}
