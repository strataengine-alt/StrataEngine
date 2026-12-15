#pragma once

#include "Core/Types.hpp"
#include <atomic>
#include <functional>

namespace StrataEngine {

struct JobCounter {
    std::atomic<i32> remaining{ 0 };
};

class JobSystem {
public:
    static void Init(u32 workerCount = 0);
    static void Shutdown();
    static void Execute(std::function<void()> job);
    static void Execute(std::function<void()> job, JobCounter* counter);
    static void ParallelFor(u32 count, u32 batchSize, const std::function<void(u32 begin, u32 end)>& fn);
    static void Wait(JobCounter& counter);
    static void WaitAll();
    static bool IsRunning() noexcept;
    static u32  GetWorkerCount() noexcept;
};

} // namespace StrataEngine
