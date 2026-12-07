#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace stalium::diagnostics {
// Line and column are one-based. Columns count UTF-8 bytes.
struct SourcePosition {
    std::size_t byte_offset{};
    std::size_t line{1};
    std::size_t column{1};
};

// A half-open byte range within one source file.
struct SourceSpan {
    std::size_t start{};
    std::size_t end{};
};

class SourceFile {
  public:
    SourceFile(std::string path, std::string text);
    [[nodiscard]] const std::string &path() const noexcept;
    [[nodiscard]] std::string_view text() const noexcept;
    [[nodiscard]] SourcePosition position_at(std::size_t byte_offset) const;
    [[nodiscard]] std::string_view line_text(std::size_t line) const;

  private:
    std::string path_;
    std::string text_;
    std::vector<std::size_t> line_starts_;
};
} // namespace stalium::diagnostics
