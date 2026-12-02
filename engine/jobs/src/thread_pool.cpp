#include "strata/jobs/thread_pool.h"

namespace strata::jobs {

ThreadPool::ThreadPool(std::uint32_t thread_count)
    : ThreadPool(PoolOptions{.thread_count = thread_count}) {}

ThreadPool::ThreadPool(const PoolOptions& options)
    : scheduler_(std::make_unique<Scheduler>(options)) {}

ThreadPool::~ThreadPool() = default;
ThreadPool::ThreadPool(ThreadPool&&) noexcept = default;
ThreadPool& ThreadPool::operator=(ThreadPool&&) noexcept = default;

}
