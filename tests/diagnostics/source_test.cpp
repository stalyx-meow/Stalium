#include "stalium/diagnostics/source_file.hpp"

#include <gtest/gtest.h>
#include <stdexcept>

using stalium::diagnostics::SourceFile;

TEST(SourceFileTest, TracksUtf8ByteColumnsAndCrLf) {
    const SourceFile source("test.stl", "é\r\n\tvalue\n");
    EXPECT_EQ(source.position_at(2).column, 3U);
    EXPECT_EQ(source.position_at(4).line, 2U);
    EXPECT_EQ(source.position_at(4).column, 1U);
    EXPECT_EQ(source.position_at(source.text().size()).line, 3U);
    EXPECT_EQ(source.line_text(1), "é");
    EXPECT_EQ(source.line_text(2), "\tvalue");
    EXPECT_EQ(source.line_text(3), "");
}

TEST(SourceFileTest, RejectsInvalidLocationsAndSupportsEmptySource) {
    const SourceFile source("empty.stl", "");
    EXPECT_EQ(source.position_at(0).byte_offset, 0U);
    EXPECT_EQ(source.position_at(0).line, 1U);
    EXPECT_EQ(source.position_at(0).column, 1U);
    EXPECT_TRUE(source.line_text(1).empty());
    EXPECT_THROW((void)source.position_at(1), std::out_of_range);
    EXPECT_THROW((void)source.line_text(0), std::out_of_range);
}
