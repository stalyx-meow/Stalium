#include "stalium/runtime/async_io.hpp"
#include "stalium/runtime/concurrency.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace stalium::runtime {
namespace {

auto native_string(std::string_view value) {
    const auto size = static_cast<std::int64_t>(value.size());
    std::vector<char> bytes(sizeof(size) + value.size());
    std::memcpy(bytes.data(), &size, sizeof(size));
    std::memcpy(bytes.data() + sizeof(size), value.data(), value.size());
    return bytes;
}

class AsyncIoTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_NE(context_.get(), nullptr);
        const auto name = "stalium-async-io-test-" + std::to_string(std::random_device{}());
        directory_ = std::filesystem::temp_directory_path() / name;
        ASSERT_TRUE(std::filesystem::create_directory(directory_));
    }

    void TearDown() override {
        if (!directory_.empty()) {
            std::filesystem::remove_all(directory_);
        }
    }

    void expect_result(IntTask *task, std::int64_t expected) {
        ASSERT_NE(task, nullptr);
        const auto *result = static_cast<const std::int64_t *>(
            stalium_runtime_v1_task_await_typed(context_.get(), task));
        ASSERT_NE(result, nullptr);
        EXPECT_EQ(*result, expected);
    }

    std::unique_ptr<Context, decltype(&stalium_runtime_v1_destroy)> context_{
        stalium_runtime_v1_create(), stalium_runtime_v1_destroy};
    std::filesystem::path directory_;
};

TEST_F(AsyncIoTest, ReadStartsOnFirstAwaitAndCachesResult) {
    const auto file = directory_ / "data.bin";
    const auto name = native_string(file.string());
    auto *task = stalium_runtime_v1_async_read_byte(context_.get(), name.data(), 1);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(stalium_runtime_v1_task_typed_result(context_.get(), task), nullptr);

    {
        std::ofstream output(file, std::ios::binary);
        constexpr std::array bytes{static_cast<char>(0), static_cast<char>(0xff)};
        output.write(bytes.data(), bytes.size());
        ASSERT_TRUE(output.good());
    }
    expect_result(task, 255);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), name.data(), 2), -1);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), name.data(), 0), 0);

    ASSERT_TRUE(std::filesystem::remove(file));
    expect_result(task, 255);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), name.data(), 1), -2);
}

TEST_F(AsyncIoTest, ReadRejectsInvalidArgumentsAndNonFiles) {
    const auto directory = native_string(directory_.string());
    const auto embeddedNull = native_string(std::string_view{"file\0other", 10});
    const auto empty = native_string("");
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), directory.data(), 0), -2);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), embeddedNull.data(), 0), -2);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), empty.data(), 0), -2);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), nullptr, 0), -2);
    expect_result(stalium_runtime_v1_async_read_byte(context_.get(), directory.data(), -1), -2);
}

TEST_F(AsyncIoTest, PendingReadFollowsRelocatedPathRoot) {
    const auto file = directory_ / "moving-path.bin";
    {
        std::ofstream output(file, std::ios::binary);
        output.put('+');
        ASSERT_TRUE(output.good());
    }
    const auto path = native_string(file.string());
    context_.reset(stalium_runtime_v1_create_moving());
    ASSERT_NE(context_.get(), nullptr);
    auto *managedPath = stalium_runtime_v1_gc_object(
        context_.get(), static_cast<std::int64_t>(path.size()), nullptr, 0);
    ASSERT_NE(managedPath, nullptr);
    std::memcpy(managedPath, path.data(), path.size());
    const auto originalAddress = reinterpret_cast<std::uintptr_t>(managedPath);
    auto *task = stalium_runtime_v1_async_read_byte(context_.get(), managedPath, 0);
    ASSERT_NE(task, nullptr);
    ASSERT_EQ(stalium_runtime_v1_gc_collect(context_.get()), 0);
    EXPECT_NE(reinterpret_cast<std::uintptr_t>(stalium_runtime_v1_task_roots(task)[0]),
              originalAddress);
    expect_result(task, '+');
}

TEST_F(AsyncIoTest, TimerStartsOnFirstAwaitAndCachesResult) {
    using namespace std::chrono_literals;
    auto *task = stalium_runtime_v1_async_sleep(context_.get(), 10);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(stalium_runtime_v1_task_typed_result(context_.get(), task), nullptr);
    const auto started = std::chrono::steady_clock::now();
    expect_result(task, 0);
    EXPECT_GE(std::chrono::steady_clock::now() - started, 10ms);
    expect_result(task, 0);
    expect_result(stalium_runtime_v1_async_sleep(context_.get(), 0), 0);
    expect_result(stalium_runtime_v1_async_sleep(context_.get(), -1), -2);
    expect_result(
        stalium_runtime_v1_async_sleep(context_.get(), std::numeric_limits<std::int64_t>::max()),
        -2);
}

std::atomic<const void *> threadReadPath;

TEST_F(AsyncIoTest, ExplicitNativeThreadAwaitsFileAndTimerInItsOwnContext) {
    const auto file = directory_ / "native-thread.bin";
    {
        std::ofstream output(file, std::ios::binary);
        output.put('*');
        ASSERT_TRUE(output.good());
    }
    const auto path = native_string(file.string());
    threadReadPath.store(path.data());
    const auto child = [](Context *context, void *, std::int64_t delay) noexcept {
        auto *timer = stalium_runtime_v1_async_sleep(context, delay);
        auto *read = stalium_runtime_v1_async_read_byte(context, threadReadPath.load(), 0);
        const auto *timerResult =
            static_cast<const std::int64_t *>(stalium_runtime_v1_task_await_typed(context, timer));
        const auto *readResult =
            static_cast<const std::int64_t *>(stalium_runtime_v1_task_await_typed(context, read));
        return timerResult && readResult && *timerResult == 0 ? *readResult : -3;
    };
    auto *thread = stalium_runtime_v1_thread_start(context_.get(), child, 2);
    const auto *result = thread ? stalium_runtime_v1_thread_join(context_.get(), thread) : nullptr;
    threadReadPath.store(nullptr);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(*result, '*');
}

struct TimerObservations {
    std::atomic_uint parked{};
    std::atomic_bool timerMayStart{};
};

std::atomic<TimerObservations *> timerObservations;

template <typename Ready> bool wait_for_signal(Ready ready) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

TEST_F(AsyncIoTest, TimerFinishesBeforeSiblingWaitingForCancellation) {
    TimerObservations observations;
    timerObservations.store(&observations);
    const auto body = [](Context *context, void *, TaskGroup *group) noexcept {
        const auto park = [](Context *child, void *, std::int64_t) noexcept {
            ++timerObservations.load()->parked;
            return wait_for_signal([&] { return stalium_runtime_v1_is_cancelled(child) != 0; })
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
        const auto timer = [](Context *child, void *, std::int64_t) noexcept {
            ++timerObservations.load()->parked;
            if (!wait_for_signal([] { return timerObservations.load()->timerMayStart.load(); })) {
                return std::int64_t{-1};
            }
            const auto *result =
                static_cast<const std::int64_t *>(stalium_runtime_v1_task_await_typed(
                    child, stalium_runtime_v1_async_sleep(child, 20)));
            return result ? *result : std::int64_t{-1};
        };
        auto *first = stalium_runtime_v1_group_spawn(context, group, timer, 0);
        const auto allParked =
            wait_for_signal([&] { return timerObservations.load()->parked == otherWorkers + 1; });
        auto *sibling = stalium_runtime_v1_group_spawn(context, group, park, 0);
        timerObservations.load()->timerMayStart.store(true);
        const auto *ready = stalium_runtime_v1_group_join(context, group, first);
        (void)stalium_runtime_v1_group_cancel(context, group);
        const auto *observed = stalium_runtime_v1_group_join(context, group, sibling);
        return allParked && ready && observed ? *ready + *observed : std::int64_t{-1};
    };
    std::int64_t result{};
    const auto status = stalium_runtime_v1_with_task_group(context_.get(), body, nullptr, &result);
    timerObservations.store(nullptr);
    ASSERT_EQ(status, 1);
    EXPECT_EQ(result, 1);
}

TEST_F(AsyncIoTest, WaitingWorkerObservesCancellation) {
    TimerObservations observations;
    timerObservations.store(&observations);
    const auto body = [](Context *context, void *, TaskGroup *group) noexcept {
        const auto child = [](Context *context, void *, std::int64_t) noexcept {
            auto *timer = stalium_runtime_v1_async_sleep(context, 3000);
            ++timerObservations.load()->parked;
            const auto *result = static_cast<const std::int64_t *>(
                stalium_runtime_v1_task_await_typed(context, timer));
            return result ? *result : std::int64_t{-1};
        };
        auto *task = stalium_runtime_v1_group_spawn(context, group, child, 0);
        const auto started = wait_for_signal([] { return timerObservations.load()->parked == 1; });
        (void)stalium_runtime_v1_group_cancel(context, group);
        const auto *result = stalium_runtime_v1_group_join(context, group, task);
        return started && result ? *result : std::int64_t{-1};
    };
    std::int64_t result{};
    const auto status = stalium_runtime_v1_with_task_group(context_.get(), body, nullptr, &result);
    timerObservations.store(nullptr);
    ASSERT_EQ(status, 1);
    EXPECT_EQ(result, -2);
}

} // namespace
} // namespace stalium::runtime
