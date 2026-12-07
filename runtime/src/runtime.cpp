#include "stalium/runtime/runtime.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace stalium::runtime {

struct StringIntMap {
    std::unordered_map<std::string_view, std::int64_t> entries;
};

struct StringSet {
    std::unordered_set<std::string_view> entries;
};

struct ManagedArray {
    std::unique_ptr<std::int64_t[]> storage;
    bool marked{};
    bool old{};
};

struct ManagedObject {
    std::unique_ptr<std::byte[]> storage;
    std::span<const std::int64_t> referenceOffsets;
    ManagedObject *nextPending{};
    bool marked{};
    bool old{};
    bool remembered{};
};

struct IntTask {
    enum class State { Pending, Executing, Waiting, Complete, Failed };
    Context *owner;
    IntTaskBody body{};
    IntTaskResume resume{};
    TaskStep step{};
    std::unique_ptr<std::byte[]> result;
    std::size_t resultRoots{};
    std::vector<std::int64_t> arguments;
    std::unique_ptr<std::byte[]> frame;
    std::vector<const void *> roots;
    IntTask *parent{};
    State state{State::Pending};
    std::int64_t value{};
};

struct Context {
    std::vector<std::unique_ptr<IntTask>> tasks;
    std::vector<std::span<const void *const>> roots;
    std::unordered_map<const void *, ManagedArray> managedArrays;
    std::unordered_map<const void *, ManagedObject> managedObjects;
    std::size_t allocationsSinceCollection{};
    std::size_t youngCollectionsSinceFull{};
    std::vector<std::unique_ptr<std::int64_t[]>> arrays;
    std::vector<std::unique_ptr<StringIntMap>> maps;
    std::vector<std::unique_ptr<StringSet>> sets;
};

namespace {

std::string_view string_view(const void *opaque) noexcept {
    const auto *bytes = static_cast<const char *>(opaque);
    std::int64_t length{};
    std::memcpy(&length, bytes, sizeof(length));
    return {bytes + sizeof(length), static_cast<std::size_t>(length)};
}

template <typename Collection>
Collection *create_collection(std::vector<std::unique_ptr<Collection>> &owner) noexcept {
    try {
        auto collection = std::make_unique<Collection>();
        auto *result = collection.get();
        owner.push_back(std::move(collection));
        return result;
    } catch (const std::exception &) {
        return nullptr;
    }
}

enum class CollectionScope { Young, Full };

template <typename Heap> std::int64_t sweep(Heap &heap, CollectionScope scope) noexcept {
    std::int64_t reclaimed = 0;
    for (auto entry = heap.begin(); entry != heap.end();) {
        auto &allocation = entry->second;
        if (allocation.marked || (scope == CollectionScope::Young && allocation.old)) {
            allocation.marked = false;
            allocation.old = true;
            ++entry;
        } else {
            entry = heap.erase(entry);
            ++reclaimed;
        }
    }
    return reclaimed;
}

std::int64_t collect(Context &context, CollectionScope scope) noexcept {
    const bool full = scope == CollectionScope::Full;
    ManagedObject *pending = nullptr;
    const auto mark = [&](const void *reference) {
        if (const auto entry = context.managedObjects.find(reference);
            entry != context.managedObjects.end()) {
            auto &object = entry->second;
            if (!object.marked && (full || !object.old)) {
                object.marked = true;
                object.nextPending = pending;
                pending = &object;
            }
        } else if (const auto array = context.managedArrays.find(reference);
                   array != context.managedArrays.end() && (full || !array->second.old)) {
            array->second.marked = true;
        }
    };
    const auto trace = [&](const ManagedObject &object) {
        for (const auto offset : object.referenceOffsets) {
            const void *reference{};
            std::memcpy(&reference, object.storage.get() + offset, sizeof(reference));
            mark(reference);
        }
    };
    for (const auto frame : context.roots) {
        std::ranges::for_each(frame, mark);
    }
    for (const auto &task : context.tasks) {
        if (task->step || task->state == IntTask::State::Executing ||
            task->state == IntTask::State::Waiting) {
            std::ranges::for_each(task->roots, mark);
        }
    }
    for (auto &entry : context.managedObjects) {
        auto &object = entry.second;
        if (!full && object.remembered) {
            trace(object);
        }
        // The sweep promotes every surviving young allocation, so no edge
        // into the young generation carries over to the next collection.
        object.remembered = false;
    }
    while (pending != nullptr) {
        auto &object = *pending;
        pending = std::exchange(object.nextPending, nullptr);
        trace(object);
    }
    context.allocationsSinceCollection = 0;
    context.youngCollectionsSinceFull = full ? 0 : context.youngCollectionsSinceFull + 1;
    return sweep(context.managedArrays, scope) + sweep(context.managedObjects, scope);
}

void allocation_safepoint(Context &context) noexcept {
    constexpr std::size_t collectionInterval = 32;
    constexpr std::size_t youngCollectionsPerFull = 4;
    if (context.allocationsSinceCollection >= collectionInterval) {
        const auto scope = context.youngCollectionsSinceFull == youngCollectionsPerFull
                               ? CollectionScope::Full
                               : CollectionScope::Young;
        (void)collect(context, scope);
    }
}

} // namespace

Context *stalium_runtime_v1_create() noexcept {
    return new (std::nothrow) Context;
}

void stalium_runtime_v1_destroy(Context *context) noexcept {
    delete context;
}

std::int64_t *stalium_runtime_v1_int_array(Context *context, std::int64_t count) noexcept {
    constexpr auto maxCount = std::numeric_limits<std::size_t>::max() / sizeof(std::int64_t) - 1;
    if (context == nullptr || count < 0 || static_cast<std::uint64_t>(count) > maxCount) {
        return nullptr;
    }
    try {
        // Value initialization also keeps the allocation valid until generated code fills it.
        auto storage = std::make_unique<std::int64_t[]>(static_cast<std::size_t>(count) + 1);
        storage[0] = count;
        const auto result = storage.get();
        context->arrays.push_back(std::move(storage));
        return result;
    } catch (const std::exception &) {
        return nullptr;
    }
}

std::int32_t stalium_runtime_v1_gc_push(Context *context, const void *const *slots,
                                        std::int64_t count) noexcept {
    if (context == nullptr || slots == nullptr || count <= 0 ||
        static_cast<std::uint64_t>(count) >
            std::numeric_limits<std::size_t>::max() / sizeof(const void *)) {
        return 0;
    }
    try {
        context->roots.emplace_back(slots, static_cast<std::size_t>(count));
        return 1;
    } catch (const std::exception &) {
        return 0;
    }
}

void stalium_runtime_v1_gc_pop(Context *context) noexcept {
    if (context != nullptr && !context->roots.empty()) {
        context->roots.pop_back();
    }
}

std::int64_t stalium_runtime_v1_gc_collect(Context *context) noexcept {
    return context == nullptr ? 0 : collect(*context, CollectionScope::Full);
}

void stalium_runtime_v1_gc_write_barrier(Context *context, const ObjectPayload *object) noexcept {
    if (context == nullptr || object == nullptr) {
        return;
    }
    if (const auto entry = context->managedObjects.find(object);
        entry != context->managedObjects.end() && entry->second.old) {
        entry->second.remembered = true;
    }
}

std::int64_t *stalium_runtime_v1_gc_int_array(Context *context, std::int64_t count) noexcept {
    constexpr auto maxCount = std::numeric_limits<std::size_t>::max() / sizeof(std::int64_t) - 1;
    if (context == nullptr || count < 0 || static_cast<std::uint64_t>(count) > maxCount) {
        return nullptr;
    }
    allocation_safepoint(*context);
    try {
        auto storage = std::make_unique<std::int64_t[]>(static_cast<std::size_t>(count) + 1);
        storage[0] = count;
        auto *address = storage.get();
        context->managedArrays.emplace(address, ManagedArray{std::move(storage)});
        ++context->allocationsSinceCollection;
        return address;
    } catch (const std::exception &) {
        return nullptr;
    }
}

ObjectPayload *stalium_runtime_v1_gc_object(Context *context, std::int64_t size,
                                            const std::int64_t *offsets,
                                            std::int64_t count) noexcept {
    constexpr auto pointerSize = static_cast<std::int64_t>(sizeof(const void *));
    if (context == nullptr || size < 0 || count < 0 || count > size / pointerSize ||
        (count != 0 && offsets == nullptr) ||
        static_cast<std::uint64_t>(size) > std::numeric_limits<std::size_t>::max()) {
        return nullptr;
    }
    const std::span referenceOffsets(offsets, static_cast<std::size_t>(count));
    std::int64_t next = 0;
    for (const auto offset : referenceOffsets) {
        if (offset < next || offset > size - pointerSize) {
            return nullptr;
        }
        next = offset + pointerSize;
    }
    allocation_safepoint(*context);
    try {
        auto storage = std::make_unique<std::byte[]>(
            static_cast<std::size_t>(std::max<std::int64_t>(size, 1)));
        const void *nullReference = nullptr;
        for (const auto offset : referenceOffsets) {
            std::memcpy(storage.get() + offset, &nullReference, sizeof(nullReference));
        }
        auto *address = storage.get();
        context->managedObjects.emplace(address,
                                        ManagedObject{std::move(storage), referenceOffsets});
        ++context->allocationsSinceCollection;
        return static_cast<ObjectPayload *>(static_cast<void *>(address));
    } catch (const std::exception &) {
        return nullptr;
    }
}

IntTask *stalium_runtime_v1_task_create(Context *context, IntTaskBody body,
                                        std::int64_t count) noexcept {
    if (context == nullptr || body == nullptr || count < 0 ||
        static_cast<std::uint64_t>(count) >
            std::numeric_limits<std::size_t>::max() / sizeof(std::int64_t)) {
        return nullptr;
    }
    try {
        auto task = std::make_unique<IntTask>(
            IntTask{.owner = context,
                    .body = body,
                    .arguments = std::vector<std::int64_t>(static_cast<std::size_t>(count))});
        auto *handle = task.get();
        context->tasks.push_back(std::move(task));
        return handle;
    } catch (const std::exception &) {
        return nullptr;
    }
}

IntTask *stalium_runtime_v1_task_create_resumable(Context *context, IntTaskResume resume,
                                                  std::int64_t argumentCount,
                                                  std::int64_t frameSize,
                                                  std::int64_t rootCount) noexcept {
    const auto can_allocate = [](std::int64_t count, std::size_t elementSize) {
        return count >= 0 && static_cast<std::uint64_t>(count) <=
                                 std::numeric_limits<std::size_t>::max() / elementSize;
    };
    if (context == nullptr || resume == nullptr ||
        !can_allocate(argumentCount, sizeof(std::int64_t)) ||
        !can_allocate(frameSize, sizeof(std::byte)) ||
        !can_allocate(rootCount, sizeof(const void *))) {
        return nullptr;
    }
    try {
        auto task = std::make_unique<IntTask>(
            IntTask{.owner = context,
                    .resume = resume,
                    .arguments = std::vector<std::int64_t>(static_cast<std::size_t>(argumentCount)),
                    .frame = std::make_unique<std::byte[]>(static_cast<std::size_t>(frameSize)),
                    .roots = std::vector<const void *>(static_cast<std::size_t>(rootCount))});
        auto *handle = task.get();
        context->tasks.push_back(std::move(task));
        return handle;
    } catch (const std::exception &) {
        return nullptr;
    }
}

IntTask *stalium_runtime_v1_task_create_typed(Context *context, TaskStep step,
                                              std::int64_t frameSize, std::int64_t rootCount,
                                              std::int64_t resultSize,
                                              std::int64_t resultRoots) noexcept {
    if (!context || !step || frameSize <= 0 || resultSize <= 0 || rootCount < 0 ||
        resultRoots < 0 || resultRoots > rootCount ||
        static_cast<std::uint64_t>(rootCount) >
            std::numeric_limits<std::size_t>::max() / sizeof(const void *) ||
        static_cast<std::uint64_t>(frameSize) > std::numeric_limits<std::size_t>::max() ||
        static_cast<std::uint64_t>(resultSize) > std::numeric_limits<std::size_t>::max()) {
        return nullptr;
    }
    try {
        auto task = std::make_unique<IntTask>(
            IntTask{.owner = context,
                    .step = step,
                    .result = std::make_unique<std::byte[]>(static_cast<std::size_t>(resultSize)),
                    .resultRoots = static_cast<std::size_t>(resultRoots),
                    .frame = std::make_unique<std::byte[]>(static_cast<std::size_t>(frameSize)),
                    .roots = std::vector<const void *>(static_cast<std::size_t>(rootCount))});
        auto *handle = task.get();
        context->tasks.push_back(std::move(task));
        return handle;
    } catch (const std::exception &) {
        return nullptr;
    }
}

void *stalium_runtime_v1_task_frame(IntTask *task) noexcept {
    return task && task->step && task->state == IntTask::State::Pending ? task->frame.get()
                                                                        : nullptr;
}

const void **stalium_runtime_v1_task_roots(IntTask *task) noexcept {
    return task && task->step && task->state == IntTask::State::Pending ? task->roots.data()
                                                                        : nullptr;
}

std::int32_t stalium_runtime_v1_task_argument(IntTask *task, std::int64_t index,
                                              std::int64_t value) noexcept {
    if (task == nullptr || task->step || task->state != IntTask::State::Pending || index < 0 ||
        static_cast<std::uint64_t>(index) >= task->arguments.size()) {
        return 0;
    }
    task->arguments[static_cast<std::size_t>(index)] = value;
    return 1;
}

const void *stalium_runtime_v1_task_typed_result(Context *context, const IntTask *task) noexcept {
    return context != nullptr && task != nullptr && task->owner == context &&
                   task->state == IntTask::State::Complete
               ? (task->step ? static_cast<const void *>(task->result.get()) : &task->value)
               : nullptr;
}

const void *stalium_runtime_v1_task_await_typed(Context *context, IntTask *task) noexcept {
    if (context == nullptr || task == nullptr || task->owner != context) {
        return nullptr;
    }
    if (task->state != IntTask::State::Pending) {
        return stalium_runtime_v1_task_typed_result(context, task);
    }
    const auto finish = [](IntTask &finished, IntTask::State state) {
        finished.state = state;
        finished.frame.reset();
        if (state == IntTask::State::Complete && finished.resultRoots != 0) {
            std::fill_n(finished.roots.begin(), finished.roots.size() - finished.resultRoots,
                        nullptr);
        } else {
            std::vector<const void *>{}.swap(finished.roots);
        }
        return std::exchange(finished.parent, nullptr);
    };
    auto *current = task;
    while (current != nullptr) {
        current->state = IntTask::State::Executing;
        IntTask *dependency = nullptr;
        if (current->step) {
            dependency = current->step(context, current->frame.get(), current->roots.data(),
                                       current->result.get());
        } else if (current->resume) {
            dependency = current->resume(context, current->arguments.data(), current->frame.get(),
                                         current->roots.data(), &current->value);
        } else {
            current->value = current->body(context, current->arguments.data());
        }
        if (dependency == nullptr) {
            current = finish(*current, IntTask::State::Complete);
            continue;
        }
        if (dependency->owner == context && dependency->state == IntTask::State::Complete) {
            continue;
        }
        if (dependency->owner == context && dependency->state == IntTask::State::Pending) {
            current->state = IntTask::State::Waiting;
            dependency->parent = current;
            current = dependency;
            continue;
        }
        while (current != nullptr) {
            current = finish(*current, IntTask::State::Failed);
        }
        return nullptr;
    }
    return stalium_runtime_v1_task_typed_result(context, task);
}

const std::int64_t *stalium_runtime_v1_task_result(Context *context, const IntTask *task) noexcept {
    return task && !task->step ? static_cast<const std::int64_t *>(
                                     stalium_runtime_v1_task_typed_result(context, task))
                               : nullptr;
}

const std::int64_t *stalium_runtime_v1_task_await(Context *context, IntTask *task) noexcept {
    return task && !task->step ? static_cast<const std::int64_t *>(
                                     stalium_runtime_v1_task_await_typed(context, task))
                               : nullptr;
}

StringIntMap *stalium_runtime_v1_map_create(Context *context) noexcept {
    return context ? create_collection(context->maps) : nullptr;
}

StringSet *stalium_runtime_v1_set_create(Context *context) noexcept {
    return context ? create_collection(context->sets) : nullptr;
}

std::int32_t stalium_runtime_v1_map_put(StringIntMap *map, const void *key,
                                        std::int64_t value) noexcept {
    if (map == nullptr || key == nullptr) {
        return 0;
    }
    try {
        map->entries.insert_or_assign(string_view(key), value);
        return 1;
    } catch (const std::exception &) {
        return 0;
    }
}

const std::int64_t *stalium_runtime_v1_map_get(const StringIntMap *map, const void *key) noexcept {
    if (map == nullptr || key == nullptr) {
        return nullptr;
    }
    const auto entry = map->entries.find(string_view(key));
    return entry == map->entries.end() ? nullptr : &entry->second;
}

std::int64_t stalium_runtime_v1_map_length(const StringIntMap *map) noexcept {
    return static_cast<std::int64_t>(map->entries.size());
}

std::int32_t stalium_runtime_v1_set_add(StringSet *set, const void *key) noexcept {
    if (set == nullptr || key == nullptr) {
        return 0;
    }
    try {
        set->entries.insert(string_view(key));
        return 1;
    } catch (const std::exception &) {
        return 0;
    }
}

std::int32_t stalium_runtime_v1_set_contains(const StringSet *set, const void *key) noexcept {
    return set != nullptr && key != nullptr && set->entries.contains(string_view(key)) ? 1 : 0;
}

std::int64_t stalium_runtime_v1_set_length(const StringSet *set) noexcept {
    return static_cast<std::int64_t>(set->entries.size());
}

} // namespace stalium::runtime
