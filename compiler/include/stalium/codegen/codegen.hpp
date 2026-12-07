#pragma once

#include "stalium/mir/mir.hpp"

#include <functional>
#include <iosfwd>
#include <span>

namespace stalium::codegen {

using Sources = std::span<const std::reference_wrapper<const diagnostics::SourceFile>>;

void emit_llvm(std::ostream &out, const mir::Module &module, hir::Id entry, Sources sources = {});

} // namespace stalium::codegen
