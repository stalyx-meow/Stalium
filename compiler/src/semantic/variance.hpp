#pragma once

#include "stalium/ast/ast.hpp"
#include "stalium/diagnostics/diagnostic.hpp"

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace stalium::semantic {

using VarianceResolver = std::function<std::span<const ast::GenericParameter>(const ast::Name &)>;

// Checks positions in a declaration. Conversions between instantiated types
// additionally require resolved type identities and conformance.
void validate_variance(const ast::Nominal &nominal,
                       std::vector<diagnostics::Diagnostic> &diagnostics, std::size_t source = 0,
                       const VarianceResolver &resolve = {});

} // namespace stalium::semantic
