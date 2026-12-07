#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace stalium::lexer::utf8 {

struct Character {
    char32_t scalar;
    std::size_t width;
};

constexpr bool is_scalar(char32_t value) {
    return value <= 0x10FFFF && (value < 0xD800 || value > 0xDFFF);
}

inline std::optional<Character> decode(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    const auto first = static_cast<unsigned char>(text.front());
    if (first < 0x80) {
        return Character{first, 1};
    }
    Character character{};
    char32_t minimum{};
    if (first >= 0xC2 && first <= 0xDF) {
        character = {static_cast<char32_t>(first & 0x1F), 2};
        minimum = 0x80;
    } else if (first >= 0xE0 && first <= 0xEF) {
        character = {static_cast<char32_t>(first & 0x0F), 3};
        minimum = 0x800;
    } else if (first >= 0xF0 && first <= 0xF4) {
        character = {static_cast<char32_t>(first & 0x07), 4};
        minimum = 0x10000;
    } else {
        return std::nullopt;
    }
    if (text.size() < character.width) {
        return std::nullopt;
    }
    for (std::size_t index = 1; index < character.width; ++index) {
        const auto next = static_cast<unsigned char>(text[index]);
        if ((next & 0xC0) != 0x80) {
            return std::nullopt;
        }
        character.scalar = (character.scalar << 6U) | (next & 0x3F);
    }
    if (character.scalar < minimum || !is_scalar(character.scalar)) {
        return std::nullopt;
    }
    return character;
}

inline void append(std::string &text, char32_t scalar) {
    const auto append_byte = [&text](char32_t value) { text.push_back(static_cast<char>(value)); };
    const auto continuation = [&append_byte, scalar](unsigned shift) {
        append_byte(0x80 | ((scalar >> shift) & 0x3F));
    };
    if (scalar < 0x80) {
        append_byte(scalar);
    } else if (scalar < 0x800) {
        append_byte(0xC0 | (scalar >> 6U));
        continuation(0);
    } else if (scalar < 0x10000) {
        append_byte(0xE0 | (scalar >> 12U));
        continuation(6);
        continuation(0);
    } else {
        append_byte(0xF0 | (scalar >> 18U));
        continuation(12);
        continuation(6);
        continuation(0);
    }
}

} // namespace stalium::lexer::utf8
