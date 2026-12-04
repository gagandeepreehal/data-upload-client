#pragma once

#include "filer/file.h"

namespace data_upload {

enum class Result { uploaded, skipped, planned };

class IUploaderClient {
public:
    virtual ~IUploaderClient() = default;
    virtual Result upload(const File& file, FileSnapshot initial) const = 0;
};

}
