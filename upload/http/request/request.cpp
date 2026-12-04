#include "upload/http/request/request.h"

#include <algorithm>
#include <cctype>
#include <curl/curl.h>
#include <memory>
#include <stdexcept>

namespace data_upload {

namespace {

std::string part(CURLU* url, CURLUPart what, unsigned flags = 0) {
    char* value = nullptr;
    if (curl_url_get(url, what, &value, flags) != CURLUE_OK) return {};
    std::unique_ptr<char, decltype(&curl_free)> cleanup(value, curl_free);
    return value;
}

}

Url http_url(const std::string& value, bool allow_http, const std::string& base) {
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> handle(curl_url(), curl_url_cleanup);
    if (!handle ||
        (!base.empty() && curl_url_set(handle.get(), CURLUPART_URL, base.c_str(), CURLU_DISALLOW_USER)) ||
        curl_url_set(handle.get(), CURLUPART_URL, value.c_str(), CURLU_DISALLOW_USER) ||
        !part(handle.get(), CURLUPART_FRAGMENT).empty()) {
        throw std::runtime_error("Invalid HTTP URL; user info and fragments are unsupported");
    }

    Url url{part(handle.get(), CURLUPART_URL), part(handle.get(), CURLUPART_SCHEME),
            part(handle.get(), CURLUPART_HOST), part(handle.get(), CURLUPART_PORT, CURLU_DEFAULT_PORT),
            part(handle.get(), CURLUPART_PATH), part(handle.get(), CURLUPART_QUERY)};
    if (url.host.empty() || (url.scheme != "http" && url.scheme != "https")) {
        throw std::runtime_error("Destination must be an HTTP(S) tus URL, S3 URL, or Azure URL");
    }
    if (url.scheme == "http" && !allow_http) {
        throw std::runtime_error("HTTP sends data and tokens unencrypted; use HTTPS or --allow-http");
    }
    std::ranges::transform(url.host, url.host.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return url;
}

std::string encode_url(std::string_view value, bool keep_slashes) {
    auto unreserved = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    };
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char c : value) {
        if (unreserved(c) || (keep_slashes && c == '/')) {
            result += static_cast<char>(c);
        } else {
            result += '%';
            result += hex[c / 16];
            result += hex[c % 16];
        }
    }
    return result;
}

std::string CloudTarget::key(const std::string& relative) const {
    return prefix.empty() ? relative : prefix + "/" + relative;
}

CloudTarget cloud_target(const std::string& value, const std::string& scheme) {
    const auto separator = scheme.size() + 3;
    if (!value.starts_with(scheme + "://") || value.find_first_of("?#") != std::string::npos) {
        throw std::runtime_error("Destination must be " + scheme + "://container/optional-prefix");
    }
    const auto slash = value.find('/', separator);
    auto container = value.substr(separator, slash - separator);
    if (container.empty() ||
        container.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.$") != std::string::npos) {
        throw std::runtime_error("Invalid destination bucket or container name");
    }
    std::string prefix;
    if (slash != std::string::npos) {
        const auto first = value.find_first_not_of('/', slash);
        if (first != std::string::npos) {
            prefix = value.substr(first, value.find_last_not_of('/') - first + 1);
        }
    }
    return {std::move(container), std::move(prefix)};
}

}
