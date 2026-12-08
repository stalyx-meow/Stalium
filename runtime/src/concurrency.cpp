#include "stalium/runtime/concurrency.hpp"

#include "concurrency_internal.hpp"
#include "stalium/runtime/runtime.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace stalium::runtime {
namespace {

struct Cancellation {
    const Cancellation *parent;
    std::atomic<bool> requested{false};

    bool cancelled() const noexcept {
        for (auto *source = this; source; source = source->parent) {
            if (source->requested.load(std::memory_order_acquire)) {
                return true;
            }
        }
        return false;
    }
};

class Executor;

struct ActiveScope;
thread_local const ActiveScope *activeScope = nullptr;

struct ActiveScope {
    const Context *context;
    const Cancellation *cancellation;
    const ActiveScope *previous = activeScope;

    ActiveScope(const Context *context, const Cancellation *cancellation) noexcept
        : context(context), cancellation(cancellation) {
        activeScope = this;
    }

    ActiveScope(const ActiveScope &) = delete;
    ActiveScope &operator=(const ActiveScope &) = delete;

    ~ActiveScope() {
        activeScope = previous;
    }
};

struct Worker {
    Executor *executor;
    std::size_t index;
};
thread_local Worker worker{};

using ContextOwner = std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)>;

std::optional<std::int64_t> run_isolated(ConcurrentBody body, std::int64_t argument, bool moving,
                                         const Cancellation *cancellation = nullptr) noexcept {
    const ContextOwner context(moving ? stalium_runtime_v1_create_moving()
                                      : stalium_runtime_v1_create(),
                               stalium_runtime_v1_destroy);
    if (!context) {
        return std::nullopt;
    }
    const ActiveScope active(context.get(), cancellation);
    return body(context.get(), nullptr, argument);
}

} // namespace

struct ScopedTask {
    TaskGroup *group;
    ConcurrentBody body;
    std::int64_t argument;
    bool moving;
    bool complete{};
    std::optional<std::int64_t> value;
};

struct TaskGroup {
    Cancellation cancellation;
    std::unordered_map<ScopedTask *, std::unique_ptr<ScopedTask>> children;
    Executor *executor{};
    bool active{true};

    explicit TaskGroup(const Cancellation *parent) noexcept : cancellation{parent} {}
};

struct NativeThread {
    std::optional<std::int64_t> value;
    std::jthread thread;
};

namespace {

class Executor {
  public:
    Executor() : queues_(std::clamp(std::thread::hardware_concurrency(), 2U, 8U)) {
        workers_.reserve(queues_.size());
        try {
            for (std::size_t index = 0; index < queues_.size(); ++index) {
                workers_.emplace_back([this, index] { work(index); });
            }
        } catch (...) {
            stop();
            throw;
        }
    }

    ~Executor() {
        stop();
    }

    void enqueue(ScopedTask &task) {
        {
            const std::lock_guard lock(mutex_);
            auto &queue = queues_[worker.executor == this ? worker.index : nextQueue_];
            queue.push_back(&task);
            nextQueue_ = (nextQueue_ + 1) % queues_.size();
        }
        changed_.notify_all();
    }

    void wait(ScopedTask &task) noexcept {
        std::unique_lock lock(mutex_);
        if (worker.executor != this) {
            changed_.wait(lock, [&] { return task.complete; });
            return;
        }
        while (!task.complete) {
            // Running a sibling here can block the caller that must cancel it.
            if (take_pending(task)) {
                lock.unlock();
                run(task);
                lock.lock();
            } else {
                changed_.wait(lock);
            }
        }
    }

  private:
    void stop() noexcept {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
    }

    ScopedTask *take_job(std::size_t index) noexcept {
        if (auto &own = queues_[index]; !own.empty()) {
            auto *task = own.back();
            own.pop_back();
            return task;
        }
        for (std::size_t offset = 1; offset < queues_.size(); ++offset) {
            auto &peer = queues_[(index + offset) % queues_.size()];
            if (!peer.empty()) {
                auto *task = peer.front();
                peer.pop_front();
                return task;
            }
        }
        return nullptr;
    }

    bool take_pending(const ScopedTask &task) noexcept {
        for (auto &queue : queues_) {
            const auto entry = std::ranges::find(queue, &task);
            if (entry != queue.end()) {
                queue.erase(entry);
                return true;
            }
        }
        return false;
    }

    void run(ScopedTask &task) noexcept {
        const auto result =
            run_isolated(task.body, task.argument, task.moving, &task.group->cancellation);
        {
            const std::lock_guard lock(mutex_);
            task.value = result;
            task.complete = true;
        }
        changed_.notify_all();
    }

    void work(std::size_t index) noexcept {
        worker = {this, index};
        std::unique_lock lock(mutex_);
        for (;;) {
            if (auto *task = take_job(index)) {
                lock.unlock();
                run(*task);
                lock.lock();
            } else if (stopping_) {
                return;
            } else {
                changed_.wait(lock);
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::deque<ScopedTask *>> queues_;
    std::size_t nextQueue_{};
    bool stopping_{};
    // Join workers before destroying the state they access.
    std::vector<std::jthread> workers_;
};

} // namespace

struct ConcurrencyState {
    std::unordered_map<TaskGroup *, std::unique_ptr<TaskGroup>> groups;
    std::unique_ptr<Executor> executor;
    // Join native threads before the context's worker pool shuts down.
    std::unordered_map<NativeThread *, std::unique_ptr<NativeThread>> threads;
};

namespace {

ConcurrencyState &ensure_concurrency(Context *context) {
    if (auto *state = get_concurrency(context)) {
        return *state;
    }
    auto state = std::make_unique<ConcurrencyState>();
    auto *result = state.get();
    set_concurrency(context, state.release());
    return *result;
}

bool is_active_group(Context *context, TaskGroup *group) noexcept {
    const auto *state = get_concurrency(context);
    return state && state->groups.contains(group) && group->active;
}

const Cancellation *context_cancellation(const Context *context) noexcept {
    return activeScope && activeScope->context == context ? activeScope->cancellation : nullptr;
}

} // namespace

void destroy_concurrency(ConcurrencyState *state) noexcept {
    delete state;
}

bool has_concurrency_cancellation() noexcept {
    return activeScope && activeScope->cancellation;
}

bool current_concurrency_job_cancelled() noexcept {
    return activeScope && activeScope->cancellation && activeScope->cancellation->cancelled();
}

std::int32_t stalium_runtime_v1_with_task_group(Context *context, GroupBody body, void *environment,
                                                std::int64_t *result) noexcept {
    if (!context || !body || !result) {
        return 0;
    }
    TaskGroup *group;
    try {
        auto owner = std::make_unique<TaskGroup>(context_cancellation(context));
        group = owner.get();
        ensure_concurrency(context).groups.emplace(group, std::move(owner));
    } catch (...) {
        return 0;
    }
    const ActiveScope active(context, &group->cancellation);
    const auto value = body(context, environment, group);
    group->active = false;
    bool complete = true;
    for (const auto &[handle, child] : group->children) {
        group->executor->wait(*child);
        complete &= child->value.has_value();
    }
    if (!complete) {
        return 0;
    }
    *result = value;
    return 1;
}

ScopedTask *stalium_runtime_v1_group_spawn(Context *context, TaskGroup *group, ConcurrentBody body,
                                           std::int64_t argument) noexcept {
    if (!body || !is_active_group(context, group)) {
        return nullptr;
    }
    try {
        if (!group->executor) {
            auto &state = *get_concurrency(context);
            if (!worker.executor && !state.executor) {
                state.executor = std::make_unique<Executor>();
            }
            group->executor = worker.executor ? worker.executor : state.executor.get();
        }
        auto owner =
            std::make_unique<ScopedTask>(ScopedTask{.group = group,
                                                    .body = body,
                                                    .argument = argument,
                                                    .moving = context_uses_moving_gc(context),
                                                    .value = std::nullopt});
        auto *task = owner.get();
        const auto entry = group->children.emplace(task, std::move(owner)).first;
        try {
            group->executor->enqueue(*task);
        } catch (...) {
            group->children.erase(entry);
            return nullptr;
        }
        return task;
    } catch (...) {
        return nullptr;
    }
}

const std::int64_t *stalium_runtime_v1_group_join(Context *context, TaskGroup *group,
                                                  ScopedTask *task) noexcept {
    if (!is_active_group(context, group) || !group->children.contains(task)) {
        return nullptr;
    }
    group->executor->wait(*task);
    return task->value ? &*task->value : nullptr;
}

std::int32_t stalium_runtime_v1_group_cancel(Context *context, TaskGroup *group) noexcept {
    if (!is_active_group(context, group)) {
        return 0;
    }
    group->cancellation.requested.store(true, std::memory_order_release);
    return 1;
}

std::int32_t stalium_runtime_v1_is_cancelled(Context *context) noexcept {
    const auto *cancellation = context_cancellation(context);
    return cancellation && cancellation->cancelled();
}

NativeThread *stalium_runtime_v1_thread_start(Context *context, ConcurrentBody body,
                                              std::int64_t argument) noexcept {
    if (!context || !body) {
        return nullptr;
    }
    try {
        auto owner = std::make_unique<NativeThread>();
        auto *thread = owner.get();
        auto &threads = ensure_concurrency(context).threads;
        const auto entry = threads.emplace(thread, std::move(owner)).first;
        try {
            const bool moving = context_uses_moving_gc(context);
            thread->thread = std::jthread([thread, body, argument, moving] {
                thread->value = run_isolated(body, argument, moving);
            });
        } catch (...) {
            threads.erase(entry);
            return nullptr;
        }
        return thread;
    } catch (...) {
        return nullptr;
    }
}

const std::int64_t *stalium_runtime_v1_thread_join(Context *context,
                                                   NativeThread *thread) noexcept {
    const auto *state = get_concurrency(context);
    if (!state || !state->threads.contains(thread)) {
        return nullptr;
    }
    try {
        if (thread->thread.joinable()) {
            thread->thread.join();
        }
    } catch (...) {
        return nullptr;
    }
    return thread->value ? &*thread->value : nullptr;
}

std::int32_t stalium_runtime_v1_native_thread(Context *context, ConcurrentBody body,
                                              std::int64_t argument,
                                              std::int64_t *result) noexcept {
    if (!result) {
        return 0;
    }
    const auto *value = stalium_runtime_v1_thread_join(
        context, stalium_runtime_v1_thread_start(context, body, argument));
    if (!value) {
        return 0;
    }
    *result = *value;
    return 1;
}

} // namespace stalium::runtime
