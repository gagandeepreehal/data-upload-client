#include "verifier/sha256/sha256_verifier.h"

#include <array>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <stdexcept>

namespace data_upload {

std::string sha256(std::string_view input) {
    std::array<unsigned char, 32> bytes{};
    unsigned int size = 0;
    if (!EVP_Digest(input.data(), input.size(), bytes.data(), &size, EVP_sha256(), nullptr)) {
        throw std::runtime_error("Cannot compute SHA-256");
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (const unsigned char byte : bytes) {
        result += hex[byte / 16];
        result += hex[byte % 16];
    }
    return result;
}

std::string base64(std::string_view input) {
    if (input.empty()) return {};
    std::string result(4 * ((input.size() + 2) / 3), '\0');
    const auto size = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(result.data()),
        reinterpret_cast<const unsigned char*>(input.data()), static_cast<int>(input.size()));
    if (size < 0) throw std::runtime_error("Cannot encode base64");
    result.resize(static_cast<std::size_t>(size));
    return result;
}

std::string base64_decode(std::string_view input) {
    const auto equal = input.find('=');
    if (input.empty() || input.size() % 4 != 0 || input.size() > 4096 ||
        (equal != std::string_view::npos &&
         (input.find_first_not_of('=', equal) != std::string_view::npos || input.size() - equal > 2))) {
        throw std::runtime_error("Invalid base64 account key");
    }
    std::string result(input.size() * 3 / 4, '\0');
    const auto size = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(result.data()),
        reinterpret_cast<const unsigned char*>(input.data()), static_cast<int>(input.size()));
    if (size < 0) throw std::runtime_error("Invalid base64 account key");
    const auto padding = equal == std::string_view::npos ? 0 : input.size() - equal;
    result.resize(static_cast<std::size_t>(size) - padding);
    return result;
}

std::string hmac_sha256_base64(std::string_view key, std::string_view input) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int size = 0;
    const auto* digest = HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
        reinterpret_cast<const unsigned char*>(input.data()), input.size(), bytes.data(), &size);
    if (!digest) throw std::runtime_error("Cannot sign Azure request");
    return base64({reinterpret_cast<const char*>(digest), size});
}

}
