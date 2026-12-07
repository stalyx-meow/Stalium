#include "stalium/lexer/token.hpp"

namespace stalium::lexer {

std::string_view token_kind_name(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::Identifier:
        return "Identifier";
    case TokenKind::IntegerLiteral:
        return "IntegerLiteral";
    case TokenKind::FloatLiteral:
        return "FloatLiteral";
    case TokenKind::StringLiteral:
        return "StringLiteral";
    case TokenKind::CharacterLiteral:
        return "CharacterLiteral";
    case TokenKind::DocComment:
        return "DocComment";
    case TokenKind::Keyword:
        return "Keyword";
    case TokenKind::Operator:
        return "Operator";
    case TokenKind::Punctuation:
        return "Punctuation";
    case TokenKind::EndOfFile:
        return "EndOfFile";
    case TokenKind::Invalid:
        return "Invalid";
    }
    return "Unknown";
}

} // namespace stalium::lexer
