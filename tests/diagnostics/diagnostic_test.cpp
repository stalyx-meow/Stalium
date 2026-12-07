#include "stalium/diagnostics/diagnostic.hpp"

#include <gtest/gtest.h>
#include <sstream>
#include <stdexcept>

using namespace stalium::diagnostics;

TEST(DiagnosticRendererTest, RendersLocationAndClipsHighlightToFirstLine) {
    const SourceFile source("test.stl", "first\n\tabc\nnext");
    std::ostringstream out;
    DiagnosticRenderer::render(out, source, {Severity::Warning, "invalid expression", {7, 13}});
    EXPECT_EQ(out.str(), "test.stl:2:2: warning: invalid expression\n\tabc\n\t^~~\n");
}

TEST(DiagnosticRendererTest, MarksAnEmptyEofSpanAndRejectsReversedSpan) {
    const SourceFile source("empty.stl", "");
    std::ostringstream out;
    DiagnosticRenderer::render(out, source, {Severity::Error, "expected token", {0, 0}});
    EXPECT_EQ(out.str(), "empty.stl:1:1: error: expected token\n\n^\n");
    EXPECT_THROW(DiagnosticRenderer::render(out, source, {Severity::Error, "", {1, 0}}),
                 std::out_of_range);
}
