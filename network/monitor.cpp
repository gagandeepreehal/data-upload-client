#include "network/monitor.h"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <stdexcept>
#include <thread>

namespace data_upload {

namespace {
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> stopped{false};

void on_signal(int) {
    stopped.store(true, std::memory_order_relaxed);
}
}

void install_signal_handlers() {
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
}

bool interrupted() {
    return stopped.load(std::memory_order_relaxed);
}

void wait_or_cancel(std::chrono::milliseconds duration) {
    const auto end = std::chrono::steady_clock::now() + duration;
    while (!interrupted() && std::chrono::steady_clock::now() < end) {
        using namespace std::chrono_literals;
        std::this_thread::sleep_until(std::min(end, std::chrono::steady_clock::now() + 100ms));
    }
    if (interrupted()) {
        throw std::runtime_error("Upload interrupted");
    }
}

}
