#pragma once

#include "stalium/codegen/codegen.hpp"

#include <filesystem>
#include <optional>

namespace stalium::driver {

[[nodiscard]] int native_compile(const mir::Module &module, hir::Id entry,
                                 const std::optional<std::filesystem::path> &destination,
                                 codegen::Sources sources);

} // namespace stalium::driver
