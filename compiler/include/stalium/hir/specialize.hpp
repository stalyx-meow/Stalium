#pragma once

#include "stalium/diagnostics/diagnostic.hpp"
#include "stalium/hir/hir.hpp"

namespace stalium::hir {

// Materialize the concrete function bodies needed for native code generation.
[[nodiscard]] std::optional<diagnostics::Diagnostic> specialize(Module &module);

} // namespace stalium::hir
