#include "stalium/diagnostics/diagnostic.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>
#include <string_view>

namespace stalium::diagnostics {
namespace {

std::string_view severity_name(Severity severity) {
    switch (severity) {
    case Severity::Note:
        return "note";
    case Severity::Warning:
        return "warning";
    case Severity::Error:
        return "error";
    }
    return "unknown";
}

} // namespace

void DiagnosticRenderer::render(std::ostream &out, const SourceFile &source,
                                const Diagnostic &diagnostic) {
    const auto [start, end] = diagnostic.span;
    if (start > end || end > source.text().size()) {
        throw std::out_of_range("diagnostic span out of range");
    }

    const auto position = source.position_at(start);
    const auto line = source.line_text(position.line);
    const auto prefix = std::min(position.column - 1, line.size());
    const auto width = std::min(end - start, line.size() - prefix);

    out << source.path() << ':' << position.line << ':' << position.column << ": "
        << severity_name(diagnostic.severity) << ": " << diagnostic.message << '\n';
    for (const auto character : line) {
        const auto byte = static_cast<unsigned char>(character);
        out << ((byte < ' ' && character != '\t') || byte == 127 ? '.' : character);
    }
    out << '\n';
    for (const auto character : line.substr(0, prefix)) {
        out << (character == '\t' ? '\t' : ' ');
    }
    out << '^';
    if (width > 1) {
        out << std::string(width - 1, '~');
    }
    out << '\n';
}

} // namespace stalium::diagnostics
