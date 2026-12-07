#pragma once

#include "stalium/diagnostics/diagnostic.hpp"
#include "stalium/hir/hir.hpp"

#include <functional>
#include <span>

namespace stalium::semantic {

struct ImportTarget {
    std::size_t unit;
    std::optional<ast::Name> member;
};

struct Unit {
    std::reference_wrapper<const ast::Module> syntax;
    // Same order as the parsed imports for this unit.
    std::span<const ImportTarget> imports;
};

struct Result {
    hir::Module module;
    std::vector<diagnostics::Diagnostic> diagnostics;
    // Typed operations requiring native lowering that has yet to be implemented.
    std::vector<diagnostics::Diagnostic> nativeDiagnostics;
};

[[nodiscard]] Result analyze(const ast::Module &module);
[[nodiscard]] Result analyze(std::span<const Unit> units);

} // namespace stalium::semantic
