#pragma once

#include <cstdint>

namespace stalium::runtime {

struct Context;
struct TaskGroup;
struct ScopedTask;
struct NativeThread;
using GroupBody = std::int64_t (*)(Context *, void *, TaskGroup *) noexcept;
using ConcurrentBody = std::int64_t (*)(Context *, void *, std::int64_t) noexcept;

extern "C" {
// The scope body runs in the calling context. Scope exit waits for all children.
[[nodiscard]] std::int32_t stalium_runtime_v1_with_task_group(Context *context, GroupBody body,
                                                              void *environment,
                                                              std::int64_t *result) noexcept;
// Child callbacks receive a new context and a null environment.
[[nodiscard]] ScopedTask *stalium_runtime_v1_group_spawn(Context *context, TaskGroup *group,
                                                         ConcurrentBody body,
                                                         std::int64_t argument) noexcept;
// Cached results belong to the context. Return null for invalid handles or failed jobs.
[[nodiscard]] const std::int64_t *stalium_runtime_v1_group_join(Context *context, TaskGroup *group,
                                                                ScopedTask *task) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_group_cancel(Context *context,
                                                           TaskGroup *group) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_is_cancelled(Context *context) noexcept;
// Native threads run separately from the worker pool and join on context destruction.
[[nodiscard]] NativeThread *stalium_runtime_v1_thread_start(Context *context, ConcurrentBody body,
                                                            std::int64_t argument) noexcept;
[[nodiscard]] const std::int64_t *stalium_runtime_v1_thread_join(Context *context,
                                                                 NativeThread *thread) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_native_thread(Context *context, ConcurrentBody body,
                                                            std::int64_t argument,
                                                            std::int64_t *result) noexcept;
}

} // namespace stalium::runtime
