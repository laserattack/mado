#pragma once

#include <thread>
#include <utility>
#include <vector>

namespace mado::common {

/// Owns threads and joins them before destruction. Methods must be called
/// from the owning thread, not concurrently or from the managed threads.
class Thread_Group {
  public:
    /// Creates an empty group without starting threads.
    Thread_Group() = default;

    /// Copying is disabled because the group owns its threads.
    Thread_Group(const Thread_Group &) = delete;
    /// Copy assignment is disabled because the group owns its threads.
    Thread_Group &operator=(const Thread_Group &) = delete;

    /// Joins remaining threads before destroying the group.
    ~Thread_Group() {
        join();
    }

    /// Starts a thread that owns and invokes `function`. The function must
    /// handle its own exceptions. Already started threads remain owned if
    /// starting another thread fails.
    /// @throws std::system_error If the thread cannot be started.
    /// @throws ... Any exception from constructing the callable.
    template <class Function>
    void start(Function &&function) {
        threads_.emplace_back(std::forward<Function>(function));
    }

    /// Waits for all started threads to finish. Repeated calls are harmless;
    /// additional threads may be started after joining earlier threads.
    /// @throws std::system_error If joining a thread fails.
    void join() {
        for (auto &thread : threads_) {
            if (thread.joinable())
                thread.join();
        }
    }

  private:
    std::vector<std::thread> threads_;
};

} // namespace mado::common
