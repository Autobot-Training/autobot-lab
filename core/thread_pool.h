#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace boron::core {

// Threads that stay around to share out the same kind of work again and again.
class ThreadPool {
public:
    // `threads` counts the caller, which works along. At least 1.
    explicit ThreadPool(size_t threads);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    size_t Threads() const noexcept { return workers_.size() + 1; }
    // Calls `work` once for every number below `count` and returns when all are done. `work` must not throw.
    void ForEach(size_t count, const std::function<void(size_t)>& work);

private:
    void Work();
    void Worker();

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable start_, done_;
    const std::function<void(size_t)>* work_ = nullptr;
    size_t count_ = 0, busy_ = 0;
    std::atomic<size_t> next_{0};
    size_t round_ = 0;
    bool stop_ = false;
};

}  // namespace boron::core
