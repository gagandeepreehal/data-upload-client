#pragma once

#include <string>
#include <string_view>

namespace data_upload {

std::string sha256(std::string_view input);
std::string base64(std::string_view input);
std::string base64_decode(std::string_view input);
std::string hmac_sha256_base64(std::string_view key, std::string_view input);

}
