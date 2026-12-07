#include "stalium/lexer/lexer.hpp"

#include <gtest/gtest.h>

using stalium::diagnostics::SourceFile;
using namespace stalium::lexer;

TEST(LexerTest, PreservesLexemesAndHalfOpenByteSpans) {
    const SourceFile source("test.stl", "fn let = 3..=4 // end\r\n\"é\"");
    const auto result = Lexer(source).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), 8U);
    EXPECT_EQ(result.tokens[0].kind, TokenKind::Keyword);
    EXPECT_EQ(result.tokens[1].kind, TokenKind::Identifier);
    EXPECT_EQ(result.tokens[3].kind, TokenKind::IntegerLiteral);
    EXPECT_EQ(result.tokens[4].lexeme, "..=");
    EXPECT_EQ(result.tokens[6].kind, TokenKind::StringLiteral);
    EXPECT_EQ(result.tokens[6].lexeme, "\"é\"");
    EXPECT_EQ(result.tokens[6].span.end - result.tokens[6].span.start, 4U);
    EXPECT_EQ(result.tokens.back().kind, TokenKind::EndOfFile);
    EXPECT_EQ(result.tokens.back().span.start, source.text().size());
}

TEST(LexerTest, ReportsIndependentErrorsAndResumesOnNextLine) {
    const SourceFile source("test.stl", "$ \"open\r\nnext");
    const auto result = Lexer(source).scan();
    ASSERT_EQ(result.diagnostics.size(), 2U);
    EXPECT_EQ(result.diagnostics[0].span.start, 0U);
    EXPECT_EQ(result.diagnostics[1].span.start, 2U);
    ASSERT_EQ(result.tokens.size(), 4U);
    EXPECT_EQ(result.tokens[0].kind, TokenKind::Invalid);
    EXPECT_EQ(result.tokens[1].kind, TokenKind::Invalid);
    EXPECT_EQ(result.tokens[2].lexeme, "next");
}

TEST(LexerTest, EmptySourceAndUnterminatedBlockCommentReachEof) {
    const SourceFile empty("empty.stl", "");
    const auto emptyResult = Lexer(empty).scan();
    ASSERT_EQ(emptyResult.tokens.size(), 1U);
    EXPECT_EQ(emptyResult.tokens.front().kind, TokenKind::EndOfFile);
    EXPECT_EQ(emptyResult.tokens.front().span.end, 0U);
    EXPECT_TRUE(emptyResult.diagnostics.empty());

    const SourceFile comment("comment.stl", "/* /* */");
    const auto result = Lexer(comment).scan();
    ASSERT_EQ(result.diagnostics.size(), 1U);
    ASSERT_EQ(result.tokens.size(), 2U);
    EXPECT_EQ(result.tokens.front().span.end, 8U);
    EXPECT_EQ(result.tokens.back().kind, TokenKind::EndOfFile);
}

TEST(LexerTest, PreservesEscapedQuotesAndSkipsNestedComments) {
    const SourceFile source("test.stl", R"stl(/* comment /* nested */ */ 'é' "a\"b")stl");
    const auto result = Lexer(source).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), 3U);
    EXPECT_EQ(result.tokens[0].kind, TokenKind::CharacterLiteral);
    EXPECT_EQ(result.tokens[0].lexeme, "'é'");
    EXPECT_EQ(std::get<char32_t>(result.tokens[0].quoted), U'é');
    EXPECT_EQ(result.tokens[1].kind, TokenKind::StringLiteral);
    const std::string_view quoted = R"stl("a\"b")stl";
    EXPECT_EQ(result.tokens[1].lexeme, quoted);
    EXPECT_EQ(std::get<std::string>(result.tokens[1].quoted), "a\"b");
    EXPECT_EQ(result.tokens[2].kind, TokenKind::EndOfFile);
}

TEST(LexerTest, RecognizesTheDocumentedKeywordInventory) {
    constexpr std::string_view words[] = {
        "fn",      "async",   "await",     "class",  "interface", "enum",     "use",  "distinct",
        "public",  "private", "protected", "static", "const",     "if",       "else", "for",
        "while",   "loop",    "match",     "return", "break",     "continue", "try",  "catch",
        "finally", "throw",   "unsafe",    "extern", "move",      "defer",    "this", "super",
        "is",      "as",      "module",    "import", "true",      "false",    "null", "None",
    };
    for (const auto word : words) {
        SCOPED_TRACE(word);
        const SourceFile source("test.stl", std::string(word) + " " + std::string(word) + "_2");
        const auto result = Lexer(source).scan();
        ASSERT_TRUE(result.diagnostics.empty());
        ASSERT_EQ(result.tokens.size(), 3U);
        EXPECT_EQ(result.tokens[0].kind, TokenKind::Keyword);
        EXPECT_EQ(result.tokens[0].lexeme, word);
        EXPECT_EQ(result.tokens[1].kind, TokenKind::Identifier);
        EXPECT_EQ(result.tokens.back().span.start, source.text().size());
        EXPECT_EQ(result.tokens.back().span.end, source.text().size());
    }

    const SourceFile names("test.stl", "let trait none FN _ _2 Int");
    const auto result = Lexer(names).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), 8U);
    for (const auto &token : result.tokens) {
        if (token.kind != TokenKind::EndOfFile) {
            EXPECT_EQ(token.kind, TokenKind::Identifier);
        }
    }
}

TEST(LexerTest, LongestMatchResolvesOverlappingOperatorsAndTracksOffsets) {
    const SourceFile source("test.stl", "a?\?=b??c?.d..=e..f...g>>=h");
    constexpr std::string_view spellings[] = {
        "a",  "?\?=", "b",  "??", "c", "?.", "d", "..=", "e",
        "..", "f",    "..", ".",  "g", ">>", "=", "h",   "",
    };
    const auto result = Lexer(source).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), std::size(spellings));
    std::size_t offset = 0;
    for (std::size_t index = 0; index < result.tokens.size(); ++index) {
        const auto &token = result.tokens[index];
        EXPECT_EQ(token.lexeme, spellings[index]);
        EXPECT_EQ(token.span.start, offset);
        offset += spellings[index].size();
        EXPECT_EQ(token.span.end, offset);
    }
    EXPECT_EQ(result.tokens.back().kind, TokenKind::EndOfFile);
}

TEST(LexerTest, DistinguishesBasesSeparatorsFloatsAndRanges) {
    const SourceFile source("test.stl", "0xFA_cd 0b10_01 0o7 1_000 1.25e-2 2E+3 1..=4");
    const auto result = Lexer(source).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), 10U);
    EXPECT_EQ(result.tokens[0].lexeme, "0xFA_cd");
    EXPECT_EQ(result.tokens[0].kind, TokenKind::IntegerLiteral);
    EXPECT_EQ(result.tokens[2].kind, TokenKind::IntegerLiteral);
    EXPECT_EQ(result.tokens[4].lexeme, "1.25e-2");
    EXPECT_EQ(result.tokens[4].kind, TokenKind::FloatLiteral);
    EXPECT_EQ(result.tokens[5].kind, TokenKind::FloatLiteral);
    EXPECT_EQ(result.tokens[6].kind, TokenKind::IntegerLiteral);
    EXPECT_EQ(result.tokens[7].lexeme, "..=");
    EXPECT_EQ(result.tokens[8].kind, TokenKind::IntegerLiteral);
}

TEST(LexerTest, RecoversAfterMalformedNumbers) {
    const SourceFile source("test.stl", "0x_1 0b102 0o 4__2 1.0_e+ 1e- 2_ next");
    const auto result = Lexer(source).scan();
    ASSERT_EQ(result.diagnostics.size(), 7U);
    ASSERT_EQ(result.tokens.size(), 9U);
    for (std::size_t index = 0; index < result.diagnostics.size(); ++index) {
        EXPECT_EQ(result.tokens[index].kind, TokenKind::Invalid);
        EXPECT_EQ(result.tokens[index].span.start, result.diagnostics[index].span.start);
        EXPECT_EQ(result.tokens[index].span.end, result.diagnostics[index].span.end);
    }
    EXPECT_EQ(result.tokens[7].lexeme, "next");
}

TEST(LexerTest, PreservesDocumentationCommentAsNestedTrivia) {
    const SourceFile source("test.stl", "// ignored\n/** 文档 /* nested */ */ fn");
    const auto result = Lexer(source).scan();
    ASSERT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.tokens.size(), 3U);
    EXPECT_EQ(token_kind_name(result.tokens[0].kind), "DocComment");
    EXPECT_EQ(result.tokens[0].lexeme, "/** 文档 /* nested */ */");
    EXPECT_EQ(result.tokens[0].span.start, 11U);
    EXPECT_EQ(result.tokens[1].lexeme, "fn");
}

TEST(LexerTest, RecoversAfterBadEscapesAndInvalidCharacterLengths) {
    const SourceFile source("test.stl", R"stl("\q" '' 'ab' '\u{D800}' '\u{110000}' next)stl");
    const auto result = Lexer(source).scan();
    ASSERT_EQ(result.diagnostics.size(), 5U);
    ASSERT_EQ(result.tokens.size(), 7U);
    EXPECT_EQ(result.tokens[0].kind, TokenKind::Invalid);
    EXPECT_EQ(result.tokens[0].span.start, 0U);
    EXPECT_EQ(result.tokens[0].span.end, 4U);
    EXPECT_EQ(result.tokens[5].lexeme, "next");
}

TEST(LexerTest, RejectsMalformedUtf8InsideCommentsAndStrings) {
    const SourceFile source("test.stl", "// \xC0\n\"\xF4\x90\x80\x80\" next");
    const auto result = Lexer(source).scan();
    ASSERT_EQ(result.diagnostics.size(), 2U);
    EXPECT_EQ(result.diagnostics[0].span.start, 3U);
    ASSERT_EQ(result.tokens.size(), 3U);
    EXPECT_EQ(result.tokens[0].kind, TokenKind::Invalid);
    EXPECT_EQ(result.tokens[1].lexeme, "next");
}
