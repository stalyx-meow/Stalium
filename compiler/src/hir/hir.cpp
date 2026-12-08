#include "stalium/hir/hir.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace stalium::hir {
namespace {

constexpr std::uint32_t nominalBase = 1024;
constexpr std::uint32_t structuralBase = std::uint32_t{1} << 31;

constexpr std::array concurrencySignatures{
    ConcurrencySignature{"withTaskGroup", Type::Int, 1, {}, 0, Type::TaskGroup},
    ConcurrencySignature{
        "spawnTask", Type::ScopedTask, 3, {Type::TaskGroup, Type::Error, Type::Int}, 1},
    ConcurrencySignature{"joinTask", Type::IntOption, 2, {Type::TaskGroup, Type::ScopedTask}},
    ConcurrencySignature{"cancelTasks", Type::Bool, 1, {Type::TaskGroup}},
    ConcurrencySignature{"isCancelled", Type::Bool, 0},
    ConcurrencySignature{"startThread", Type::NativeThread, 2, {Type::Error, Type::Int}, 0},
    ConcurrencySignature{"joinThread", Type::IntOption, 1, {Type::NativeThread}},
    ConcurrencySignature{"asyncReadByte", Type::IntTask, 2, {Type::String, Type::Int}},
    ConcurrencySignature{"asyncSleep", Type::IntTask, 1, {Type::Int}},
    ConcurrencySignature{"blockOn", Type::Int, 1, {Type::IntTask}},
};

} // namespace

const ConcurrencySignature *concurrency_signature(Id operation) {
    return operation < concurrencySignatures.size() ? &concurrencySignatures[operation] : nullptr;
}

std::optional<ConcurrencyOp> concurrency_operation(std::string_view name) {
    const auto item = std::ranges::find(concurrencySignatures, name, &ConcurrencySignature::name);
    return item == concurrencySignatures.end()
               ? std::nullopt
               : std::optional(static_cast<ConcurrencyOp>(item - concurrencySignatures.begin()));
}

std::optional<Type> native_specialization(const TypeShape &shape) {
    const auto &args = shape.arguments;
    switch (shape.kind) {
    case StructuralKind::Array:
        if (args[0] == Type::Int) {
            return Type::IntArray;
        }
        break;
    case StructuralKind::Map:
        if (args[0] == Type::String && args[1] == Type::Int) {
            return Type::StringIntMap;
        }
        break;
    case StructuralKind::Set:
        if (args[0] == Type::String) {
            return Type::StringSet;
        }
        break;
    case StructuralKind::Option:
        if (args[0] == Type::Int) {
            return Type::IntOption;
        }
        break;
    case StructuralKind::Result:
        if (args[0] == Type::Int && args[1] == Type::String) {
            return Type::IntStringResult;
        }
        break;
    case StructuralKind::Task:
        if (args[0] == Type::Int) {
            return Type::IntTask;
        }
        break;
    case StructuralKind::Nullable:
        return nullable_type(args[0]);
    case StructuralKind::Function:
    case StructuralKind::TypeParameter:
    case StructuralKind::NominalInstance:
        break;
    }
    return std::nullopt;
}

Type nominal_type(Id id) {
    if (id >= structuralBase - nominalBase) {
        throw std::length_error("too many nominal types");
    }
    // The fixed underlying type reserves this range for dynamically assigned nominal IDs.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return Type{nominalBase + static_cast<std::uint32_t>(id)};
}

std::optional<Id> nominal_id(Type type) {
    const auto representation = static_cast<std::uint32_t>(type);
    if (representation >= nominalBase && representation < structuralBase) {
        return representation - nominalBase;
    }
    return std::nullopt;
}

Type TypeTable::intern(TypeShape shape, std::string name) {
    if (const auto current = ids_.find(shape); current != ids_.end()) {
        return current->second;
    }
    if (types_.size() > std::numeric_limits<std::uint32_t>::max() - structuralBase) {
        throw std::length_error("too many structural types");
    }
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    const auto type = Type{structuralBase + static_cast<std::uint32_t>(types_.size())};
    ids_.emplace(shape, type);
    types_.push_back({std::move(shape), std::move(name)});
    return type;
}

const StructuralType *TypeTable::find(Type type) const {
    const auto representation = static_cast<std::uint32_t>(type);
    if (representation < structuralBase || representation - structuralBase >= types_.size()) {
        return nullptr;
    }
    return &types_[representation - structuralBase];
}

std::span<const EnumCase> TypeTable::enum_instance_cases(Type type) const {
    if (const auto found = enumInstances_.find(type); found != enumInstances_.end()) {
        return found->second;
    }
    return {};
}

void TypeTable::set_enum_instance_cases(Type type, std::vector<EnumCase> cases) {
    enumInstances_.insert_or_assign(type, std::move(cases));
}

bool is_native_class(Type type, std::span<const NominalType> nominalTypes) {
    const auto id = nominal_id(type);
    return id && *id < nominalTypes.size() && nominalTypes[*id].kind == ast::NominalKind::Class &&
           nominalTypes[*id].genericParameters.empty() &&
           nominalTypes[*id].nativeFields.has_value();
}

bool is_native_interface(Type type, std::span<const NominalType> nominalTypes) {
    const auto id = nominal_id(type);
    return id && *id < nominalTypes.size() &&
           nominalTypes[*id].kind == ast::NominalKind::Interface &&
           nominalTypes[*id].genericParameters.empty();
}

static bool reference_upcast(Type actual, Type expected, std::span<const NominalType> nominalTypes,
                             unsigned depth) {
    if (depth >= 64) {
        return false;
    }
    const auto target = nominal_id(expected);
    std::vector<Type> pending{actual};
    std::set<Type> visited;
    while (!pending.empty()) {
        const auto type = pending.back();
        pending.pop_back();
        if (type == expected) {
            return true;
        }
        if (!visited.insert(type).second) {
            continue;
        }
        if (const auto id = nominal_id(type); id && *id < nominalTypes.size()) {
            const auto &nominal = nominalTypes[*id];
            if (target && *target < nominalTypes.size() && nominal.genericDeclaration &&
                nominal.genericDeclaration == nominalTypes[*target].genericDeclaration) {
                const auto &want = nominalTypes[*target].instanceArguments;
                const auto &have = nominal.instanceArguments;
                bool valid = true;
                for (Id index = 0; index < have.size() && valid; ++index) {
                    valid = have[index] == want[index] ||
                            (nominal.variance[index] == ast::Variance::Covariant &&
                             reference_upcast(have[index], want[index], nominalTypes, depth + 1)) ||
                            (nominal.variance[index] == ast::Variance::Contravariant &&
                             reference_upcast(want[index], have[index], nominalTypes, depth + 1));
                }
                if (valid) {
                    return true;
                }
            }
            const auto &bases = nominal.referenceBases;
            pending.insert(pending.end(), bases.begin(), bases.end());
        }
    }
    return false;
}

bool is_reference_upcast(Type actual, Type expected, std::span<const NominalType> nominalTypes) {
    return reference_upcast(actual, expected, nominalTypes, 0);
}

std::optional<Type> native_nullable_payload(Type type, const TypeTable &types,
                                            std::span<const NominalType> nominals) {
    if (const auto payload = nullable_payload(type)) {
        return payload;
    }
    if (const auto *structural = types.find(type);
        structural && structural->shape.kind == StructuralKind::Nullable &&
        structural->shape.arguments.size() == 1) {
        const auto payload = structural->shape.arguments.front();
        const auto *shape = types.find(payload);
        if (is_native_class(payload, nominals) || is_native_interface(payload, nominals) ||
            is_collection(payload, types) ||
            (shape && shape->shape.kind == StructuralKind::Function)) {
            return payload;
        }
    }
    return std::nullopt;
}

bool is_managed_reference(Type type, const TypeTable &types,
                          std::span<const NominalType> nominals) {
    type = storage_type(type, nominals);
    const auto payload = native_nullable_payload(type, types, nominals).value_or(type);
    return is_collection(payload, types) || is_native_class(payload, nominals) ||
           is_native_interface(payload, nominals);
}

bool is_native_class_field(Type type, const TypeTable &types,
                           std::span<const NominalType> nominals) {
    type = storage_type(type, nominals);
    const auto *shape = types.find(native_nullable_payload(type, types, nominals).value_or(type));
    return integer_width(type) != 0 || type == Type::Float32 || type == Type::Float64 ||
           type == Type::Bool || type == Type::Char || type == Type::String ||
           type == Type::NullableString || is_managed_reference(type, types, nominals) ||
           (shape && shape->shape.kind == StructuralKind::Function) ||
           is_native_algebraic(type, types, nominals);
}

Type storage_type(Type type, std::span<const NominalType> nominalTypes) {
    for (Id visited = 0;; ++visited) {
        const auto nominal = nominal_id(type);
        if (!nominal) {
            return type;
        }
        if (*nominal >= nominalTypes.size() || visited >= nominalTypes.size()) {
            return Type::Error;
        }
        const auto &declaration = nominalTypes[*nominal];
        if (declaration.underlying) {
            type = *declaration.underlying;
            continue;
        }
        return declaration.kind == ast::NominalKind::Enum &&
                       std::ranges::none_of(declaration.cases,
                                            [](const auto &item) { return !item.payload.empty(); })
                   ? Type::Int
                   : type;
    }
}

std::span<const EnumCase> enum_cases(Type type, const TypeTable &types,
                                     std::span<const NominalType> nominalTypes) {
    if (const auto id = nominal_id(type); id && *id < nominalTypes.size()) {
        const auto &nominal = nominalTypes[*id];
        if (!nominal.underlying && nominal.kind == ast::NominalKind::Enum &&
            nominal.genericParameters.empty()) {
            return nominal.cases;
        }
    }
    return types.enum_instance_cases(type);
}

namespace {

std::optional<Type> argument(Type type, const TypeTable &types, StructuralKind kind, Id index) {
    if (const auto *entry = types.find(type);
        entry && entry->shape.kind == kind && index < entry->shape.arguments.size()) {
        return entry->shape.arguments[index];
    }
    return std::nullopt;
}

bool native_payload(Type type, const TypeTable &types, std::span<const NominalType> nominalTypes,
                    std::map<Type, bool> &layouts);

bool native_algebraic(Type type, const TypeTable &types, std::span<const NominalType> nominalTypes,
                      std::map<Type, bool> &layouts) {
    type = storage_type(type, nominalTypes);
    // A layout encountered again before its children complete has a by-value cycle.
    const auto [entry, inserted] = layouts.try_emplace(type, false);
    if (!inserted) {
        return entry->second;
    }
    const auto supported = [&](Type payload) {
        return native_payload(payload, types, nominalTypes, layouts);
    };
    bool native = false;
    if (const auto option = option_payload(type, types)) {
        native = supported(*option);
    } else if (const auto result = result_value(type, types)) {
        const auto error = result_error(type, types);
        native = error && supported(*result) && supported(*error);
    } else if (const auto cases = enum_cases(type, types, nominalTypes); !cases.empty()) {
        native = std::ranges::all_of(cases, [&](const EnumCase &item) {
            return std::ranges::all_of(item.payload, supported);
        });
    }
    entry->second = native;
    return native;
}

bool native_payload(Type type, const TypeTable &types, std::span<const NominalType> nominalTypes,
                    std::map<Type, bool> &layouts) {
    type = storage_type(type, nominalTypes);
    const auto *shape =
        types.find(native_nullable_payload(type, types, nominalTypes).value_or(type));
    // Strings point to immutable module storage and do not participate in collection.
    return integer_width(type) != 0 || type == Type::Bool || type == Type::Char ||
           type == Type::Float32 || type == Type::Float64 || type == Type::String ||
           type == Type::NullableString || is_managed_reference(type, types, nominalTypes) ||
           (shape && shape->shape.kind == StructuralKind::Function) ||
           native_algebraic(type, types, nominalTypes, layouts);
}

} // namespace

std::optional<Type> collection_argument(Type type, const TypeTable &types, StructuralKind kind,
                                        Id index) {
    if (kind == StructuralKind::Array && type == Type::IntArray && index == 0) {
        return Type::Int;
    }
    if (kind == StructuralKind::Map && type == Type::StringIntMap && index < 2) {
        return index == 0 ? Type::String : Type::Int;
    }
    if (kind == StructuralKind::Set && type == Type::StringSet && index == 0) {
        return Type::String;
    }
    return argument(type, types, kind, index);
}

bool is_collection(Type type, const TypeTable &types) {
    if (type == Type::IntArray || type == Type::StringIntMap || type == Type::StringSet) {
        return true;
    }
    const auto *entry = types.find(type);
    return entry &&
           (entry->shape.kind == StructuralKind::Array ||
            entry->shape.kind == StructuralKind::Map || entry->shape.kind == StructuralKind::Set);
}

bool is_native_collection_key(Type type, const TypeTable &types,
                              std::span<const NominalType> nominals) {
    std::map<Type, bool> visited;
    const auto visit = [&](const auto &self, Type key) -> bool {
        key = storage_type(key, nominals);
        if (integer_width(key) || key == Type::Bool || key == Type::Char || key == Type::Float32 ||
            key == Type::Float64 || key == Type::String || key == Type::NullableString) {
            return true;
        }
        const auto [entry, inserted] = visited.try_emplace(key, false);
        if (!inserted) {
            return entry->second;
        }
        const auto equatable = [&](Type payload) { return self(self, payload); };
        if (const auto option = option_payload(key, types)) {
            entry->second = equatable(*option);
        } else if (const auto result = result_value(key, types)) {
            entry->second = equatable(*result) && equatable(*result_error(key, types));
        } else if (const auto cases = enum_cases(key, types, nominals); !cases.empty()) {
            entry->second = std::ranges::all_of(cases, [&](const EnumCase &item) {
                return std::ranges::all_of(item.payload, equatable);
            });
        }
        return entry->second;
    };
    return visit(visit, type);
}

std::optional<Type> task_payload(Type type, const TypeTable &types) {
    if (type == Type::IntTask) {
        return Type::Int;
    }
    return argument(type, types, StructuralKind::Task, 0);
}

std::optional<Type> option_payload(Type type, const TypeTable &types) {
    if (type == Type::IntOption) {
        return Type::Int;
    }
    return argument(type, types, StructuralKind::Option, 0);
}

std::optional<Type> result_value(Type type, const TypeTable &types) {
    if (type == Type::IntStringResult) {
        return Type::Int;
    }
    return argument(type, types, StructuralKind::Result, 0);
}

std::optional<Type> result_error(Type type, const TypeTable &types) {
    if (type == Type::IntStringResult) {
        return Type::String;
    }
    return argument(type, types, StructuralKind::Result, 1);
}

bool is_native_algebraic(Type type, const TypeTable &types,
                         std::span<const NominalType> nominalTypes) {
    std::map<Type, bool> layouts;
    return native_algebraic(type, types, nominalTypes, layouts);
}

bool is_c_abi_scalar(Type type) {
    return type == Type::Int32 || type == Type::UInt32 || type == Type::Int ||
           type == Type::UInt64 || type == Type::Float32 || type == Type::Float64;
}

bool is_c_abi_symbol(std::string_view name) {
    const auto identifier_start = [](char value) {
        return value == '_' || (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
    };
    return !name.empty() && identifier_start(name.front()) &&
           std::ranges::all_of(name.substr(1),
                               [&](char value) {
                                   return identifier_start(value) || (value >= '0' && value <= '9');
                               }) &&
           !name.starts_with("st_") && !name.starts_with("stalium_runtime_") && name != "main" &&
           name != "printf" && name != "puts" && name != "memcmp";
}

std::optional<Type> parse_type(std::string_view name) {
    if (name == "Int" || name == "Int64") {
        return Type::Int;
    }
    for (const auto type :
         {Type::Int8, Type::Int16, Type::Int32, Type::UInt8, Type::UInt16, Type::UInt32,
          Type::UInt64, Type::TaskGroup, Type::ScopedTask, Type::NativeThread}) {
        if (name == type_name(type)) {
            return type;
        }
    }
    if (name == "Float32") {
        return Type::Float32;
    }
    if (name == "Float64") {
        return Type::Float64;
    }
    if (name == "Char") {
        return Type::Char;
    }
    if (name == "Bool") {
        return Type::Bool;
    }
    if (name == "String") {
        return Type::String;
    }
    if (name == "Unit") {
        return Type::Unit;
    }
    if (name == "Never") {
        return Type::Never;
    }
    return std::nullopt;
}

std::string_view type_name(Type type) {
    switch (type) {
    case Type::Int:
        return "Int";
    case Type::Int8:
        return "Int8";
    case Type::Int16:
        return "Int16";
    case Type::Int32:
        return "Int32";
    case Type::UInt8:
        return "UInt8";
    case Type::UInt16:
        return "UInt16";
    case Type::UInt32:
        return "UInt32";
    case Type::UInt64:
        return "UInt64";
    case Type::Float32:
        return "Float32";
    case Type::Float64:
        return "Float64";
    case Type::Char:
        return "Char";
    case Type::Bool:
        return "Bool";
    case Type::String:
        return "String";
    case Type::IntArray:
        return "Array<Int>";
    case Type::NullableString:
        return "String?";
    case Type::NullableIntArray:
        return "Array<Int>?";
    case Type::StringIntMap:
        return "Map<String, Int>";
    case Type::StringSet:
        return "Set<String>";
    case Type::NullableStringIntMap:
        return "Map<String, Int>?";
    case Type::NullableStringSet:
        return "Set<String>?";
    case Type::IntOption:
        return "Option<Int>";
    case Type::IntTask:
        return "Task<Int>";
    case Type::TaskGroup:
        return "TaskGroup";
    case Type::ScopedTask:
        return "ScopedTask";
    case Type::NativeThread:
        return "NativeThread";
    case Type::IntStringResult:
        return "Result<Int, String>";
    case Type::Unit:
        return "Unit";
    case Type::Never:
        return "Never";
    case Type::Error:
        return "<error>";
    }
    return "<error>";
}

unsigned integer_width(Type type) {
    switch (type) {
    case Type::Int8:
    case Type::UInt8:
        return 8;
    case Type::Int16:
    case Type::UInt16:
        return 16;
    case Type::Int32:
    case Type::UInt32:
        return 32;
    case Type::Int:
    case Type::UInt64:
        return 64;
    default:
        return 0;
    }
}

bool is_unsigned_integer(Type type) {
    return type == Type::UInt8 || type == Type::UInt16 || type == Type::UInt32 ||
           type == Type::UInt64;
}

std::optional<Type> nullable_type(Type payload) {
    switch (payload) {
    case Type::String:
        return Type::NullableString;
    case Type::IntArray:
        return Type::NullableIntArray;
    case Type::StringIntMap:
        return Type::NullableStringIntMap;
    case Type::StringSet:
        return Type::NullableStringSet;
    default:
        return std::nullopt;
    }
}

std::optional<Type> nullable_payload(Type type) {
    switch (type) {
    case Type::NullableString:
        return Type::String;
    case Type::NullableIntArray:
        return Type::IntArray;
    case Type::NullableStringIntMap:
        return Type::StringIntMap;
    case Type::NullableStringSet:
        return Type::StringSet;
    default:
        return std::nullopt;
    }
}

} // namespace stalium::hir
