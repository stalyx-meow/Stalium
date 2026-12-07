#pragma once

#include "stalium/diagnostics/diagnostic.hpp"
#include "stalium/lexer/token.hpp"

#include <vector>

namespace stalium::lexer {

struct LexResult {
    std::vector<Token> tokens;
    std::vector<diagnostics::Diagnostic> diagnostics;
};

class Lexer {
  public:
    // The source must outlive the lexer. Results own their lexemes and messages.
    explicit Lexer(const diagnostics::SourceFile &source) noexcept;
    [[nodiscard]] LexResult scan() const;
    [[nodiscard]] std::vector<Token> tokenize() const;

  private:
    const diagnostics::SourceFile &source_;
};

} // namespace stalium::lexer
