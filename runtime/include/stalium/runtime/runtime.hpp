#pragma once

#include <cstdint>

namespace stalium::runtime {

struct Context;
struct ObjectPayload;
struct StringIntMap;
struct StringSet;
struct ManagedTable;
using CollectionEqual = bool (*)(const void *, const void *) noexcept;
struct IntTask;
using IntTaskBody = std::int64_t (*)(Context *, const std::int64_t *) noexcept;
// A step returns its pending dependency or writes its result and returns null.
using IntTaskResume = IntTask *(*)(Context *, const std::int64_t *, void *, const void **,
                                   std::int64_t *) noexcept;

using TaskStep = IntTask *(*)(Context *, void *, const void **, void *) noexcept;

// The caller owns the context. Returned array storage belongs to the context
// and stays valid until destruction. Word zero contains the element count.
extern "C" {
[[nodiscard]] Context *stalium_runtime_v1_create() noexcept;
// Compiler-generated code must use the relocatable frame and task interfaces.
[[nodiscard]] Context *stalium_runtime_v1_create_moving() noexcept;
void stalium_runtime_v1_destroy(Context *context) noexcept;
[[nodiscard]] std::int64_t *stalium_runtime_v1_int_array(Context *context,
                                                         std::int64_t count) noexcept;
// Registered slots must remain readable until a matching LIFO pop.
[[nodiscard]] std::int32_t stalium_runtime_v1_gc_push(Context *context, const void *const *slots,
                                                      std::int64_t count) noexcept;
// At each safepoint the collector may replace references in the writable slots.
[[nodiscard]] std::int32_t stalium_runtime_v1_gc_push_moving(Context *context, const void **slots,
                                                             std::int64_t count) noexcept;
void stalium_runtime_v1_gc_pop(Context *context) noexcept;
// Collection starts before allocation. Publish a returned pointer before another safepoint.
[[nodiscard]] std::int64_t *stalium_runtime_v1_gc_int_array(Context *context,
                                                            std::int64_t count) noexcept;
// The array starts with its count, then elements with the compiler-provided stride.
[[nodiscard]] void *stalium_runtime_v1_gc_array(Context *context, std::int64_t count,
                                                std::int64_t stride, const std::int64_t *offsets,
                                                std::int64_t offsetCount) noexcept;
// Tables copy key/value bytes. A zero value size represents a Set.
[[nodiscard]] ManagedTable *stalium_runtime_v1_gc_table(Context *context, std::int64_t keySize,
                                                        std::int64_t valueSize,
                                                        const std::int64_t *valueOffsets,
                                                        std::int64_t offsetCount,
                                                        CollectionEqual equal) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_table_put(Context *context, ManagedTable *table,
                                                        const void *key,
                                                        const void *value) noexcept;
[[nodiscard]] const void *stalium_runtime_v1_table_find(const ManagedTable *table,
                                                        const void *key) noexcept;
[[nodiscard]] std::int64_t stalium_runtime_v1_table_length(const ManagedTable *table) noexcept;
// Offsets identify pointer fields in increasing order. The immutable metadata
// must outlive the returned managed storage.
[[nodiscard]] ObjectPayload *stalium_runtime_v1_gc_object(Context *context, std::int64_t size,
                                                          const std::int64_t *offsets,
                                                          std::int64_t count) noexcept;
// Record stores into managed reference fields before the next allocation safepoint.
void stalium_runtime_v1_gc_write_barrier(Context *context, const ObjectPayload *object) noexcept;
// Requests a full collection of both generations.
[[nodiscard]] std::int64_t stalium_runtime_v1_gc_collect(Context *context) noexcept;
// A task executes on its first await and caches its result in this context.
[[nodiscard]] IntTask *stalium_runtime_v1_task_create(Context *context, IntTaskBody body,
                                                      std::int64_t count) noexcept;
[[nodiscard]] IntTask *stalium_runtime_v1_task_create_resumable(Context *context,
                                                                IntTaskResume resume,
                                                                std::int64_t argumentCount,
                                                                std::int64_t frameSize,
                                                                std::int64_t rootCount) noexcept;
// Generated code initializes the frame and roots before the next safepoint.
[[nodiscard]] IntTask *stalium_runtime_v1_task_create_typed(Context *context, TaskStep step,
                                                            std::int64_t frameSize,
                                                            std::int64_t rootCount,
                                                            std::int64_t resultSize,
                                                            std::int64_t resultRoots) noexcept;
// The final root slots correspond to the result's managed field offsets.
[[nodiscard]] IntTask *stalium_runtime_v1_task_create_relocatable(
    Context *context, TaskStep step, std::int64_t frameSize, std::int64_t rootCount,
    std::int64_t resultSize, const std::int64_t *resultOffsets, std::int64_t resultRoots) noexcept;
[[nodiscard]] void *stalium_runtime_v1_task_frame(IntTask *task) noexcept;
[[nodiscard]] const void **stalium_runtime_v1_task_roots(IntTask *task) noexcept;
[[nodiscard]] const void *stalium_runtime_v1_task_typed_result(Context *context,
                                                               const IntTask *task) noexcept;
[[nodiscard]] const void *stalium_runtime_v1_task_await_typed(Context *context,
                                                              IntTask *task) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_task_argument(IntTask *task, std::int64_t index,
                                                            std::int64_t value) noexcept;
[[nodiscard]] const std::int64_t *stalium_runtime_v1_task_await(Context *context,
                                                                IntTask *task) noexcept;
[[nodiscard]] const std::int64_t *stalium_runtime_v1_task_result(Context *context,
                                                                 const IntTask *task) noexcept;
[[nodiscard]] StringIntMap *stalium_runtime_v1_map_create(Context *context) noexcept;
[[nodiscard]] StringSet *stalium_runtime_v1_set_create(Context *context) noexcept;
// The native compiler provides a length-prefixed UTF-8 string with context lifetime.
[[nodiscard]] std::int32_t stalium_runtime_v1_map_put(StringIntMap *map, const void *key,
                                                      std::int64_t value) noexcept;
[[nodiscard]] const std::int64_t *stalium_runtime_v1_map_get(const StringIntMap *map,
                                                             const void *key) noexcept;
[[nodiscard]] std::int64_t stalium_runtime_v1_map_length(const StringIntMap *map) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_set_add(StringSet *set, const void *key) noexcept;
[[nodiscard]] std::int32_t stalium_runtime_v1_set_contains(const StringSet *set,
                                                           const void *key) noexcept;
[[nodiscard]] std::int64_t stalium_runtime_v1_set_length(const StringSet *set) noexcept;
}

} // namespace stalium::runtime
