#include "crawler/crawler.h"
#include <algorithm>

namespace data_upload {

namespace fs = std::filesystem;

std::vector<File> crawl(const fs::path& source) {
    const auto root = fs::canonical(source);
    if (fs::is_regular_file(root)) {
        return {{root, root.filename().generic_string()}};
    }
    if (!fs::is_directory(root)) {
        throw std::runtime_error("Source is not a regular file or directory: " + root.string());
    }

    std::vector<File> files;
    for (const auto& item : fs::recursive_directory_iterator(root)) {
        if (fs::is_regular_file(item.symlink_status())) {
            files.push_back({item.path(), item.path().lexically_relative(root).generic_string()});
        }
    }
    std::ranges::sort(files, {}, &File::relative);
    return files;
}

}
