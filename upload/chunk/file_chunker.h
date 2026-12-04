#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace data_upload {

std::uint64_t adaptive_chunk_size(std::uint64_t length);
std::string read_chunk(std::ifstream& stream, std::uint64_t offset, std::uint64_t length);
void copy_chunk(std::ifstream& stream, std::uint64_t length, const std::filesystem::path& output);

}
