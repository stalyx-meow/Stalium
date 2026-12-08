#pragma once

#include "stalium/diagnostics/source_file.hpp"
#include "stalium/syntax/quoted_value.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace stalium::ast {

using diagnostics::SourceSpan;

struct Name {
    std::string text;
    SourceSpan span;
};

using ExprId = std::size_t;

enum class TypeForm { Named, Nullable, Function };

struct TypeSyntax {
    TypeForm form;
    Name name;
    SourceSpan span;
    // Named type arguments, one nullable payload, or function parameters followed by result.
    std::vector<TypeSyntax> parts;
    bool asynchronous{};
};

struct LambdaParameter {
    Name name;
    TypeSyntax type;
    SourceSpan span;
};

enum class ExprKind {
    Integer,
    Float,
    String,
    Character,
    Boolean,
    Null,
    Name,
    Unary,
    Binary,
    Conditional,
    Call,
    Invoke,
    Array,
    Map,
    Set,
    Index,
    Member,
    SafeMember,
    Propagate,
    Conversion,
    TypeTest,
    Lambda
};

struct Expr {
    ExprKind kind;
    SourceSpan span;
    Name token;
    std::vector<ExprId> operands;
    syntax::QuotedValue quoted;
    std::optional<TypeSyntax> conversionType;
    std::vector<LambdaParameter> lambdaParameters;
};

enum class StmtKind {
    Bind,
    Assign,
    Return,
    Expression,
    If,
    While,
    For,
    Match,
    Loop,
    Break,
    Continue,
    Block,
    Defer,
    Unsafe,
    Try,
    Throw
};

struct MatchArm;
struct CatchClause;

struct Stmt {
    StmtKind kind;
    SourceSpan span;
    Name name;
    std::optional<TypeSyntax> type;
    std::optional<ExprId> value;
    std::optional<ExprId> target;
    bool constant{};
    std::vector<Stmt> body;
    std::vector<Stmt> alternative;
    std::vector<MatchArm> arms;
    std::vector<CatchClause> catches;
    std::optional<SourceSpan> finallySpan;
    std::optional<Name> assignmentOperator;
};

struct MatchArm {
    ExprId pattern;
    SourceSpan span;
    std::optional<ExprId> guard;
    std::vector<Stmt> body;
};

struct CatchClause {
    SourceSpan span;
    std::optional<Name> name;
    std::optional<TypeSyntax> type;
    std::vector<Stmt> body;
};

struct Attribute {
    Name name;
    std::vector<ExprId> arguments;
    SourceSpan span;
};

struct Modifiers {
    std::vector<Name> keywords;
    std::vector<Attribute> attributes;
};

enum class Variance { Invariant, Covariant, Contravariant };

struct GenericParameter {
    Name name;
    std::vector<TypeSyntax> bounds;
    Variance variance{Variance::Invariant};
    std::optional<SourceSpan> varianceSpan;
    SourceSpan span;
};

struct Parameter {
    Name name;
    TypeSyntax type;
    std::optional<ExprId> defaultValue;
    SourceSpan span;
};

struct Function {
    Name name;
    SourceSpan span;
    std::vector<Parameter> params;
    std::optional<TypeSyntax> result;
    std::vector<Stmt> body;
    std::vector<GenericParameter> generics;
    Modifiers modifiers;
    std::optional<Name> foreignAbi;
    bool hasBody{};
};

struct TypeAlias {
    Name name;
    TypeSyntax target;
    SourceSpan span;
    bool distinct{};
    Modifiers modifiers;
};

struct ModuleName {
    std::vector<Name> path;
    SourceSpan span;
};

struct ImportMember {
    Name name;
    std::optional<Name> alias;
    SourceSpan span;
};

struct Import {
    std::vector<Name> path;
    std::optional<Name> alias;
    std::vector<ImportMember> members;
    SourceSpan span;
};

struct Field {
    Name name;
    std::optional<TypeSyntax> type;
    std::optional<ExprId> initializer;
    SourceSpan span;
    Modifiers modifiers;
    bool constant{};
};

struct EnumCase {
    Name name;
    std::vector<TypeSyntax> payload;
    std::optional<ExprId> tag;
    SourceSpan span;
};

enum class NominalKind { Class, Interface, Enum };

struct AssociatedType {
    Name name;
    SourceSpan span;
    Modifiers modifiers;
    std::vector<TypeSyntax> bounds;
};

struct Nominal {
    NominalKind kind;
    Name name;
    SourceSpan span;
    Modifiers modifiers;
    std::vector<GenericParameter> generics;
    std::vector<TypeSyntax> bases;
    std::vector<Field> fields;
    std::vector<Function> methods;
    std::vector<Function> constructors;
    std::vector<EnumCase> cases;
    std::vector<TypeAlias> aliases;
    std::vector<AssociatedType> associatedTypes;
};

struct Module {
    std::vector<TypeAlias> aliases;
    std::vector<Expr> expressions;
    std::vector<Function> functions;
    std::optional<ModuleName> moduleName;
    std::vector<Import> imports;
    std::vector<Nominal> nominals;
    std::vector<Field> globals;
};

} // namespace stalium::ast
