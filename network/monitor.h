#pragma once

#include <chrono>

namespace data_upload {

void install_signal_handlers();
bool interrupted();
void wait_or_cancel(std::chrono::milliseconds duration);

}
