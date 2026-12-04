#pragma once

#include "config/client_config.h"
#include "upload/http/http_client/http_client.h"
#include "upload/http/request/request.h"
#include "upload/uploader_client/uploader_client_interface.h"

namespace data_upload {

class AzureClient final : public IUploaderClient {
public:
    explicit AzureClient(Config config);
    Result upload(const File& file, FileSnapshot initial) const override;

private:
    using Parameters = std::map<std::string, std::string>;

    Response send(const std::string& method, const std::string& blob,
                  const Parameters& query, Headers headers, std::string_view body) const;

    Config config_;
    CloudTarget target_;
    Url endpoint_;
    std::string account_;
    std::string key_;
    std::string sas_;
};

}
