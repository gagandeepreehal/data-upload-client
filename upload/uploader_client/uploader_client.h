#pragma once

#include "config/client_config.h"
#include "upload/http/http_client/http_client.h"
#include "upload/http/request/request.h"
#include "upload/uploader_client/uploader_client_interface.h"

#include <optional>


namespace data_upload {

class UploaderClient final : public IUploaderClient {
public:
    explicit UploaderClient(Config config);
    Result upload(const File& file, FileSnapshot initial) const override;

private:
    std::string location(const std::string& value) const;
    std::string create(const File& file, std::uint64_t size) const;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> offset(const std::string& url) const;
    std::optional<std::uint64_t> patch(const std::string& url, std::uint64_t position, std::string_view data) const;

    Config config_;
    Url endpoint_;
    Headers headers_;
};

}
