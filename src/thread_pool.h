#pragma once
#include <condition_variable>

#include <functional>
#include <future>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

class ThreadPool {
   public:
    explicit ThreadPool(size_t n = std::thread::hardware_concurrency()) {
        if (n == 0) {
            n = 4;
        }
        for (size_t i = 0; i < n; ++i) {
            m_workers.emplace_back([this] -> void {
                for (;;) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lk(m_mutex);
                        m_cv.wait(lk, [this] -> bool { return m_stop || !m_tasks.empty(); });
                        if (m_stop && m_tasks.empty()) {
                            return;
                        }
                        task = std::move(m_tasks.front());
                        m_tasks.pop();
                    }
                    task();
                }
            });
        }
    }
    ~ThreadPool() {
        shutdown();
    }
    template <class F, class... Args>
    auto submit(F&& f, Args&&... args) -> std::future<std::invoke_result_t<F, Args...>> {
        using R = std::invoke_result_t<F, Args...>;
        auto task = std::make_shared<std::packaged_task<R()>>(
            [f = std::forward<F>(f), ... args = std::forward<Args>(args)]() mutable -> R {
                return std::invoke(f, args...);
            });
        std::future<R> fut = task->get_future();
        {
            std::unique_lock<std::mutex> lk(m_mutex);
            m_tasks.emplace([task] -> void { (*task)(); });
        }
        m_cv.notify_one();
        return fut;
    }
    [[nodiscard]] auto size() const -> size_t {
        return m_workers.size();
    }
    auto drain() -> void {
        std::future<void> f = submit([]() -> void {});
        f.get();
    }
    auto shutdown() -> void {
        {
            std::unique_lock<std::mutex> lk(m_mutex);
            if (m_stop) {
                return;
            }
            m_stop = true;
        }
        m_cv.notify_all();
        for (auto& t : m_workers) {
            if (t.joinable()) {
                t.join();
            }
        }
        m_workers.clear();
    }

   private:
    std::vector<std::thread> m_workers;
    std::queue<std::function<void()>> m_tasks;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_stop = false;
};
