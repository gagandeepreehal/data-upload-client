#pragma once

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

namespace data_upload {

inline constexpr std::uint64_t mib = 1024 * 1024;

inline std::string environment(const std::string& name) {
    const char* value = std::getenv(name.c_str());
    return value == nullptr ? std::string{} : value;
}

inline std::uint64_t number(std::string_view value, std::string_view name) {
    std::uint64_t result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        throw std::runtime_error("Invalid unsigned integer for " + std::string(name));
    }
    return result;
}

}
