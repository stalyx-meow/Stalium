#pragma once

#include <string>
#include <variant>

namespace stalium::syntax {

// A decoded string owns its UTF-8 bytes. A character stores one Unicode scalar.
using QuotedValue = std::variant<std::monostate, std::string, char32_t>;

} // namespace stalium::syntax
