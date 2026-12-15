#include "Core/JobSystem.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace StrataEngine {

namespace {
    struct QueuedJob {
        std::function<void()> fn;
        JobCounter*           counter = nullptr;
    };

    std::vector<std::thread> g_workers;
    std::queue<QueuedJob>    g_jobs;
    std::mutex               g_mutex;
    std::condition_variable  g_cv;
    std::condition_variable  g_doneCv;
    std::atomic<bool>        g_running{ false };
    std::atomic<u32>         g_activeJobs{ 0 };

    void RunSingleJob(QueuedJob& item) {
        if (item.fn) {
            item.fn();
        }
        if (item.counter) {
            item.counter->remaining.fetch_sub(1, std::memory_order_release);
        }
        if (g_activeJobs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_doneCv.notify_all();
        }
    }

    bool TryPopAndRunOne() {
        QueuedJob item{};
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_jobs.empty()) return false;
            item = std::move(g_jobs.front());
            g_jobs.pop();
        }
        RunSingleJob(item);
        return true;
    }
}

void JobSystem::Init(u32 workerCount) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_running.load(std::memory_order_acquire)) return;
        g_running.store(true, std::memory_order_release);
    }

    const u32 hw = std::thread::hardware_concurrency();
    const u32 count = workerCount > 0 ? workerCount : (hw > 1 ? hw - 1 : 1);

    g_workers.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        g_workers.emplace_back([]() {
            while (true) {
                QueuedJob item{};
                {
                    std::unique_lock<std::mutex> lock(g_mutex);
                    g_cv.wait(lock, []() {
                        return !g_running.load(std::memory_order_acquire) || !g_jobs.empty();
                    });
                    if (!g_running.load(std::memory_order_acquire) && g_jobs.empty()) return;
                    item = std::move(g_jobs.front());
                    g_jobs.pop();
                }
                RunSingleJob(item);
            }
        });
    }
}

void JobSystem::Shutdown() {
    {
        // Hold mutex while flipping g_running so no worker misses notify_all (fixes lost wakeup)
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_running.load(std::memory_order_acquire)) return;
        g_running.store(false, std::memory_order_release);
    }
    g_cv.notify_all();
    g_doneCv.notify_all();

    for (auto& w : g_workers) {
        if (w.joinable()) w.join();
    }
    g_workers.clear();

    std::lock_guard<std::mutex> lock(g_mutex);
    while (!g_jobs.empty()) g_jobs.pop();
    g_activeJobs.store(0, std::memory_order_release);
}

void JobSystem::Execute(std::function<void()> job) {
    Execute(std::move(job), nullptr);
}

void JobSystem::Execute(std::function<void()> job, JobCounter* counter) {
    if (!job) return;
    if (!g_running.load(std::memory_order_acquire)) {
        job();
        return;
    }
    if (counter) {
        counter->remaining.fetch_add(1, std::memory_order_relaxed);
    }
    g_activeJobs.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_jobs.push(QueuedJob{ std::move(job), counter });
    }
    g_cv.notify_one();
}

void JobSystem::ParallelFor(u32 count, u32 batchSize, const std::function<void(u32, u32)>& fn) {
    if (count == 0 || !fn) return;
    const u32 step = std::max(1u, batchSize);
    if (!g_running.load(std::memory_order_acquire) || count <= step) {
        fn(0, count);
        return;
    }

    JobCounter counter{};
    for (u32 start = 0; start < count; start += step) {
        const u32 end = std::min(count, start + step);
        Execute([start, end, &fn]() { fn(start, end); }, &counter);
    }
    Wait(counter);
}

void JobSystem::Wait(JobCounter& counter) {
    while (counter.remaining.load(std::memory_order_acquire) > 0) {
        if (!TryPopAndRunOne()) {
            std::this_thread::yield();
        }
    }
}

void JobSystem::WaitAll() {
    // Cooperatively drain jobs so WaitAll never deadlocks even if invoked from a worker thread
    while (g_activeJobs.load(std::memory_order_acquire) > 0) {
        if (!TryPopAndRunOne()) {
            std::unique_lock<std::mutex> lock(g_mutex);
            if (g_activeJobs.load(std::memory_order_acquire) == 0) break;
            if (g_jobs.empty()) {
                g_doneCv.wait_for(lock, std::chrono::milliseconds(1), []() {
                    return g_activeJobs.load(std::memory_order_acquire) == 0 || !g_jobs.empty();
                });
            }
        }
    }
}

bool JobSystem::IsRunning() noexcept {
    return g_running.load(std::memory_order_acquire);
}

u32 JobSystem::GetWorkerCount() noexcept {
    return static_cast<u32>(g_workers.size());
}

} // namespace StrataEngine
