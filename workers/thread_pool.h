#pragma once

#include <cstddef>
#include <functional>

namespace data_upload {

void run_tasks(std::size_t count, std::size_t workers, const std::function<bool(std::size_t)>& task,
               bool stop_on_failure);

}
