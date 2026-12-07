#pragma once

#include "stalium/hir/specialize.hpp"

namespace stalium::hir {

std::optional<diagnostics::Diagnostic> lower_defers(Module &module);

} // namespace stalium::hir
