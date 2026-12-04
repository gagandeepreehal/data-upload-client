#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace data_upload {

using Headers = std::map<std::string, std::string>;

struct Response {
    long status = 0;
    Headers headers;
    std::string header(std::string_view name) const;
};

class HttpTransportError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void initialize_http();
Response request(const std::string& method, const std::string& url,
                 const Headers& headers = {}, std::string_view body = {});
bool retryable(long status);

}
