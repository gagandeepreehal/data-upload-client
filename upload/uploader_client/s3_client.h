#pragma once

#include "config/client_config.h"
#include "upload/http/request/request.h"
#include "upload/uploader_client/uploader_client_interface.h"

namespace data_upload {

class S3Client final : public IUploaderClient {
public:
    explicit S3Client(const Config& config);
    Result upload(const File& file, FileSnapshot initial) const override;

private:
    std::uint64_t chunk_bytes_;
    CloudTarget target_;
};

}
