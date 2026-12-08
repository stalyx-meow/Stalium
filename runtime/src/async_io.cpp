#include "stalium/runtime/async_io.hpp"

#include "concurrency_internal.hpp"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <filesystem>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace stalium::runtime {
namespace {

constexpr std::int64_t ioError = -2;
constexpr std::int64_t endOfFile = -1;
using Clock = std::chrono::steady_clock;

class IoCompletion {
  public:
    void finish(std::int64_t value) {
        const std::lock_guard lock(mutex_);
        if (!result_) {
            result_ = value;
            ready_.notify_one();
        }
    }

    [[nodiscard]] bool finished() {
        const std::lock_guard lock(mutex_);
        return result_.has_value();
    }

    [[nodiscard]] std::int64_t wait() {
        std::unique_lock lock(mutex_);
        if (!has_concurrency_cancellation()) {
            ready_.wait(lock, [&] { return result_.has_value(); });
            return *result_;
        }

        while (!result_) {
            if (current_concurrency_job_cancelled()) {
                result_ = ioError;
                break;
            }
            // The completion and scope cancellation use independent signals.
            ready_.wait_for(lock, std::chrono::milliseconds(1),
                            [&] { return result_.has_value(); });
        }
        return *result_;
    }

  private:
    std::mutex mutex_;
    std::condition_variable ready_;
    std::optional<std::int64_t> result_;
};

#ifdef _WIN32
std::int64_t read_byte(const std::string &path, std::int64_t offset) {
    const auto nativePath = std::filesystem::u8path(path);
    const auto attributes = GetFileAttributesW(nativePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return ioError;
    }
    const auto handle = CreateFileW(nativePath.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return ioError;
    }
    const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, CloseHandle);
    LARGE_INTEGER position{};
    position.QuadPart = offset;
    if (GetFileType(file.get()) != FILE_TYPE_DISK ||
        !SetFilePointerEx(file.get(), position, nullptr, FILE_BEGIN)) {
        return ioError;
    }
    unsigned char byte{};
    DWORD read{};
    if (!ReadFile(file.get(), &byte, sizeof(byte), &read, nullptr)) {
        return GetLastError() == ERROR_HANDLE_EOF ? endOfFile : ioError;
    }
    return read == 0 ? endOfFile : byte;
}
#else
class FileDescriptor {
  public:
    explicit FileDescriptor(int handle) noexcept : handle_(handle) {}
    FileDescriptor(const FileDescriptor &) = delete;
    FileDescriptor &operator=(const FileDescriptor &) = delete;
    ~FileDescriptor() {
        ::close(handle_);
    }

  private:
    int handle_;
};

std::int64_t read_byte(const std::string &path, std::int64_t offset) {
    if (!std::in_range<off_t>(offset)) {
        return ioError;
    }
    int handle{};
    do {
        // A FIFO at this path must not park a blocking worker during open.
        handle = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (handle == -1 && errno == EINTR);
    if (handle == -1) {
        return ioError;
    }
    const FileDescriptor file(handle);
    struct stat metadata{};
    if (::fstat(handle, &metadata) == -1 || !S_ISREG(metadata.st_mode)) {
        return ioError;
    }
    unsigned char byte{};
    ssize_t read{};
    do {
        read = ::pread(handle, &byte, sizeof(byte), static_cast<off_t>(offset));
    } while (read == -1 && errno == EINTR);
    if (read == -1) {
        return ioError;
    }
    return read == 0 ? endOfFile : byte;
}
#endif

class FilePool {
  public:
    FilePool() {
        for (auto &worker : workers_) {
            worker = std::jthread([this](std::stop_token stop) { run(stop); });
        }
    }

    void submit(std::string_view path, std::int64_t offset,
                std::shared_ptr<IoCompletion> completion) {
        const std::lock_guard lock(mutex_);
        jobs_.push_back({std::string(path), offset, std::move(completion)});
        changed_.notify_one();
    }

  private:
    struct Job {
        std::string path;
        std::int64_t offset;
        std::shared_ptr<IoCompletion> completion;
    };

    void run(std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (changed_.wait(lock, stop, [&] { return !jobs_.empty(); }) &&
               !stop.stop_requested()) {
            auto job = std::move(jobs_.front());
            jobs_.pop_front();
            lock.unlock();
            if (!job.completion->finished()) {
                try {
                    job.completion->finish(read_byte(job.path, job.offset));
                } catch (const std::exception &) {
                    job.completion->finish(ioError);
                }
            }
            lock.lock();
        }
    }

    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Job> jobs_;
    std::array<std::jthread, 2> workers_;
};

class TimerLoop {
  public:
    TimerLoop() : thread_([this](std::stop_token stop) { run(stop); }) {}

    void submit(Clock::time_point deadline, std::shared_ptr<IoCompletion> completion) {
        const std::lock_guard lock(mutex_);
        timers_.emplace(deadline, std::move(completion));
        changed_.notify_one();
    }

    void cancel(Clock::time_point deadline, const std::shared_ptr<IoCompletion> &completion) {
        const std::lock_guard lock(mutex_);
        const auto [start, end] = timers_.equal_range(deadline);
        for (auto timer = start; timer != end; ++timer) {
            if (timer->second == completion) {
                timers_.erase(timer);
                changed_.notify_one();
                break;
            }
        }
    }

  private:
    void run(std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (changed_.wait(lock, stop, [&] { return !timers_.empty(); }) &&
               !stop.stop_requested()) {
            const auto deadline = timers_.begin()->first;
            if (deadline > Clock::now()) {
                changed_.wait_until(lock, stop, deadline, [&] {
                    return timers_.empty() || timers_.begin()->first != deadline;
                });
                if (stop.stop_requested()) {
                    return;
                }
                continue;
            }

            auto complete = std::move(timers_.begin()->second);
            timers_.erase(timers_.begin());
            lock.unlock();
            complete->finish(0);
            lock.lock();
        }
    }

    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::multimap<Clock::time_point, std::shared_ptr<IoCompletion>> timers_;
    std::jthread thread_;
};

std::int64_t await_read(std::int64_t offset, const void *const *roots) {
    if (!roots[0] || offset < 0 || current_concurrency_job_cancelled()) {
        return ioError;
    }

    const auto *bytes = static_cast<const char *>(roots[0]);
    std::int64_t length{};
    std::memcpy(&length, bytes, sizeof(length));
    if (length <= 0 || !std::in_range<std::size_t>(length)) {
        return ioError;
    }
    const std::string_view path(bytes + sizeof(length), static_cast<std::size_t>(length));
    if (path.find('\0') != std::string_view::npos) {
        return ioError;
    }

    static FilePool pool;
    auto completion = std::make_shared<IoCompletion>();
    pool.submit(path, offset, completion);
    return completion->wait();
}

std::int64_t await_timer(std::int64_t milliseconds, const void *const *) {
    const auto maximum =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::duration::max());
    if (milliseconds < 0 || milliseconds > maximum.count() || current_concurrency_job_cancelled()) {
        return ioError;
    }
    if (milliseconds == 0) {
        return 0;
    }

    const auto now = Clock::now();
    const auto delay =
        std::chrono::duration_cast<Clock::duration>(std::chrono::milliseconds(milliseconds));
    if (now > Clock::time_point::max() - delay) {
        return ioError;
    }

    static TimerLoop timers;
    const auto deadline = now + delay;
    auto completion = std::make_shared<IoCompletion>();
    timers.submit(deadline, completion);
    const auto result = completion->wait();
    if (result == ioError) {
        timers.cancel(deadline, completion);
    }
    return result;
}

template <auto Await>
IntTask *step(Context *, void *frame, const void **roots, void *result) noexcept {
    std::int64_t argument{};
    std::memcpy(&argument, frame, sizeof(argument));
    auto value = ioError;
    try {
        value = Await(argument, roots);
    } catch (const std::exception &) {
        // Allocation and native service startup failures use the same I/O status.
    }
    std::memcpy(result, &value, sizeof(value));
    return nullptr;
}

} // namespace

IntTask *stalium_runtime_v1_async_read_byte(Context *context, const void *path,
                                            std::int64_t offset) noexcept {
    auto *task = stalium_runtime_v1_task_create_relocatable(
        context, step<await_read>, sizeof(offset), 1, sizeof(std::int64_t), nullptr, 0);
    if (task) {
        std::memcpy(stalium_runtime_v1_task_frame(task), &offset, sizeof(offset));
        stalium_runtime_v1_task_roots(task)[0] = path;
    }
    return task;
}

IntTask *stalium_runtime_v1_async_sleep(Context *context, std::int64_t milliseconds) noexcept {
    auto *task = stalium_runtime_v1_task_create_relocatable(
        context, step<await_timer>, sizeof(milliseconds), 0, sizeof(milliseconds), nullptr, 0);
    if (task) {
        std::memcpy(stalium_runtime_v1_task_frame(task), &milliseconds, sizeof(milliseconds));
    }
    return task;
}

} // namespace stalium::runtime
