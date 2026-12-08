#include "concurrency_internal.hpp"

#include "stalium/runtime/runtime.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <exception>
#include <future>
#include <limits>
#include <memory>
#include <new>
#include <optional>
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

struct ManagedTable {
    struct Entry {
        std::unique_ptr<std::byte[]> key;
        std::unique_ptr<std::byte[]> value;
    };

    std::size_t keySize;
    std::size_t valueSize;
    CollectionEqual equal;
    std::vector<Entry> entries;
};

struct ManagedArray {
    std::unique_ptr<std::int64_t[]> storage;
    bool marked{};
    bool old{};
};

struct ManagedObject {
    std::unique_ptr<std::byte[]> storage;
    std::span<const std::int64_t> referenceOffsets;
    std::unique_ptr<ManagedTable> table;
    std::size_t elementCount{};
    std::size_t stride{};
    std::size_t storageSize{};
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
    // Engaged for compiler task frames, including results with no reference fields.
    std::optional<std::span<const std::int64_t>> resultOffsets;
};

struct RootFrame {
    std::span<const void *const> slots;
    std::span<const void *> writable;
};

struct Context {
    std::unique_ptr<ConcurrencyState, decltype(&destroy_concurrency)> concurrency{
        nullptr, destroy_concurrency};
    std::vector<std::unique_ptr<IntTask>> tasks;
    std::vector<RootFrame> roots;
    std::unordered_map<const void *, ManagedArray> managedArrays;
    std::unordered_map<const void *, ManagedObject> managedObjects;
    std::size_t allocationsSinceCollection{};
    std::size_t youngCollectionsSinceFull{};
    bool moving{};
    std::future<std::vector<const void *>> oldMark;
    std::future<void> oldSweep;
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

void remember_write(ManagedObject &object) noexcept {
    if (object.old && !object.referenceOffsets.empty()) {
        object.remembered = true;
    }
}

enum class CollectionScope { Young, Full };

template <typename Visitor> void visit_fields(ManagedObject &object, const Visitor &visit) {
    const auto fields = [&](std::byte *storage) {
        for (const auto offset : object.referenceOffsets) {
            visit(storage + offset);
        }
    };
    if (object.referenceOffsets.empty()) {
        return;
    }
    if (object.table) {
        for (const auto &entry : object.table->entries) {
            fields(entry.value.get());
        }
    } else if (object.stride != 0) {
        auto *elements = object.storage.get() + sizeof(std::int64_t);
        for (std::size_t index = 0; index < object.elementCount; ++index) {
            fields(elements + index * object.stride);
        }
    } else {
        fields(object.storage.get());
    }
}

template <typename Visitor> void visit_roots(const Context &context, const Visitor &visit) {
    for (const auto &frame : context.roots) {
        std::ranges::for_each(frame.slots, visit);
    }
    for (const auto &task : context.tasks) {
        if (task->step || task->state == IntTask::State::Executing ||
            task->state == IntTask::State::Waiting) {
            std::ranges::for_each(task->roots, visit);
        }
    }
}

const void *load_reference(const std::byte *field) noexcept {
    const void *reference{};
    std::memcpy(&reference, field, sizeof(reference));
    return reference;
}

void relocate_young(Context &context, CollectionScope scope) noexcept {
    if (!context.moving ||
        std::ranges::any_of(context.roots,
                            [](const RootFrame &frame) { return frame.writable.empty(); }) ||
        std::ranges::any_of(context.tasks, [](const std::unique_ptr<IntTask> &task) {
            return !task->resultOffsets && !task->roots.empty();
        })) {
        return;
    }
    std::unordered_map<const void *, const void *> forwarded;
    std::unordered_map<const void *, std::unique_ptr<std::int64_t[]>> arrays;
    std::unordered_map<const void *, std::unique_ptr<std::byte[]>> objects;
    std::unordered_map<const void *, std::unique_ptr<ManagedTable>> tables;
    try {
        for (const auto &[address, array] : context.managedArrays) {
            if (!array.marked || array.old) {
                continue;
            }
            const auto size = static_cast<std::size_t>(array.storage[0]) + 1;
            auto replacement = std::make_unique_for_overwrite<std::int64_t[]>(size);
            std::memcpy(replacement.get(), array.storage.get(), size * sizeof(std::int64_t));
            forwarded.emplace(address, replacement.get());
            arrays.emplace(address, std::move(replacement));
        }
        for (const auto &[address, object] : context.managedObjects) {
            if (!object.marked || object.old) {
                continue;
            }
            if (object.table) {
                auto replacement = std::make_unique<ManagedTable>(
                    object.table->keySize, object.table->valueSize, object.table->equal);
                forwarded.emplace(address, replacement.get());
                tables.emplace(address, std::move(replacement));
            } else {
                auto replacement = std::make_unique_for_overwrite<std::byte[]>(object.storageSize);
                std::memcpy(replacement.get(), object.storage.get(), object.storageSize);
                forwarded.emplace(address, replacement.get());
                objects.emplace(address, std::move(replacement));
            }
        }
    } catch (const std::exception &) {
        // Discovery and reservation finish before anybody's references change.
        return;
    }
    if (forwarded.empty()) {
        return;
    }
    for (auto &[address, replacement] : arrays) {
        auto node = context.managedArrays.extract(address);
        node.key() = replacement.get();
        node.mapped().storage.swap(replacement);
        context.managedArrays.insert(std::move(node));
    }
    for (auto &[address, replacement] : objects) {
        auto node = context.managedObjects.extract(address);
        node.key() = replacement.get();
        node.mapped().storage.swap(replacement);
        context.managedObjects.insert(std::move(node));
    }
    for (auto &[address, replacement] : tables) {
        auto node = context.managedObjects.extract(address);
        node.key() = replacement.get();
        replacement->entries = std::move(node.mapped().table->entries);
        node.mapped().table.swap(replacement);
        context.managedObjects.insert(std::move(node));
    }
    const auto relocate = [&](const void *reference) {
        const auto found = forwarded.find(reference);
        return found == forwarded.end() ? reference : found->second;
    };
    for (const auto &frame : context.roots) {
        for (auto &slot : frame.writable) {
            slot = relocate(slot);
        }
    }
    for (const auto &task : context.tasks) {
        for (auto &slot : task->roots) {
            slot = relocate(slot);
        }
        if (task->state == IntTask::State::Complete && task->resultOffsets) {
            const auto offsets = *task->resultOffsets;
            const auto first = task->roots.size() - offsets.size();
            for (std::size_t index = 0; index < offsets.size(); ++index) {
                std::memcpy(task->result.get() + offsets[index], &task->roots[first + index],
                            sizeof(const void *));
            }
        }
    }
    for (auto &[address, object] : context.managedObjects) {
        if (object.marked || (scope == CollectionScope::Young && object.remembered)) {
            visit_fields(object, [&](std::byte *field) {
                const auto reference = relocate(load_reference(field));
                std::memcpy(field, &reference, sizeof(reference));
            });
        }
    }
}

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
    const auto trace = [&](ManagedObject &object) {
        visit_fields(object, [&](const std::byte *field) { mark(load_reference(field)); });
    };
    visit_roots(context, mark);
    for (auto &entry : context.managedObjects) {
        auto &object = entry.second;
        if (!full && object.remembered) {
            trace(object);
        }
    }
    while (pending != nullptr) {
        auto &object = *pending;
        pending = std::exchange(object.nextPending, nullptr);
        trace(object);
    }
    relocate_young(context, scope);
    // Every surviving young allocation is promoted, so the remembered set is now empty.
    for (auto &[address, object] : context.managedObjects) {
        object.remembered = false;
    }
    context.allocationsSinceCollection = 0;
    context.youngCollectionsSinceFull = full ? 0 : context.youngCollectionsSinceFull + 1;
    return sweep(context.managedArrays, scope) + sweep(context.managedObjects, scope);
}

void start_old_mark(Context &context) {
    // A single mutator owns this heap. After this safepoint it can discover old
    // objects only by following references reachable in the snapshot. Fresh
    // allocations are outside the snapshot and cannot resurrect dead objects.
    std::unordered_map<const void *, std::vector<const void *>> graph;
    graph.reserve(context.managedArrays.size() + context.managedObjects.size());
    for (const auto &entry : context.managedArrays) {
        graph.try_emplace(entry.first);
    }
    for (auto &[address, object] : context.managedObjects) {
        auto &edges = graph[address];
        visit_fields(object, [&](const std::byte *field) {
            if (const auto reference = load_reference(field)) {
                edges.push_back(reference);
            }
        });
    }
    std::vector<const void *> roots;
    visit_roots(context, [&](const void *root) {
        if (root) {
            roots.push_back(root);
        }
    });
    context.oldMark = std::async(
        std::launch::async, [graph = std::move(graph), pending = std::move(roots)]() mutable {
            while (!pending.empty()) {
                auto node = graph.extract(pending.back());
                pending.pop_back();
                if (node) {
                    const auto &edges = node.mapped();
                    pending.insert(pending.end(), edges.begin(), edges.end());
                }
            }
            std::vector<const void *> dead;
            dead.reserve(graph.size());
            for (const auto &entry : graph) {
                dead.push_back(entry.first);
            }
            return dead;
        });
}

void finish_old_mark(Context &context) {
    if (!context.oldMark.valid() ||
        context.oldMark.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const auto dead = context.oldMark.get();
    std::vector<decltype(context.managedArrays)::node_type> arrays;
    std::vector<decltype(context.managedObjects)::node_type> objects;
    arrays.reserve(std::min(dead.size(), context.managedArrays.size()));
    objects.reserve(std::min(dead.size(), context.managedObjects.size()));
    for (const auto address : dead) {
        if (auto node = context.managedArrays.extract(address)) {
            arrays.push_back(std::move(node));
        } else if (auto object = context.managedObjects.extract(address)) {
            objects.push_back(std::move(object));
        }
    }
    if (!arrays.empty() || !objects.empty()) {
        context.oldSweep = std::async(std::launch::async, [arrays = std::move(arrays),
                                                           objects = std::move(objects)]() mutable {
            arrays.clear();
            objects.clear();
        });
    }
}

bool old_worker_available(Context &context) {
    if (!context.oldSweep.valid()) {
        return true;
    }
    if (context.oldSweep.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }
    context.oldSweep.get();
    return true;
}

void allocation_safepoint(Context &context) noexcept {
    constexpr std::size_t collectionInterval = 32;
    constexpr std::size_t youngCollectionsPerFull = 4;
    if (context.allocationsSinceCollection >= collectionInterval) {
        if (!context.moving) {
            const auto scope = context.youngCollectionsSinceFull == youngCollectionsPerFull
                                   ? CollectionScope::Full
                                   : CollectionScope::Young;
            (void)collect(context, scope);
            return;
        }
        try {
            finish_old_mark(context);
        } catch (const std::exception &) {
            // A later cycle can retry the old-generation work.
        }
        (void)collect(context, CollectionScope::Young);
        if (context.youngCollectionsSinceFull >= youngCollectionsPerFull &&
            !context.oldMark.valid()) {
            try {
                if (old_worker_available(context)) {
                    start_old_mark(context);
                    context.youngCollectionsSinceFull = 0;
                }
            } catch (const std::exception &) {
                // The young collection is already complete.
            }
        }
    }
}

bool valid_offsets(std::int64_t size, const std::int64_t *offsets, std::int64_t count) noexcept {
    constexpr auto pointerSize = static_cast<std::int64_t>(sizeof(const void *));
    if (size < 0 || count < 0 || count > size / pointerSize || (count != 0 && offsets == nullptr) ||
        static_cast<std::uint64_t>(size) > std::numeric_limits<std::size_t>::max()) {
        return false;
    }
    std::int64_t next = 0;
    for (const auto offset : std::span(offsets, static_cast<std::size_t>(count))) {
        if (offset < next || offset > size - pointerSize) {
            return false;
        }
        next = offset + pointerSize;
    }
    return true;
}

} // namespace

Context *stalium_runtime_v1_create() noexcept {
    return new (std::nothrow) Context;
}

Context *stalium_runtime_v1_create_moving() noexcept {
    auto *context = stalium_runtime_v1_create();
    if (context) {
        context->moving = true;
    }
    return context;
}

ConcurrencyState *get_concurrency(const Context *context) noexcept {
    return context ? context->concurrency.get() : nullptr;
}

void set_concurrency(Context *context, ConcurrencyState *state) noexcept {
    context->concurrency.reset(state);
}

bool context_uses_moving_gc(const Context *context) noexcept {
    return context->moving;
}

void stalium_runtime_v1_destroy(Context *context) noexcept {
    if (context) {
        context->concurrency.reset();
        delete context;
    }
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
        context->roots.push_back({{slots, static_cast<std::size_t>(count)}, {}});
        return 1;
    } catch (const std::exception &) {
        return 0;
    }
}

std::int32_t stalium_runtime_v1_gc_push_moving(Context *context, const void **slots,
                                               std::int64_t count) noexcept {
    if (!stalium_runtime_v1_gc_push(context, slots, count)) {
        return 0;
    }
    context->roots.back().writable = {slots, static_cast<std::size_t>(count)};
    return 1;
}

void stalium_runtime_v1_gc_pop(Context *context) noexcept {
    if (context != nullptr && !context->roots.empty()) {
        context->roots.pop_back();
    }
}

std::int64_t stalium_runtime_v1_gc_collect(Context *context) noexcept {
    if (!context) {
        return 0;
    }
    // Discard any snapshot before the full collection is free to recycle its addresses.
    context->oldMark = {};
    return collect(*context, CollectionScope::Full);
}

void stalium_runtime_v1_gc_write_barrier(Context *context, const ObjectPayload *object) noexcept {
    if (context && object) {
        if (const auto entry = context->managedObjects.find(object);
            entry != context->managedObjects.end()) {
            remember_write(entry->second);
        }
    }
}

void *stalium_runtime_v1_gc_array(Context *context, std::int64_t count, std::int64_t stride,
                                  const std::int64_t *offsets, std::int64_t offsetCount) noexcept {
    constexpr auto header = sizeof(count);
    constexpr auto maxPayload = std::numeric_limits<std::size_t>::max() - header;
    if (!context || count < 0 || stride <= 0 || !valid_offsets(stride, offsets, offsetCount) ||
        static_cast<std::uint64_t>(count) > maxPayload / static_cast<std::uint64_t>(stride)) {
        return nullptr;
    }
    const auto cells = static_cast<std::size_t>(count);
    const auto width = static_cast<std::size_t>(stride);
    allocation_safepoint(*context);
    try {
        auto storage = std::make_unique<std::byte[]>(header + cells * width);
        std::memcpy(storage.get(), &count, header);
        const void *nullReference = nullptr;
        for (const auto offset : std::span(offsets, static_cast<std::size_t>(offsetCount))) {
            for (std::size_t index = 0; index < cells; ++index) {
                std::memcpy(storage.get() + header + index * width + offset, &nullReference,
                            sizeof(nullReference));
            }
        }
        auto *address = storage.get();
        context->managedObjects.emplace(
            address,
            ManagedObject{.storage = std::move(storage),
                          .referenceOffsets = {offsets, static_cast<std::size_t>(offsetCount)},
                          .elementCount = cells,
                          .stride = width,
                          .storageSize = header + cells * width});
        ++context->allocationsSinceCollection;
        return address;
    } catch (const std::exception &) {
        return nullptr;
    }
}

ManagedTable *stalium_runtime_v1_gc_table(Context *context, std::int64_t keySize,
                                          std::int64_t valueSize, const std::int64_t *valueOffsets,
                                          std::int64_t offsetCount,
                                          CollectionEqual equal) noexcept {
    if (!context || !equal || keySize <= 0 ||
        static_cast<std::uint64_t>(keySize) > std::numeric_limits<std::size_t>::max() ||
        !valid_offsets(valueSize, valueOffsets, offsetCount)) {
        return nullptr;
    }
    allocation_safepoint(*context);
    try {
        auto table = std::make_unique<ManagedTable>(static_cast<std::size_t>(keySize),
                                                    static_cast<std::size_t>(valueSize), equal);
        auto *address = table.get();
        context->managedObjects.emplace(
            address,
            ManagedObject{.referenceOffsets = {valueOffsets, static_cast<std::size_t>(offsetCount)},
                          .table = std::move(table)});
        ++context->allocationsSinceCollection;
        return address;
    } catch (const std::exception &) {
        return nullptr;
    }
}

std::int32_t stalium_runtime_v1_table_put(Context *context, ManagedTable *table, const void *key,
                                          const void *value) noexcept {
    if (!context || !table || !key) {
        return 0;
    }
    const auto owner = context->managedObjects.find(table);
    if (owner == context->managedObjects.end() || owner->second.table.get() != table ||
        (table->valueSize != 0 && !value)) {
        return 0;
    }
    for (const auto &entry : table->entries) {
        if (table->equal(entry.key.get(), key)) {
            if (table->valueSize != 0) {
                std::memmove(entry.value.get(), value, table->valueSize);
                remember_write(owner->second);
            }
            return 1;
        }
    }
    try {
        ManagedTable::Entry entry{.key = std::make_unique<std::byte[]>(table->keySize)};
        std::memcpy(entry.key.get(), key, table->keySize);
        if (table->valueSize != 0) {
            entry.value = std::make_unique<std::byte[]>(table->valueSize);
            std::memcpy(entry.value.get(), value, table->valueSize);
        }
        table->entries.push_back(std::move(entry));
        remember_write(owner->second);
        return 1;
    } catch (const std::exception &) {
        return 0;
    }
}

const void *stalium_runtime_v1_table_find(const ManagedTable *table, const void *key) noexcept {
    if (!table || !key) {
        return nullptr;
    }
    for (const auto &entry : table->entries) {
        if (table->equal(entry.key.get(), key)) {
            return table->valueSize != 0 ? entry.value.get() : entry.key.get();
        }
    }
    return nullptr;
}

std::int64_t stalium_runtime_v1_table_length(const ManagedTable *table) noexcept {
    return table ? static_cast<std::int64_t>(table->entries.size()) : 0;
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
    if (context == nullptr || !valid_offsets(size, offsets, count)) {
        return nullptr;
    }
    const std::span referenceOffsets(offsets, static_cast<std::size_t>(count));
    allocation_safepoint(*context);
    try {
        const auto storageSize = static_cast<std::size_t>(std::max<std::int64_t>(size, 1));
        auto storage = std::make_unique<std::byte[]>(storageSize);
        const void *nullReference = nullptr;
        for (const auto offset : referenceOffsets) {
            std::memcpy(storage.get() + offset, &nullReference, sizeof(nullReference));
        }
        auto *address = storage.get();
        context->managedObjects.emplace(address, ManagedObject{.storage = std::move(storage),
                                                               .referenceOffsets = referenceOffsets,
                                                               .storageSize = storageSize});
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

IntTask *stalium_runtime_v1_task_create_relocatable(Context *context, TaskStep step,
                                                    std::int64_t frameSize, std::int64_t rootCount,
                                                    std::int64_t resultSize,
                                                    const std::int64_t *resultOffsets,
                                                    std::int64_t resultRoots) noexcept {
    if (!valid_offsets(resultSize, resultOffsets, resultRoots)) {
        return nullptr;
    }
    auto *task = stalium_runtime_v1_task_create_typed(context, step, frameSize, rootCount,
                                                      resultSize, resultRoots);
    if (task) {
        task->resultOffsets = std::span(resultOffsets, static_cast<std::size_t>(resultRoots));
    }
    return task;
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
