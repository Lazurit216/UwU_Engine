#pragma once

#include "Engine/Core.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace UwU_Engine
{
    enum class JobPriority
    {
        Frame,
        Background
    };

    class UWU_API JobSystem
    {
        struct Job;
        struct Impl;

    public:
        using Handle = std::shared_ptr<const Job>;
        using Task = std::function<void()>;
        using RangeTask = std::function<void(std::uint32_t begin, std::uint32_t end)>;

        JobSystem();
        ~JobSystem();

        JobSystem(const JobSystem&) = delete;
        JobSystem& operator=(const JobSystem&) = delete;

        // Manage the scheduler and submit work from the thread that owns this object.
        // Task bodies must not call back into the scheduler.
        void Initialize();
        void Shutdown();
        std::uint32_t WorkerCount() const;

        // Work may run on the caller when enkiTS helps the scheduler.
        Handle Submit(Task task, JobPriority priority = JobPriority::Background);

        // Each call to task receives a non-overlapping half-open range [begin, end).
        Handle Dispatch(std::uint32_t itemCount, std::uint32_t minBatchSize,
            RangeTask task, JobPriority priority = JobPriority::Frame);

        static bool IsComplete(const Handle& handle);

        // Wait on the owner thread. A task exception is rethrown here.
        void Wait(const Handle& handle);
        void CollectCompleted();

    private:
        std::unique_ptr<Impl> m_impl;
    };
}
