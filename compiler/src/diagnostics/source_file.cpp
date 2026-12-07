#include "stalium/diagnostics/source_file.hpp"
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace stalium::diagnostics {
SourceFile::SourceFile(std::string path, std::string text)
    : path_(std::move(path)), text_(std::move(text)), line_starts_{0} {
    for (std::size_t i = 0; i < text_.size(); ++i) {
        if (text_[i] == '\r' && i + 1 < text_.size() && text_[i + 1] == '\n') {
            ++i;
        }
        if (text_[i] == '\r' || text_[i] == '\n') {
            line_starts_.push_back(i + 1);
        }
    }
}
const std::string &SourceFile::path() const noexcept {
    return path_;
}
std::string_view SourceFile::text() const noexcept {
    return text_;
}
SourcePosition SourceFile::position_at(std::size_t offset) const {
    if (offset > text_.size())
        throw std::out_of_range("source offset out of range");
    const auto it = std::upper_bound(line_starts_.begin(), line_starts_.end(), offset);
    const auto index = static_cast<std::size_t>(std::distance(line_starts_.begin(), it) - 1);
    return {offset, index + 1, offset - line_starts_[index] + 1};
}
std::string_view SourceFile::line_text(std::size_t line) const {
    if (line == 0 || line > line_starts_.size()) {
        throw std::out_of_range("source line out of range");
    }
    const auto start = line_starts_[line - 1];
    const auto end = line < line_starts_.size() ? line_starts_[line] : text_.size();
    auto contents = text().substr(start, end - start);
    if (contents.ends_with('\n')) {
        contents.remove_suffix(1);
    }
    if (contents.ends_with('\r')) {
        contents.remove_suffix(1);
    }
    return contents;
}
} // namespace stalium::diagnostics
