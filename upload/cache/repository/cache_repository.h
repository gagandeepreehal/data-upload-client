#pragma once

#include "filer/file.h"

namespace data_upload {

class ResumeRecord {
public:
    ResumeRecord(const std::filesystem::path& directory, const std::string& endpoint, const File& file);
    ~ResumeRecord();
    ResumeRecord(const ResumeRecord&) = delete;
    ResumeRecord& operator=(const ResumeRecord&) = delete;

    std::string load(FileSnapshot initial) const;
    void save(const std::string& url, FileSnapshot initial) const;

private:
    std::filesystem::path path_;
    int lock_ = -1;
};

}
