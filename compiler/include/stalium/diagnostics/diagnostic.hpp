#pragma once

#include "stalium/diagnostics/source_file.hpp"

#include <iosfwd>
#include <string>

namespace stalium::diagnostics {

enum class Severity { Note, Warning, Error };

struct Diagnostic {
    Severity severity;
    std::string message;
    SourceSpan span;
    std::size_t source{};
};

class DiagnosticRenderer {
  public:
    static void render(std::ostream &out, const SourceFile &source, const Diagnostic &diagnostic);
};

} // namespace stalium::diagnostics
