#pragma once

#include "stalium/ast/ast.hpp"

#include <array>
#include <compare>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace stalium::hir {

enum class Type : std::uint32_t {
    Error,
    Unit,
    Never,
    Int,
    Int8,
    Int16,
    Int32,
    UInt8,
    UInt16,
    UInt32,
    UInt64,
    Float32,
    Float64,
    Bool,
    Char,
    String,
    IntArray,
    NullableString,
    NullableIntArray,
    StringIntMap,
    StringSet,
    NullableStringIntMap,
    NullableStringSet,
    IntOption,
    IntStringResult,
    IntTask,
    TaskGroup,
    ScopedTask,
    NativeThread
};
using Id = std::size_t;

enum class ConcurrencyOp {
    WithGroup,
    Spawn,
    Join,
    Cancel,
    IsCancelled,
    StartThread,
    JoinThread,
    ReadByte,
    Sleep,
    BlockOn
};

struct ConcurrencySignature {
    std::string_view name;
    Type result;
    Id arity;
    std::array<Type, 3> parameters{};
    std::optional<Id> callback;
    Type callbackArgument{Type::Int};
};

[[nodiscard]] const ConcurrencySignature *concurrency_signature(Id operation);
[[nodiscard]] std::optional<ConcurrencyOp> concurrency_operation(std::string_view name);

enum class StructuralKind {
    Array,
    Map,
    Set,
    Option,
    Result,
    Task,
    Nullable,
    Function,
    TypeParameter,
    NominalInstance
};

struct TypeShape {
    StructuralKind kind;
    std::vector<Type> arguments;
    bool asynchronous{};
    Id declaration{};

    auto operator<=>(const TypeShape &) const = default;
};

struct StructuralType {
    TypeShape shape;
    std::string name;
};

struct EnumCase {
    std::string name;
    std::int64_t tag;
    std::vector<Type> payload;
};

// Dynamic type identities are local to a compilation module. The existing native
// specializations keep their fixed identities until more layouts are lowered.
class TypeTable {
  public:
    [[nodiscard]] Type intern(TypeShape shape, std::string name);
    [[nodiscard]] const StructuralType *find(Type type) const;
    [[nodiscard]] std::span<const EnumCase> enum_instance_cases(Type type) const;
    void set_enum_instance_cases(Type type, std::vector<EnumCase> cases);

  private:
    std::map<TypeShape, Type> ids_;
    std::deque<StructuralType> types_;
    std::map<Type, std::vector<EnumCase>> enumInstances_;
};

enum class ExprKind {
    Integer,
    Float,
    String,
    Boolean,
    Character,
    Load,
    Unary,
    Binary,
    Conditional,
    TypeTest,
    Call,
    ForeignCall,
    Lambda,
    FunctionReference,
    ConvertFunction,
    IndirectCall,
    Concurrency,
    Await,
    ArrayLiteral,
    Null,
    Empty,
    UnwrapNullable,
    LiftNullable,
    Coalesce,
    SafeMember,
    Field,
    AssignField,
    UpcastReference,
    MethodCall,
    ConstructClass,
    InitializeClass,
    EnumCase,
    EnumTag,
    EnumPayload,
    ConvertDistinct,
    MakeSome,
    MakeNone,
    MakeOk,
    MakeErr,
    VariantTag,
    VariantValue,
    VariantError,
    PropagateResult,
    MapLiteral,
    SetLiteral,
    MapLookup,
    Contains,
    CollectionLength,
    Index,
    AssignIndex,
    ArrayLength,
    Print
};

struct DispatchTarget {
    Type receiver;
    Id function;
};

struct MethodImplementation {
    std::string name;
    Id function;
    std::vector<Type> parameters;
    std::vector<Type> methodParameters;
    std::vector<Type> ownerArguments;
    Type result;
    bool asynchronous{};
    std::vector<Id> interfaceSlots;
};

struct Expr {
    ExprKind kind;
    Type type;
    ast::SourceSpan span;
    std::vector<Id> operands;
    std::string text;
    std::int64_t integer{};
    Id target{};
    double floating{};
    Id source{};
    std::vector<Type> typeArguments;
    std::optional<Type> typeOperand;
    std::vector<DispatchTarget> dispatchTargets;
    std::vector<Type> dispatchParameters;
    std::optional<Id> interfaceSlot;
    bool dispatchDefault{};
};

struct MatchArm;

struct Stmt {
    ast::StmtKind kind;
    ast::SourceSpan span;
    std::optional<Id> value;
    std::optional<Id> assignmentTarget;
    Id local{};
    std::vector<Stmt> body;
    std::vector<Stmt> alternative;
    std::vector<MatchArm> arms;
    bool loopHasNoExit{};
};

struct MatchArm {
    ast::SourceSpan span;
    std::optional<Id> condition;
    std::optional<Id> guard;
    std::vector<Stmt> bindings;
    std::vector<Stmt> body;
};

struct Function {
    std::string name;
    Type result;
    ast::SourceSpan span;
    std::vector<Type> params;
    std::vector<Type> locals;
    std::vector<Stmt> body;
    Id source{};
    bool asynchronous{};
    std::vector<Type> genericParameters;
    std::optional<Id> requiredParameters;
    std::vector<Id> defaultArguments;
    bool foreignC{};
    bool defaultArgumentsOnly{};
    std::optional<Id> interfaceSlot;
};

struct NativeClassField {
    Type type;
    bool hasInitializer;
};

struct NominalType {
    std::string name;
    Id source;
    std::vector<EnumCase> cases;
    std::optional<Type> underlying;
    ast::NominalKind kind{ast::NominalKind::Enum};
    std::optional<std::vector<NativeClassField>> nativeFields;
    std::vector<Type> genericParameters;
    std::vector<Type> referenceBases;
    std::vector<MethodImplementation> implementations;
    std::optional<Id> genericDeclaration;
    std::vector<Type> instanceArguments;
    std::vector<ast::Variance> variance;
};

struct Module {
    std::vector<Expr> expressions;
    std::vector<Function> functions;
    std::vector<NominalType> nominalTypes;
    TypeTable types;
};

[[nodiscard]] std::optional<Type> native_specialization(const TypeShape &shape);
[[nodiscard]] Type nominal_type(Id id);
[[nodiscard]] std::optional<Id> nominal_id(Type type);
[[nodiscard]] Type storage_type(Type type, std::span<const NominalType> nominalTypes);
[[nodiscard]] bool is_native_class_field(Type type, const TypeTable &types,
                                         std::span<const NominalType> nominalTypes);
[[nodiscard]] bool is_native_class(Type type, std::span<const NominalType> nominalTypes);
[[nodiscard]] bool is_native_interface(Type type, std::span<const NominalType> nominalTypes);
[[nodiscard]] bool is_reference_upcast(Type actual, Type expected,
                                       std::span<const NominalType> nominalTypes);
[[nodiscard]] std::optional<Type> collection_argument(Type type, const TypeTable &types,
                                                      StructuralKind kind, Id index = 0);
[[nodiscard]] bool is_collection(Type type, const TypeTable &types);
[[nodiscard]] bool is_native_collection_key(Type type, const TypeTable &types,
                                            std::span<const NominalType> nominals);
[[nodiscard]] std::optional<Type> native_nullable_payload(Type type, const TypeTable &types,
                                                          std::span<const NominalType> nominals);
[[nodiscard]] bool is_managed_reference(Type type, const TypeTable &types,
                                        std::span<const NominalType> nominals);
[[nodiscard]] std::span<const EnumCase> enum_cases(Type type, const TypeTable &types,
                                                   std::span<const NominalType> nominalTypes);
[[nodiscard]] std::optional<Type> task_payload(Type type, const TypeTable &types);
[[nodiscard]] std::optional<Type> option_payload(Type type, const TypeTable &types);
[[nodiscard]] std::optional<Type> result_value(Type type, const TypeTable &types);
[[nodiscard]] std::optional<Type> result_error(Type type, const TypeTable &types);
[[nodiscard]] bool is_native_algebraic(Type type, const TypeTable &types,
                                       std::span<const NominalType> nominalTypes);

[[nodiscard]] std::optional<Type> parse_type(std::string_view name);
[[nodiscard]] bool is_c_abi_scalar(Type type);
[[nodiscard]] bool is_c_abi_symbol(std::string_view name);
[[nodiscard]] std::string_view type_name(Type type);
[[nodiscard]] unsigned integer_width(Type type);
[[nodiscard]] bool is_unsigned_integer(Type type);
[[nodiscard]] std::optional<Type> nullable_type(Type payload);
[[nodiscard]] std::optional<Type> nullable_payload(Type type);

} // namespace stalium::hir
