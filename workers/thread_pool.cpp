#include "workers/thread_pool.h"
#include "network/monitor.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace data_upload {

void run_tasks(std::size_t count, std::size_t workers, const std::function<bool(std::size_t)>& task,
               bool stop_on_failure) {
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    auto process = [&] {
        while (!interrupted() && !(stop_on_failure && failed.load())) {
            const auto index = next.fetch_add(1);
            if (index >= count) return;
            if (!task(index)) failed.store(true);
        }
    };
    std::vector<std::thread> threads;
    try {
        for (std::size_t index = 1; index < std::min(count, workers); ++index) {
            threads.emplace_back(process);
        }
        process();
    } catch (...) {
        failed.store(true);
        for (auto& thread : threads) thread.join();
        throw;
    }
    for (auto& thread : threads) thread.join();
}

}
