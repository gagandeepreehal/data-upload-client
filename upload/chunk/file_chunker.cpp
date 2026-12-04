#include "upload/chunk/file_chunker.h"
#include "common/helper.h"

#include <algorithm>
#include <limits>

namespace data_upload {

std::uint64_t adaptive_chunk_size(std::uint64_t length) {
    constexpr std::uint64_t mb = 1000000;
    if (length >= 900 * mb) return 500 * mb;
    if (length >= 500 * mb) return 250 * mb;
    if (length >= 100 * mb) return 50 * mb;
    if (length >= 10 * mb) return 2 * mb;
    return std::max<std::uint64_t>(1, length);
}

std::string read_chunk(std::ifstream& stream, std::uint64_t offset, std::uint64_t length) {
    if (length > std::numeric_limits<std::size_t>::max() ||
        length > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()) ||
        offset > static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw std::runtime_error("Chunk exceeds the platform file size limit");
    }
    std::string bytes(static_cast<std::size_t>(length), '\0');
    stream.seekg(static_cast<std::streamoff>(offset));
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(length))) {
        throw std::runtime_error("Could not read requested chunk from local file");
    }
    return bytes;
}

void copy_chunk(std::ifstream& stream, std::uint64_t length, const std::filesystem::path& output) {
    std::ofstream part(output, std::ios::binary | std::ios::trunc);
    std::string buffer(mib, '\0');
    while (length > 0) {
        const auto count = static_cast<std::streamsize>(std::min<std::uint64_t>(length, buffer.size()));
        if (!stream.read(buffer.data(), count) || !part.write(buffer.data(), count)) {
            throw std::runtime_error("Could not stage S3 multipart data");
        }
        length -= static_cast<std::uint64_t>(count);
    }
    part.close();
    if (!part) throw std::runtime_error("Could not close staged S3 part");
}

}
