#include "stalium/runtime/concurrency.hpp"
#include "stalium/runtime/runtime.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#include <memory>
#include <thread>

namespace {

using namespace stalium::runtime;
using ContextOwner = std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)>;

ContextOwner context() {
    return ContextOwner(stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
}

std::int64_t increment(Context *, void *, std::int64_t value) noexcept {
    return value + 1;
}

struct Observations {
    Context *owner{};
    TaskGroup *group{};
    ScopedTask *task{};
    std::thread::id parentThread;
    std::atomic<bool> started{};
    std::atomic<bool> release{};
    std::atomic<int> arrivals{};
    std::atomic<int> completed{};
};

// The C++ test callback can synchronize with the test via an atomic pointer.
// Generated Stalium callbacks receive only their isolated context and scalar argument.
std::atomic<Observations *> observations;

template <class Ready> bool wait_until(Ready ready) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

TEST(ConcurrencyRuntimeTest, GroupRunsChildrenConcurrentlyAndWaitsForUnjoinedChildren) {
    const auto owner = context();
    ASSERT_TRUE(owner);
    Observations state{.owner = owner.get(), .parentThread = std::this_thread::get_id()};
    observations.store(&state);
    const auto body = [](Context *ownerContext, void *environment, TaskGroup *group) noexcept {
        const auto child = [](Context *childContext, void *callbackEnvironment,
                              std::int64_t argument) noexcept -> std::int64_t {
            auto &state = *observations.load();
            if (childContext != state.owner && callbackEnvironment == nullptr &&
                std::this_thread::get_id() != state.parentThread) {
                ++state.arrivals;
            }
            if (wait_until([&] { return state.arrivals.load() == 2; })) {
                ++state.completed;
            }
            return argument;
        };
        return stalium_runtime_v1_group_spawn(ownerContext, group, child, 1) &&
                       stalium_runtime_v1_group_spawn(ownerContext, group, child, 2) &&
                       environment == observations.load()
                   ? std::int64_t{42}
                   : std::int64_t{-1};
    };
    std::int64_t result{};
    ASSERT_EQ(stalium_runtime_v1_with_task_group(owner.get(), body, &state, &result), 1);
    EXPECT_EQ(result, 42);
    EXPECT_EQ(state.completed, 2);
}

TEST(ConcurrencyRuntimeTest, JoinsCacheResultsAndRejectForeignAndExpiredHandles) {
    const auto owner = context();
    const auto other = context();
    ASSERT_TRUE(owner);
    ASSERT_TRUE(other);
    Observations state;
    const auto body = [](Context *context, void *environment, TaskGroup *group) noexcept {
        auto &state = *static_cast<Observations *>(environment);
        state.group = group;
        state.task = stalium_runtime_v1_group_spawn(context, group, increment, 41);
        EXPECT_TRUE(state.task);
        const auto *result = stalium_runtime_v1_group_join(context, group, state.task);
        EXPECT_EQ(stalium_runtime_v1_group_join(context, group, state.task), result);
        EXPECT_EQ(stalium_runtime_v1_group_join(state.owner, group, state.task), nullptr);
        return result ? *result : -1;
    };
    state.owner = other.get();
    std::int64_t result{};
    ASSERT_EQ(stalium_runtime_v1_with_task_group(owner.get(), body, &state, &result), 1);
    EXPECT_EQ(result, 42);
    EXPECT_EQ(stalium_runtime_v1_group_cancel(owner.get(), state.group), 0);
    EXPECT_EQ(stalium_runtime_v1_group_join(owner.get(), state.group, state.task), nullptr);
    const auto next = [](Context *context, void *environment, TaskGroup *group) noexcept {
        const auto &state = *static_cast<Observations *>(environment);
        EXPECT_NE(group, state.group);
        EXPECT_EQ(stalium_runtime_v1_group_join(context, group, state.task), nullptr);
        return std::int64_t{0};
    };
    EXPECT_EQ(stalium_runtime_v1_with_task_group(owner.get(), next, &state, &result), 1);
}

TEST(ConcurrencyRuntimeTest, RunningAndNestedChildrenObserveCooperativeCancellation) {
    const auto owner = context();
    ASSERT_TRUE(owner);
    Observations state;
    observations.store(&state);
    const auto body = [](Context *context, void *, TaskGroup *group) noexcept {
        const auto child = [](Context *context, void *, std::int64_t value) noexcept {
            observations.load()->started.store(true);
            if (!wait_until([&] { return stalium_runtime_v1_is_cancelled(context) != 0; })) {
                return std::int64_t{-1};
            }
            const auto nested = [](Context *context, void *, TaskGroup *group) noexcept {
                const auto grandchild = [](Context *context, void *, std::int64_t value) noexcept {
                    return stalium_runtime_v1_is_cancelled(context) ? value : -1;
                };
                auto *task = stalium_runtime_v1_group_spawn(context, group, grandchild, 40);
                const auto *result = stalium_runtime_v1_group_join(context, group, task);
                return result ? *result : -1;
            };
            std::int64_t inherited{};
            return stalium_runtime_v1_with_task_group(context, nested, nullptr, &inherited)
                       ? value + inherited
                       : -1;
        };
        auto *task = stalium_runtime_v1_group_spawn(context, group, child, 2);
        EXPECT_TRUE(wait_until([] { return observations.load()->started.load(); }));
        EXPECT_EQ(stalium_runtime_v1_group_cancel(context, group), 1);
        EXPECT_EQ(stalium_runtime_v1_group_cancel(context, group), 1);
        const auto *result = stalium_runtime_v1_group_join(context, group, task);
        return result ? *result : -1;
    };
    std::int64_t result{};
    EXPECT_EQ(stalium_runtime_v1_is_cancelled(owner.get()), 0);
    ASSERT_EQ(stalium_runtime_v1_with_task_group(owner.get(), body, nullptr, &result), 1);
    EXPECT_EQ(result, 42);
    EXPECT_EQ(stalium_runtime_v1_is_cancelled(owner.get()), 0);
}

TEST(ConcurrencyRuntimeTest, NestedJoinsMakeProgressWhenWorkersAreBusy) {
    const auto owner = context();
    ASSERT_TRUE(owner);
    const auto outer = [](Context *context, void *, TaskGroup *group) noexcept {
        const auto child = [](Context *context, void *, std::int64_t value) noexcept {
            const auto nested = [](Context *context, void *environment, TaskGroup *group) noexcept {
                const auto input = *static_cast<std::int64_t *>(environment);
                auto *task = stalium_runtime_v1_group_spawn(context, group, increment, input);
                const auto *result = stalium_runtime_v1_group_join(context, group, task);
                return result ? *result : -1;
            };
            std::int64_t result{};
            return stalium_runtime_v1_with_task_group(context, nested, &value, &result) ? result
                                                                                        : -1;
        };
        ScopedTask *tasks[24]{};
        for (auto &task : tasks) {
            task = stalium_runtime_v1_group_spawn(context, group, child, 2);
        }
        std::int64_t total{};
        for (auto *task : tasks) {
            const auto *result = stalium_runtime_v1_group_join(context, group, task);
            if (!result) {
                return std::int64_t{-1};
            }
            total += *result;
        }
        return total;
    };
    std::int64_t result{};
    ASSERT_EQ(stalium_runtime_v1_with_task_group(owner.get(), outer, nullptr, &result), 1);
    EXPECT_EQ(result, 72);
}

TEST(ConcurrencyRuntimeTest, NestedJoinDoesNotRunSiblingWaitingForCancellation) {
    const auto owner = context();
    ASSERT_TRUE(owner);
    Observations state;
    observations.store(&state);
    const auto body = [](Context *context, void *, TaskGroup *group) noexcept {
        const auto park = [](Context *child, void *, std::int64_t) noexcept {
            ++observations.load()->arrivals;
            return wait_until([&] { return stalium_runtime_v1_is_cancelled(child) != 0; })
                       ? std::int64_t{1}
                       : std::int64_t{0};
        };
        const auto otherWorkers = std::clamp(std::thread::hardware_concurrency(), 2U, 8U) - 1;
        for (unsigned index = 0; index < otherWorkers; ++index) {
            if (!stalium_runtime_v1_group_spawn(context, group, park, 0)) {
                (void)stalium_runtime_v1_group_cancel(context, group);
                return std::int64_t{-1};
            }
        }
        const auto coordinator = [](Context *child, void *, std::int64_t) noexcept {
            const auto nested = [](Context *context, void *, TaskGroup *group) noexcept {
                const auto sibling = [](Context *siblingContext, void *, std::int64_t) noexcept {
                    const auto cancelled = wait_until(
                        [&] { return stalium_runtime_v1_is_cancelled(siblingContext) != 0; });
                    return cancelled ? std::int64_t{1} : std::int64_t{0};
                };
                auto *waiting = stalium_runtime_v1_group_spawn(context, group, sibling, 0);
                auto *target = stalium_runtime_v1_group_spawn(context, group, increment, 40);
                const auto *result = stalium_runtime_v1_group_join(context, group, target);
                (void)stalium_runtime_v1_group_cancel(context, group);
                const auto *observed = stalium_runtime_v1_group_join(context, group, waiting);
                return result && observed ? *result + *observed : std::int64_t{-1};
            };
            std::int64_t result{};
            return stalium_runtime_v1_with_task_group(child, nested, nullptr, &result)
                       ? result
                       : std::int64_t{-1};
        };
        const auto allParked = wait_until(
            [&] { return observations.load()->arrivals.load() == static_cast<int>(otherWorkers); });
        auto *task =
            allParked ? stalium_runtime_v1_group_spawn(context, group, coordinator, 0) : nullptr;
        const auto *result = stalium_runtime_v1_group_join(context, group, task);
        (void)stalium_runtime_v1_group_cancel(context, group);
        return result ? *result : std::int64_t{-1};
    };
    std::int64_t result{};
    ASSERT_EQ(stalium_runtime_v1_with_task_group(owner.get(), body, nullptr, &result), 1);
    EXPECT_EQ(result, 42);
}

TEST(ConcurrencyRuntimeTest, NativeThreadsJoinAndContextDestructionDrainsUnjoinedThreads) {
    auto owner = context();
    const auto other = context();
    ASSERT_TRUE(owner);
    ASSERT_TRUE(other);
    Observations state{.owner = owner.get(), .parentThread = std::this_thread::get_id()};
    observations.store(&state);
    const auto child = [](Context *context, void *environment, std::int64_t value) noexcept {
        auto &state = *observations.load();
        state.started.store(true);
        if (context == state.owner || environment != nullptr ||
            std::this_thread::get_id() == state.parentThread) {
            return std::int64_t{-1};
        }
        if (!wait_until([&] { return state.release.load(); })) {
            return std::int64_t{-2};
        }
        ++state.completed;
        return value;
    };
    auto *thread = stalium_runtime_v1_thread_start(owner.get(), child, 42);
    ASSERT_TRUE(thread);
    EXPECT_TRUE(wait_until([&] { return state.started.load(); }));
    EXPECT_EQ(stalium_runtime_v1_thread_join(other.get(), thread), nullptr);
    state.release.store(true);
    const auto *result = stalium_runtime_v1_thread_join(owner.get(), thread);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, 42);
    EXPECT_EQ(stalium_runtime_v1_thread_join(owner.get(), thread), result);
    ASSERT_TRUE(stalium_runtime_v1_thread_start(owner.get(), child, 27));
    owner.reset();
    EXPECT_EQ(state.completed, 2);
}

TEST(ConcurrencyRuntimeTest, RejectsMissingCallbacksAndResultStorage) {
    const auto owner = context();
    ASSERT_TRUE(owner);
    std::int64_t result = 23;
    EXPECT_EQ(stalium_runtime_v1_with_task_group(owner.get(), nullptr, nullptr, &result), 0);
    EXPECT_EQ(stalium_runtime_v1_native_thread(owner.get(), increment, 41, nullptr), 0);
    EXPECT_EQ(stalium_runtime_v1_thread_start(owner.get(), nullptr, 41), nullptr);
    EXPECT_EQ(stalium_runtime_v1_group_spawn(owner.get(), nullptr, increment, 41), nullptr);
    EXPECT_EQ(stalium_runtime_v1_thread_join(owner.get(), nullptr), nullptr);
    EXPECT_EQ(result, 23);
    ASSERT_EQ(stalium_runtime_v1_native_thread(owner.get(), increment, 41, &result), 1);
    EXPECT_EQ(result, 42);
}

} // namespace
