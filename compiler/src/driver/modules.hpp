#pragma once

#include "stalium/parser/parser.hpp"
#include "stalium/semantic/analyzer.hpp"

#include <filesystem>
#include <optional>

namespace stalium::driver {

struct LoadedModule {
    diagnostics::SourceFile source;
    ast::Module syntax;
    std::vector<semantic::ImportTarget> imports;
};

struct Program {
    std::vector<LoadedModule> modules;
    std::vector<diagnostics::Diagnostic> diagnostics;
};

[[nodiscard]] std::optional<diagnostics::SourceFile> read_source(const std::filesystem::path &path,
                                                                 std::string &error);

[[nodiscard]] Program load_program(const std::filesystem::path &entryPath,
                                   diagnostics::SourceFile entry, ast::Module syntax);

} // namespace stalium::driver
