#include "stalium/runtime/runtime.hpp"

#include <chrono>
#include <cstddef>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>
#include <memory>
#include <thread>

namespace {

using namespace stalium::runtime;

TEST(NativeRuntimeTest, ArrayStorageSurvivesSubsequentAllocations) {
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    auto *first = stalium_runtime_v1_int_array(context.get(), 2);
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(first[0], 2);
    first[1] = 41;
    for (int index = 0; index < 32; ++index) {
        auto *other = stalium_runtime_v1_int_array(context.get(), 1);
        ASSERT_NE(other, nullptr);
        EXPECT_NE(other, first);
        EXPECT_EQ(other[1], 0);
    }
    EXPECT_EQ(first[1], 41);
}

TEST(NativeRuntimeTest, RejectsInvalidAllocationRequests) {
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    EXPECT_EQ(stalium_runtime_v1_int_array(nullptr, 0), nullptr);
    EXPECT_EQ(stalium_runtime_v1_int_array(context.get(), -1), nullptr);
    EXPECT_EQ(stalium_runtime_v1_int_array(context.get(), std::numeric_limits<std::int64_t>::max()),
              nullptr);
}

} // namespace

TEST(NativeRuntimeTest, ManagedCollectionKeepsRootsAcrossFrames) {
    using namespace stalium::runtime;
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    auto *first = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(first, nullptr);
    first[1] = 41;
    const int external = 0;
    const void *outer[] = {first, &external};
    ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), outer, 2), 1);
    auto *second = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(second, nullptr);
    const void *inner[] = {second, first};
    ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), inner, 2), 1);
    ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 1), nullptr);
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    EXPECT_EQ(first[1], 41);
    stalium_runtime_v1_gc_pop(context.get());
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    EXPECT_EQ(first[1], 41);
    outer[0] = nullptr;
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 0);
    stalium_runtime_v1_gc_pop(context.get());
}

TEST(NativeRuntimeTest, TaskHandlesRejectOtherContextsAndCacheResults) {
    using namespace stalium::runtime;
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> owner(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> other(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(owner);
    ASSERT_TRUE(other);
    const auto add = [](Context *, const std::int64_t *args) noexcept { return args[0] + args[1]; };
    auto *task = stalium_runtime_v1_task_create(owner.get(), add, 2);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(stalium_runtime_v1_task_argument(task, -1, 1), 0);
    EXPECT_EQ(stalium_runtime_v1_task_argument(task, 2, 1), 0);
    EXPECT_EQ(stalium_runtime_v1_task_argument(task, 0, 40), 1);
    EXPECT_EQ(stalium_runtime_v1_task_argument(task, 1, 2), 1);
    EXPECT_EQ(stalium_runtime_v1_task_await(other.get(), task), nullptr);
    const auto *result = stalium_runtime_v1_task_await(owner.get(), task);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(*result, 42);
    EXPECT_EQ(stalium_runtime_v1_task_argument(task, 0, 99), 0);
    EXPECT_EQ(stalium_runtime_v1_task_await(owner.get(), task), result);
}

TEST(NativeRuntimeTest, ManagedObjectsTraceDeclaredFieldsAndCollectCycles) {
    struct Payload {
        const void *object;
        const void *array;
        const void *untraced;
    };
    constexpr std::int64_t refs[] = {offsetof(Payload, object), offsetof(Payload, array)};
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    auto *first = stalium_runtime_v1_gc_object(context.get(), sizeof(Payload), refs, 2);
    auto *second = stalium_runtime_v1_gc_object(context.get(), sizeof(Payload), refs, 2);
    auto *array = stalium_runtime_v1_gc_int_array(context.get(), 1);
    const auto *distractor = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(array, nullptr);
    ASSERT_NE(distractor, nullptr);
    array[1] = 42;
    const Payload firstFields{second, array, distractor};
    const Payload secondFields{first, nullptr, nullptr};
    std::memcpy(first, &firstFields, sizeof(Payload));
    std::memcpy(second, &secondFields, sizeof(Payload));
    const void *roots[] = {first};
    ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), roots, 1), 1);
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    EXPECT_EQ(array[1], 42);
    roots[0] = nullptr;
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 3);
    stalium_runtime_v1_gc_pop(context.get());
}

TEST(NativeRuntimeTest, ManagedObjectAllocatorValidatesMetadata) {
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    constexpr std::int64_t invalid[] = {sizeof(const void *)};
    EXPECT_EQ(stalium_runtime_v1_gc_object(context.get(), -1, nullptr, 0), nullptr);
    EXPECT_EQ(stalium_runtime_v1_gc_object(context.get(), 0, nullptr, 1), nullptr);
    EXPECT_EQ(stalium_runtime_v1_gc_object(context.get(), sizeof(const void *), invalid, 1),
              nullptr);
    EXPECT_NE(stalium_runtime_v1_gc_object(context.get(), 0, nullptr, 0), nullptr);
}

TEST(NativeRuntimeTest, OldObjectStoresRetainYoungReferences) {
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    constexpr std::int64_t offsets[] = {0};
    auto *holder = stalium_runtime_v1_gc_object(context.get(), sizeof(void *), offsets, 1);
    ASSERT_NE(holder, nullptr);
    const void *roots[] = {holder};
    ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), roots, 1), 1);

    // Trigger the first allocation collection and promote the holder.
    for (int index = 0; index < 32; ++index) {
        ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 0), nullptr);
    }
    auto *young = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(young, nullptr);
    young[1] = 42;
    const void *reference = young;
    std::memcpy(holder, &reference, sizeof(reference));
    stalium_runtime_v1_gc_write_barrier(context.get(), holder);

    // The next nursery collection must discover the child through the barrier.
    for (int index = 0; index < 31; ++index) {
        ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 0), nullptr);
    }
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    roots[0] = nullptr;
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 2);
    stalium_runtime_v1_gc_pop(context.get());
}

TEST(NativeRuntimeTest, FullCollectionsReclaimPromotedAllocations) {
    for (const bool waitForFull : {false, true}) {
        std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
            stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
        ASSERT_TRUE(context);
        const void *roots[] = {stalium_runtime_v1_gc_int_array(context.get(), 1)};
        ASSERT_NE(roots[0], nullptr);
        ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), roots, 1), 1);
        for (int index = 0; index < 32; ++index) {
            ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 0), nullptr);
        }
        roots[0] = nullptr;
        const auto allocations = waitForFull ? 128 : 32;
        for (int index = 0; index < allocations; ++index) {
            ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 0), nullptr);
        }
        // The explicit full collection also reclaims the last scratch array.
        EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), waitForFull ? 1 : 2);
        stalium_runtime_v1_gc_pop(context.get());
    }
}

TEST(NativeRuntimeTest, TypedCollectionsTraceEachManagedValue) {
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    constexpr std::int64_t offsets[] = {0};
    const auto equal = [](const void *a, const void *b) noexcept {
        return std::memcmp(a, b, sizeof(std::int64_t)) == 0;
    };
    auto *array = stalium_runtime_v1_gc_array(context.get(), 2, sizeof(void *), offsets, 1);
    auto *table = stalium_runtime_v1_gc_table(context.get(), sizeof(std::int64_t), sizeof(void *),
                                              offsets, 1, equal);
    ASSERT_NE(array, nullptr);
    ASSERT_NE(table, nullptr);
    const void *roots[] = {array, table};
    ASSERT_EQ(stalium_runtime_v1_gc_push(context.get(), roots, 2), 1);
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 0);

    auto *first = stalium_runtime_v1_gc_int_array(context.get(), 1);
    auto *second = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    first[1] = 20;
    second[1] = 22;
    const void *firstReference = first;
    const void *secondReference = second;
    std::memcpy(static_cast<std::byte *>(array) + sizeof(std::int64_t) + sizeof(void *),
                &firstReference, sizeof(firstReference));
    stalium_runtime_v1_gc_write_barrier(context.get(), static_cast<ObjectPayload *>(array));
    const std::int64_t key = 7;
    ASSERT_EQ(stalium_runtime_v1_table_put(context.get(), table, &key, &secondReference), 1);

    for (int index = 0; index < 31; ++index) {
        ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 1), nullptr);
    }
    EXPECT_EQ(first[1] + second[1], 42);
    EXPECT_EQ(stalium_runtime_v1_table_length(table), 1);
    const auto *stored = stalium_runtime_v1_table_find(table, &key);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(std::memcmp(stored, &secondReference, sizeof(secondReference)), 0);
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 1);
    stalium_runtime_v1_gc_pop(context.get());
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 4);
}

TEST(NativeRuntimeTest, SuspendedTaskKeepsRootsDuringChildExecution) {
    const auto producer = [](Context *runtime, const std::int64_t *, void *frame,
                             const void **roots, std::int64_t *result) noexcept -> IntTask * {
        IntTask *child{};
        std::memcpy(&child, frame, sizeof(child));
        if (child == nullptr) {
            auto *array = stalium_runtime_v1_gc_int_array(runtime, 1);
            if (array == nullptr) {
                *result = -1;
                return nullptr;
            }
            array[1] = 40;
            roots[0] = array;
            child = stalium_runtime_v1_task_create(
                runtime,
                [](Context *context, const std::int64_t *) noexcept {
                    for (int index = 0; index < 200; ++index) {
                        if (stalium_runtime_v1_gc_int_array(context, 1) == nullptr) {
                            return std::int64_t{-1};
                        }
                    }
                    return std::int64_t{2};
                },
                0);
            std::memcpy(frame, &child, sizeof(child));
            return child;
        }
        const auto *childResult = stalium_runtime_v1_task_result(runtime, child);
        *result = childResult == nullptr
                      ? -1
                      : static_cast<const std::int64_t *>(roots[0])[1] + *childResult;
        return nullptr;
    };
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    auto *task =
        stalium_runtime_v1_task_create_resumable(context.get(), producer, 0, sizeof(IntTask *), 1);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(stalium_runtime_v1_task_result(context.get(), task), nullptr);
    const auto *result = stalium_runtime_v1_task_await(context.get(), task);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(*result, 42);
    EXPECT_EQ(stalium_runtime_v1_task_await(context.get(), task), result);
    EXPECT_GT(stalium_runtime_v1_gc_collect(context.get()), 0);
}

TEST(NativeRuntimeTest, MovingYoungCollectionRewritesRootsAndCyclicFields) {
    using namespace stalium::runtime;
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create_moving(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    constexpr std::int64_t offsets[] = {0};
    const void *left = stalium_runtime_v1_gc_object(context.get(), sizeof(void *), offsets, 1);
    const void *right = stalium_runtime_v1_gc_object(context.get(), sizeof(void *), offsets, 1);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    std::memcpy(const_cast<void *>(left), &right, sizeof(right));
    std::memcpy(const_cast<void *>(right), &left, sizeof(left));
    const void *roots[] = {left, left};
    ASSERT_EQ(stalium_runtime_v1_gc_push_moving(context.get(), roots, 2), 1);
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 0);
    EXPECT_NE(roots[0], left);
    EXPECT_EQ(roots[1], roots[0]);
    const void *next{};
    std::memcpy(&next, roots[0], sizeof(next));
    ASSERT_NE(next, nullptr);
    EXPECT_NE(next, right);
    const void *back{};
    std::memcpy(&back, next, sizeof(back));
    EXPECT_EQ(back, roots[0]);
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 0);
    EXPECT_EQ(roots[0], back);
    stalium_runtime_v1_gc_pop(context.get());
    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 2);
}

TEST(NativeRuntimeTest, AutomaticOldCollectionReclaimsPromotedGarbage) {
    using namespace stalium::runtime;
    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context(
        stalium_runtime_v1_create_moving(), stalium_runtime_v1_destroy);
    ASSERT_TRUE(context);
    constexpr std::int64_t offsets[] = {0};
    const void *holder = stalium_runtime_v1_gc_object(context.get(), sizeof(void *), offsets, 1);
    const void *dead = stalium_runtime_v1_gc_object(context.get(), 0, nullptr, 0);
    ASSERT_NE(holder, nullptr);
    ASSERT_NE(dead, nullptr);
    const void *roots[] = {holder, dead};
    ASSERT_EQ(stalium_runtime_v1_gc_push_moving(context.get(), roots, 2), 1);
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context.get()), 0);
    roots[1] = nullptr;

    auto *child = stalium_runtime_v1_gc_int_array(context.get(), 1);
    ASSERT_NE(child, nullptr);
    child[1] = 42;
    std::memcpy(const_cast<void *>(roots[0]), &child, sizeof(child));
    stalium_runtime_v1_gc_write_barrier(context.get(),
                                        static_cast<const ObjectPayload *>(roots[0]));
    // Leave the same number of uncollected filler arrays regardless of old-mark timing.
    for (int index = 1; index < 32 * 20; ++index) {
        ASSERT_NE(stalium_runtime_v1_gc_int_array(context.get(), 0), nullptr);
        if (index % 32 == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    EXPECT_EQ(stalium_runtime_v1_gc_collect(context.get()), 32);
    const std::int64_t *current{};
    std::memcpy(&current, roots[0], sizeof(current));
    ASSERT_NE(current, nullptr);
    EXPECT_NE(current, child);
    EXPECT_EQ(current[1], 42);
    stalium_runtime_v1_gc_pop(context.get());
}
