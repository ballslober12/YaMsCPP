#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace yam {

// Tiny fixed-size thread pool. Work runs on worker threads; completion callbacks
// are queued and executed on the main thread by poll().
class AsyncRunner {
public:
    explicit AsyncRunner(int workers = 4) {
        for (int i = 0; i < workers; ++i) threads_.emplace_back([this] { workerLoop(); });
    }

    ~AsyncRunner() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& t : threads_)
            if (t.joinable()) t.join();
    }

    AsyncRunner(const AsyncRunner&) = delete;
    AsyncRunner& operator=(const AsyncRunner&) = delete;

    void run(std::function<void()> work, std::function<void()> done = {}) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks_.push([this, work = std::move(work), done = std::move(done)] {
                try {
                    work();
                } catch (...) {
                }
                if (done) {
                    std::lock_guard<std::mutex> lk(doneMutex_);
                    done_.push(std::move(done));
                }
            });
        }
        cv_.notify_one();
    }

    // Call from the main/UI thread once per frame.
    void poll() {
        std::queue<std::function<void()>> ready;
        {
            std::lock_guard<std::mutex> lock(doneMutex_);
            std::swap(ready, done_);
        }
        while (!ready.empty()) {
            ready.front()();
            ready.pop();
        }
    }

private:
    void workerLoop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
                if (stop_ && tasks_.empty()) return;
                task = std::move(tasks_.front());
                tasks_.pop();
            }
            task();
        }
    }

    std::vector<std::thread> threads_;
    std::queue<std::function<void()>> tasks_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};

    std::queue<std::function<void()>> done_;
    std::mutex doneMutex_;
};

} // namespace yam
