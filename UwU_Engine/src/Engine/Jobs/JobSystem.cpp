#include "uwupch.h"
#include "JobSystem.h"

#include <TaskScheduler.h>

#include <exception>
#ifdef TRACY_ENABLE
#include <common/TracySystem.hpp>
#include <cstdio>
#endif

namespace UwU_Engine
{
    namespace
    {
        thread_local bool s_executingJob = false;
    }

    struct JobSystem::Job final : enki::ITaskSet
    {
        Job(const JobSystem& owner, std::uint32_t itemCount, std::uint32_t minBatchSize,
            RangeTask task, JobPriority priority)
            : enki::ITaskSet(itemCount, minBatchSize)
            , owner(&owner)
            , task(std::move(task))
        {
            m_Priority = priority == JobPriority::Frame
                ? enki::TASK_PRIORITY_HIGH
                : enki::TASK_PRIORITY_LOW;
        }

        void ExecuteRange(enki::TaskSetPartition range, std::uint32_t) override
        {
            s_executingJob = true;
            try
            {
                task(range.start, range.end);
            }
            catch (...)
            {
                std::scoped_lock lock(errorMutex);
                if (!error)
                    error = std::current_exception();
            }
            s_executingJob = false;
        }

        const JobSystem* const owner;
        const RangeTask task;
        std::mutex errorMutex;
        std::exception_ptr error;
    };

    struct JobSystem::Impl
    {
        void CheckOwnerThread() const
        {
            if (std::this_thread::get_id() != ownerThread || s_executingJob)
                throw std::logic_error("JobSystem must be controlled by its owner thread outside of jobs");
        }

        const std::thread::id ownerThread = std::this_thread::get_id();
        std::vector<std::shared_ptr<Job>> activeJobs;
        enki::TaskScheduler scheduler;
        bool running = false;
    };

    JobSystem::JobSystem()
        : m_impl(std::make_unique<Impl>())
    {
    }

    JobSystem::~JobSystem()
    {
        if (m_impl->running)
            Shutdown();
    }

    void JobSystem::Initialize()
    {
        m_impl->CheckOwnerThread();
        if (m_impl->running)
            return;

        // enkiTS includes the owner thread in this count. Keep at least one worker.
        enki::TaskSchedulerConfig config;
        config.numTaskThreadsToCreate = (std::max)(2u, std::thread::hardware_concurrency()) - 1;
#ifdef TRACY_ENABLE
        config.profilerCallbacks.threadStart = [](uint32_t number)
        {
            char name[32];
            std::snprintf(name, sizeof(name), "enkiTS worker %u", number);
            tracy::SetThreadName(name);
        };
#endif
        m_impl->scheduler.Initialize(config);
        m_impl->running = true;
    }

    void JobSystem::Shutdown()
    {
        m_impl->CheckOwnerThread();
        if (!m_impl->running)
            return;

        m_impl->running = false;
        m_impl->scheduler.WaitforAllAndShutdown();
        m_impl->activeJobs.clear();
    }

    std::uint32_t JobSystem::WorkerCount() const
    {
        m_impl->CheckOwnerThread();
        return m_impl->running ? m_impl->scheduler.GetNumTaskThreads() - 1 : 0;
    }

    JobSystem::Handle JobSystem::Submit(Task task, JobPriority priority)
    {
        if (!task)
            throw std::invalid_argument("Cannot submit an empty job");

        return Dispatch(1, 1, [task = std::move(task)](std::uint32_t, std::uint32_t)
            {
                task();
            }, priority);
    }

    JobSystem::Handle JobSystem::Dispatch(std::uint32_t itemCount, std::uint32_t minBatchSize,
        RangeTask task, JobPriority priority)
    {
        m_impl->CheckOwnerThread();
        if (!m_impl->running)
            throw std::logic_error("JobSystem is not running");
        if (!task || minBatchSize == 0)
            throw std::invalid_argument("JobSystem dispatch requires a task and a positive batch size");
        if (itemCount == 0)
            return {};

        auto job = std::make_shared<Job>(*this, itemCount, minBatchSize, std::move(task), priority);
        // enkiTS keeps a raw pointer. The engine owns the task even if the caller drops its handle.
        m_impl->activeJobs.push_back(job);
        m_impl->scheduler.AddTaskSetToPipe(job.get());
        return job;
    }

    bool JobSystem::IsComplete(const Handle& handle)
    {
        return !handle || handle->GetIsComplete();
    }

    void JobSystem::Wait(const Handle& handle)
    {
        m_impl->CheckOwnerThread();
        if (!handle)
            return;
        if (handle->owner != this)
            throw std::invalid_argument("Cannot wait for a job owned by another JobSystem");

        if (!handle->GetIsComplete())
            m_impl->scheduler.WaitforTask(handle.get(), handle->m_Priority);

        if (handle->error)
            std::rethrow_exception(handle->error);
    }

    void JobSystem::CollectCompleted()
    {
        m_impl->CheckOwnerThread();
        std::erase_if(m_impl->activeJobs, [](const auto& job) { return job->GetIsComplete(); });
    }
}
