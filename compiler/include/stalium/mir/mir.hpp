#pragma once

#include "stalium/hir/hir.hpp"

#include <map>
#include <optional>
#include <vector>

namespace stalium::mir {

using hir::Id;

enum class Operation { Store, Evaluate };
struct Instruction {
    Operation operation;
    Id expression;
    Id local;
    ast::SourceSpan span;
};

enum class Flow { Return, Jump, Branch, Unreachable };
struct Terminator {
    Flow flow;
    std::optional<Id> value;
    Id next{};
    Id alternative{};
    ast::SourceSpan span;
};

struct Block {
    std::vector<Instruction> instructions;
    std::optional<Terminator> terminator;
};

struct Function {
    hir::Function signature;
    std::vector<Block> blocks;
};

struct Module {
    std::vector<hir::Expr> expressions;
    std::vector<Function> functions;
    std::vector<hir::NominalType> nominalTypes;
    hir::TypeTable types;
};

// A top-level managed reference has an empty path. An aggregate root is a
// typed managed pointer reached by the listed LLVM aggregate field indices.
using RootPath = std::vector<Id>;
using RootPaths = std::vector<RootPath>;

struct ManagedRoots {
    std::map<Id, RootPaths> locals;
    std::map<Id, RootPaths> expressions;
};

// Called on verified MIR. The resulting slots contain only managed references.
[[nodiscard]] RootPaths managed_paths(const Module &module, hir::Type type);
[[nodiscard]] ManagedRoots managed_roots(const Module &module, const Function &function);

[[nodiscard]] Module lower(hir::Module module);
[[nodiscard]] bool verify(const Module &module);

} // namespace stalium::mir
