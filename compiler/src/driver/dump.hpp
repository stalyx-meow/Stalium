#pragma once

#include "stalium/mir/mir.hpp"

#include <iosfwd>

namespace stalium::driver {

void dump_hir(std::ostream &out, const hir::Module &module);
void dump_mir(std::ostream &out, const mir::Module &module);

} // namespace stalium::driver
