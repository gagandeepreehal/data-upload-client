#pragma once

#include "filer/file.h"
#include <vector>

namespace data_upload {

std::vector<File> crawl(const std::filesystem::path& source);

}
