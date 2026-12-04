#pragma once

#include <string>
#include <string_view>

namespace data_upload {

struct Url {
    std::string full;
    std::string scheme;
    std::string host;
    std::string port;
    std::string path;
    std::string query;
};

Url http_url(const std::string& value, bool allow_http, const std::string& base = {});
std::string encode_url(std::string_view value, bool keep_slashes = false);

struct CloudTarget {
    std::string container;
    std::string prefix;
    std::string key(const std::string& relative) const;
};

CloudTarget cloud_target(const std::string& value, const std::string& scheme);

}
