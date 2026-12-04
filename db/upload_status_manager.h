#pragma once

#include "filer/file.h"
#include <memory>

struct sqlite3;

namespace data_upload {

class UploadStatusManager {
public:
    explicit UploadStatusManager(const std::filesystem::path& path);
    ~UploadStatusManager();

    void update(const std::string& destination_id, const File& file, FileSnapshot snapshot,
                const std::string& status) const;

private:
    struct CloseDb { void operator()(sqlite3* db) const; };
    std::unique_ptr<sqlite3, CloseDb> db_;
};

}
