#pragma once

#include "stalium/ast/ast.hpp"
#include "stalium/diagnostics/diagnostic.hpp"
#include "stalium/lexer/token.hpp"

#include <span>
#include <vector>

namespace stalium::parser {

struct Result {
    ast::Module module;
    std::vector<diagnostics::Diagnostic> diagnostics;
};

// Receives a complete token stream, including its terminal EOF.
[[nodiscard]] Result parse(const diagnostics::SourceFile &source,
                           std::span<const lexer::Token> tokens);

} // namespace stalium::parser
