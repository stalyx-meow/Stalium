#pragma once
#include "stalium/diagnostics/source_file.hpp"
#include "stalium/syntax/quoted_value.hpp"
#include <string>
#include <string_view>

namespace stalium::lexer {
enum class TokenKind {
    Identifier,
    IntegerLiteral,
    FloatLiteral,
    StringLiteral,
    CharacterLiteral,
    DocComment,
    Keyword,
    Operator,
    Punctuation,
    EndOfFile,
    Invalid
};
[[nodiscard]] std::string_view token_kind_name(TokenKind kind) noexcept;

struct Token {
    TokenKind kind{TokenKind::Invalid};
    std::string lexeme;
    diagnostics::SourceSpan span{};
    syntax::QuotedValue quoted;
};
} // namespace stalium::lexer
