#include "stalium/lexer/lexer.hpp"

#include "utf8.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace stalium::lexer {
namespace {

using namespace std::string_view_literals;

constexpr std::array keywords{
    "fn"sv,       "async"sv,  "await"sv,   "class"sv,     "interface"sv, "enum"sv,   "use"sv,
    "distinct"sv, "public"sv, "private"sv, "protected"sv, "static"sv,    "const"sv,  "if"sv,
    "else"sv,     "for"sv,    "while"sv,   "loop"sv,      "match"sv,     "return"sv, "break"sv,
    "continue"sv, "try"sv,    "catch"sv,   "finally"sv,   "throw"sv,     "unsafe"sv, "extern"sv,
    "move"sv,     "defer"sv,  "this"sv,    "super"sv,     "is"sv,        "as"sv,     "module"sv,
    "import"sv,   "true"sv,   "false"sv,   "null"sv,      "None"sv,
};

// Multi-byte operators precede their shorter prefixes.
constexpr std::array compoundOperators{
    "..="sv, "?\?="sv, "?."sv, "**"sv, "<<"sv, ">>"sv, "<="sv, ">="sv, "=="sv, "!="sv, "&&"sv,
    "||"sv,  "??"sv,   ".."sv, "+="sv, "-="sv, "*="sv, "/="sv, "%="sv, "->"sv, "=>"sv,
};

constexpr bool is_digit(char character) {
    return character >= '0' && character <= '9';
}

constexpr bool starts_identifier(char character) {
    return character == '_' || (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z');
}

constexpr bool is_newline(char character) {
    return character == '\n' || character == '\r';
}

class Scanner {
  public:
    explicit Scanner(std::string_view input) : input_(input) {}

    LexResult scan() {
        while (cursor_ < input_.size()) {
            const auto start = cursor_;
            const auto character = input_[cursor_++];
            const auto remaining = input_.substr(start);
            if (" \t\r\n"sv.find(character) != std::string_view::npos) {
                continue;
            }
            if (remaining.starts_with("//")) {
                ++cursor_;
                while (cursor_ < input_.size() && !is_newline(input_[cursor_])) {
                    scan_comment_character();
                }
            } else if (remaining.starts_with("/*")) {
                scan_block_comment(start);
            } else if (starts_identifier(character)) {
                scan_identifier(start);
            } else if (is_digit(character)) {
                scan_number(start);
            } else if (character == '"' || character == '\'') {
                scan_quoted(start, character);
            } else {
                scan_symbol(start, remaining);
            }
        }

        emit(TokenKind::EndOfFile, cursor_);
        return std::move(result_);
    }

  private:
    void emit(TokenKind kind, std::size_t start, syntax::QuotedValue quoted = {}) {
        result_.tokens.push_back({kind,
                                  std::string(input_.substr(start, cursor_ - start)),
                                  {start, cursor_},
                                  std::move(quoted)});
    }

    void reject(std::size_t start, std::string message) {
        emit(TokenKind::Invalid, start);
        report(start, std::move(message));
    }

    void report(std::size_t start, std::string message) {
        result_.diagnostics.push_back(
            {diagnostics::Severity::Error, std::move(message), {start, cursor_}});
    }

    void scan_identifier(std::size_t start) {
        while (cursor_ < input_.size() &&
               (starts_identifier(input_[cursor_]) || is_digit(input_[cursor_]))) {
            ++cursor_;
        }
        const auto word = input_.substr(start, cursor_ - start);
        const auto kind = std::ranges::find(keywords, word) == keywords.end()
                              ? TokenKind::Identifier
                              : TokenKind::Keyword;
        emit(kind, start);
    }

    static bool digit_in_base(char character, int base) {
        if (is_digit(character)) {
            return character - '0' < base;
        }
        return base == 16 &&
               ((character >= 'a' && character <= 'f') || (character >= 'A' && character <= 'F'));
    }

    bool scan_digits(int base) {
        bool previousDigit = false;
        bool valid = true;
        while (cursor_ < input_.size()) {
            const auto character = input_[cursor_];
            if (digit_in_base(character, base)) {
                previousDigit = true;
            } else if (character == '_') {
                valid = valid && previousDigit;
                previousDigit = false;
            } else {
                break;
            }
            ++cursor_;
        }
        return valid && previousDigit;
    }

    void scan_number(std::size_t start) {
        cursor_ = start;
        const auto remaining = input_.substr(start);
        int base = 10;
        if (remaining.starts_with("0x")) {
            base = 16;
        } else if (remaining.starts_with("0b")) {
            base = 2;
        } else if (remaining.starts_with("0o")) {
            base = 8;
        }
        if (base != 10) {
            cursor_ += 2;
        }
        auto kind = TokenKind::IntegerLiteral;
        bool valid = scan_digits(base);
        if (base == 10 && cursor_ + 1 < input_.size() && input_[cursor_] == '.' &&
            is_digit(input_[cursor_ + 1])) {
            kind = TokenKind::FloatLiteral;
            ++cursor_;
            const auto validFraction = scan_digits(10);
            valid = valid && validFraction;
        }
        if (base == 10 && cursor_ < input_.size() &&
            (input_[cursor_] == 'e' || input_[cursor_] == 'E')) {
            kind = TokenKind::FloatLiteral;
            ++cursor_;
            if (cursor_ < input_.size() && (input_[cursor_] == '+' || input_[cursor_] == '-')) {
                ++cursor_;
            }
            const auto validExponent = scan_digits(10);
            valid = valid && validExponent;
        }
        while (cursor_ < input_.size() &&
               (is_digit(input_[cursor_]) || starts_identifier(input_[cursor_]))) {
            valid = false;
            ++cursor_;
        }
        if (valid) {
            emit(kind, start);
        } else {
            reject(start, kind == TokenKind::IntegerLiteral ? "malformed integer literal"
                                                            : "malformed floating-point literal");
        }
    }

    std::optional<char32_t> unicode_escape() {
        if (cursor_ == input_.size() || input_[cursor_] != '{') {
            return std::nullopt;
        }
        ++cursor_;
        const auto start = cursor_;
        char32_t value{};
        while (cursor_ < input_.size() && digit_in_base(input_[cursor_], 16)) {
            const auto digit = input_[cursor_++];
            if (cursor_ - start <= 6) {
                const auto nibble = is_digit(digit) ? digit - '0'
                                    : digit >= 'a'  ? digit - 'a' + 10
                                                    : digit - 'A' + 10;
                value = (value << 4U) | static_cast<char32_t>(nibble);
            }
        }
        const auto digits = cursor_ - start;
        if (cursor_ == input_.size() || input_[cursor_] != '}') {
            return std::nullopt;
        }
        ++cursor_;
        return digits != 0 && digits <= 6 && utf8::is_scalar(value) ? std::optional(value)
                                                                    : std::nullopt;
    }

    std::optional<char32_t> escape() {
        ++cursor_; // Backslash.
        if (cursor_ == input_.size() || is_newline(input_[cursor_])) {
            return std::nullopt;
        }
        switch (input_[cursor_++]) {
        case '\\':
            return U'\\';
        case '"':
            return U'"';
        case '\'':
            return U'\'';
        case '0':
            return U'\0';
        case 'n':
            return U'\n';
        case 'r':
            return U'\r';
        case 't':
            return U'\t';
        case 'u':
            return unicode_escape();
        default:
            return std::nullopt;
        }
    }

    std::optional<char32_t> text_character() {
        const auto decoded = utf8::decode(input_.substr(cursor_));
        if (!decoded || decoded->scalar == U'\0') {
            ++cursor_;
            return std::nullopt;
        }
        cursor_ += decoded->width;
        return decoded->scalar;
    }

    void scan_quoted(std::size_t start, char delimiter) {
        const bool character = delimiter == '\'';
        std::string value;
        std::string_view error;
        std::optional<char32_t> scalar;
        std::size_t count = 0;
        while (cursor_ < input_.size() && !is_newline(input_[cursor_])) {
            if (input_[cursor_] == delimiter) {
                ++cursor_;
                if (!error.empty()) {
                    reject(start, std::string(error));
                } else if (character && count != 1) {
                    reject(start, "character literal must contain exactly one Unicode scalar");
                } else if (character) {
                    emit(TokenKind::CharacterLiteral, start, *scalar);
                } else {
                    emit(TokenKind::StringLiteral, start, std::move(value));
                }
                return;
            }
            const bool escaped = input_[cursor_] == '\\';
            scalar = escaped ? escape() : text_character();
            if (!scalar) {
                if (error.empty()) {
                    error =
                        escaped ? "invalid escape in literal" : "invalid UTF-8 or NUL in literal";
                }
            } else {
                ++count;
                if (!character) {
                    utf8::append(value, *scalar);
                }
            }
        }
        reject(start, character ? "unterminated character literal" : "unterminated string literal");
    }

    void scan_comment_character() {
        const auto offset = cursor_;
        if (!text_character()) {
            report(offset, "invalid UTF-8 or NUL in comment");
        }
    }

    void scan_block_comment(std::size_t start) {
        const bool documentation = input_.substr(start).starts_with("/**");
        ++cursor_; // Consume the '*' following the initial '/'.
        std::size_t depth = 1;
        while (cursor_ < input_.size()) {
            const auto remaining = input_.substr(cursor_);
            if (remaining.starts_with("/*")) {
                ++depth;
                cursor_ += 2;
            } else if (remaining.starts_with("*/")) {
                --depth;
                cursor_ += 2;
                if (depth == 0) {
                    if (documentation) {
                        emit(TokenKind::DocComment, start);
                    }
                    return;
                }
            } else {
                scan_comment_character();
            }
        }
        reject(start, "unterminated block comment");
    }

    void scan_symbol(std::size_t start, std::string_view remaining) {
        const auto compound = std::ranges::find_if(
            compoundOperators, [remaining](auto symbol) { return remaining.starts_with(symbol); });
        const auto character = remaining.front();
        if (compound != compoundOperators.end()) {
            cursor_ = start + compound->size();
            emit(TokenKind::Operator, start);
        } else if ("()[]{}:;,@."sv.find(character) != std::string_view::npos) {
            emit(TokenKind::Punctuation, start);
        } else if ("+-*/%<>=!~&^|?"sv.find(character) != std::string_view::npos) {
            emit(TokenKind::Operator, start);
        } else if (static_cast<unsigned char>(character) >= 0x80) {
            cursor_ = start;
            const auto scalar = text_character();
            reject(start, scalar ? "non-ASCII character outside a literal or comment"
                                 : "invalid UTF-8 in source");
        } else {
            reject(start, "unexpected byte in source");
        }
    }

    std::string_view input_;
    std::size_t cursor_{};
    LexResult result_;
};

} // namespace

Lexer::Lexer(const diagnostics::SourceFile &source) noexcept : source_(source) {}

LexResult Lexer::scan() const {
    return Scanner(source_.text()).scan();
}

std::vector<Token> Lexer::tokenize() const {
    return scan().tokens;
}

} // namespace stalium::lexer
