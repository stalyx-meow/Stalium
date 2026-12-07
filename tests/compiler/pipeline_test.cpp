#include "stalium/lexer/lexer.hpp"
#include "stalium/mir/mir.hpp"
#include "stalium/parser/parser.hpp"
#include "stalium/semantic/analyzer.hpp"

#include <gtest/gtest.h>
#include <utility>

namespace {

using stalium::diagnostics::SourceFile;
using stalium::lexer::Lexer;

TEST(ParserTest, RetainsSourceSpansForGroupedExpressionsAndStatements) {
    const SourceFile source("test.stl", "fn app() -> Int { return (1 + 2) }");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    const auto &function = parsed.module.functions.front();
    EXPECT_EQ(source.text().substr(function.span.start, function.span.end - function.span.start),
              source.text());
    ASSERT_EQ(function.body.size(), 1U);
    const auto &statement = function.body.front();
    ASSERT_TRUE(statement.value.has_value());
    const auto &expression = parsed.module.expressions.at(*statement.value);
    EXPECT_EQ(expression.kind, stalium::ast::ExprKind::Binary);
    EXPECT_EQ(
        source.text().substr(expression.span.start, expression.span.end - expression.span.start),
        "(1 + 2)");
}

TEST(SemanticTest, RejectsOutOfScopeNamesAndAcceptsShadowing) {
    const SourceFile source("test.stl", R"(fn app(input: Int) {
        value: Int = input
        if (true) { const value = "local"; println(value) }
        println(value)
        if (false) { const scoped = 1 }
        println(scoped)
    })");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    const auto checked = stalium::semantic::analyze(parsed.module);
    ASSERT_EQ(checked.diagnostics.size(), 1U);
    const auto &diagnostic = checked.diagnostics.front();
    EXPECT_EQ(diagnostic.message, "unknown name 'scoped'");
    EXPECT_EQ(source.position_at(diagnostic.span.start).line, 6U);
}

TEST(ParserTest, RecoversAtNextMatchArmAndPreservesItsSpan) {
    const SourceFile source("test.stl", R"(fn app() {
        match (true) {
            true println("missing arrow"),
            false => { return }
        }
        println("after")
    })");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 1U);
    EXPECT_EQ(parsed.diagnostics.front().message, "expected '=>'");
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    const auto &body = parsed.module.functions.front().body;
    ASSERT_EQ(body.size(), 2U);
    EXPECT_EQ(body.front().kind, stalium::ast::StmtKind::Match);
    ASSERT_EQ(body.front().arms.size(), 1U);
    const auto span = body.front().arms.front().span;
    EXPECT_EQ(source.text().substr(span.start, span.end - span.start), "false => { return }");
}

TEST(MirTest, VerifiesBranchesAndRejectsAnOutOfRangeSuccessor) {
    const SourceFile source("test.stl", "fn app() { while (true) { return } }");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    auto checked = stalium::semantic::analyze(parsed.module);
    ASSERT_TRUE(checked.diagnostics.empty());
    auto lowered = stalium::mir::lower(std::move(checked.module));
    ASSERT_TRUE(stalium::mir::verify(lowered));
    auto &blocks = lowered.functions.front().blocks;
    ASSERT_EQ(blocks.size(), 4U);
    ASSERT_TRUE(blocks.at(1).terminator.has_value());
    auto &head = *blocks.at(1).terminator;
    EXPECT_EQ(head.flow, stalium::mir::Flow::Branch);
    EXPECT_EQ(head.next, 2U);
    EXPECT_EQ(head.alternative, 3U);
    head.alternative = blocks.size();
    EXPECT_FALSE(stalium::mir::verify(lowered));
}

TEST(MirTest, FindsOnlyManagedLeavesOfNestedAlgebraicValues) {
    const SourceFile source("test.stl", R"(
        fn keep(value: Option<Result<String, Array<Int>>>) -> Option<Result<String, Array<Int>>> {
            return value
        }
    )");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    auto checked = stalium::semantic::analyze(parsed.module);
    ASSERT_TRUE(checked.diagnostics.empty());
    const auto mir = stalium::mir::lower(std::move(checked.module));
    ASSERT_TRUE(stalium::mir::verify(mir));
    const auto roots = stalium::mir::managed_roots(mir, mir.functions.front());
    const stalium::mir::RootPaths expected{{1, 2}};
    ASSERT_EQ(roots.locals.size(), 1U);
    EXPECT_EQ(roots.locals.at(0), expected);
    ASSERT_EQ(roots.expressions.size(), 1U);
    EXPECT_EQ(roots.expressions.begin()->second, expected);
}

} // namespace

TEST(ParserTest, PreservesNestedTypesAndSplitsClosersOnlyInTypes) {
    const SourceFile source("test.stl", R"(
use Matrix = Int[][]
use Callback = async (Map<String, Array<Int>>, String?) -> Bool
use Nested=Array<Array<Int>>;
fn app() { const values: Array<Int>=[1]; println(values[0]) }
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.aliases.size(), 3U);
    const auto &matrix = parsed.module.aliases[0].target;
    EXPECT_EQ(matrix.name.text, "Array");
    ASSERT_EQ(matrix.parts.size(), 1U);
    EXPECT_EQ(matrix.parts[0].name.text, "Array");
    const auto &callback = parsed.module.aliases[1].target;
    EXPECT_EQ(callback.form, stalium::ast::TypeForm::Function);
    EXPECT_TRUE(callback.asynchronous);
    ASSERT_EQ(callback.parts.size(), 3U);
    EXPECT_EQ(callback.parts[1].form, stalium::ast::TypeForm::Nullable);
    const auto &type = *parsed.module.functions.front().body.front().type;
    EXPECT_EQ(source.text().substr(type.span.start, type.span.end - type.span.start), "Array<Int>");
}

TEST(ParserTest, ModelsNominalsImportsAndCollectionLiterals) {
    const SourceFile source("test.stl", R"(
module app.demo
import app.network.{Client, Request as HttpRequest}
@repr(C) public class Box<T: Display + Clone> : Base, Display {
    value: T
    init(value: T) { this.value = value }
    public fn get() -> T { return this.value }
}
interface Display { fn display() -> String }
enum Outcome<T, E> { Ok(T), Err(E) = 2, }
use distinct Count = Int
fn app() {
    const mapping = {"items": [1, 2,], "other": Set {3, 4},}
    if (true) { println(1) }
}
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_TRUE(parsed.module.moduleName);
    EXPECT_EQ(parsed.module.moduleName->path.size(), 2U);
    ASSERT_EQ(parsed.module.imports.size(), 1U);
    ASSERT_EQ(parsed.module.imports[0].members.size(), 2U);
    EXPECT_EQ(parsed.module.imports[0].members[1].alias->text, "HttpRequest");
    ASSERT_EQ(parsed.module.nominals.size(), 3U);
    const auto &box = parsed.module.nominals[0];
    ASSERT_EQ(box.generics.size(), 1U);
    EXPECT_EQ(box.generics[0].bounds.size(), 2U);
    EXPECT_EQ(box.modifiers.attributes.size(), 1U);
    EXPECT_EQ(box.constructors.size(), 1U);
    EXPECT_EQ(box.methods.size(), 1U);
    EXPECT_FALSE(parsed.module.nominals[1].methods.front().hasBody);
    EXPECT_EQ(parsed.module.nominals[2].cases.size(), 2U);
    EXPECT_TRUE(parsed.module.aliases.front().distinct);
    const auto &body = parsed.module.functions.front().body;
    ASSERT_EQ(body.size(), 2U);
    const auto &mapping = parsed.module.expressions.at(*body.front().value);
    EXPECT_EQ(mapping.kind, stalium::ast::ExprKind::Map);
    ASSERT_EQ(mapping.operands.size(), 4U);
    EXPECT_EQ(parsed.module.expressions.at(mapping.operands[1]).kind,
              stalium::ast::ExprKind::Array);
    EXPECT_EQ(parsed.module.expressions.at(mapping.operands[3]).kind, stalium::ast::ExprKind::Set);
}

TEST(ParserTest, RecoversToNextDeclarationAfterMalformedTypeOrCollection) {
    const SourceFile source("test.stl", R"(
use Invalid = Map<String,,>
fn broken() { const values = {"key" 1}; println(9) }
fn good() { const mapping = {}; const tags = Set {}; const list = [] }
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 2U);
    ASSERT_EQ(parsed.module.functions.size(), 2U);
    ASSERT_EQ(parsed.module.functions[0].body.size(), 1U);
    EXPECT_EQ(parsed.module.functions[1].name.text, "good");
}

TEST(MirTest, RejectsInvalidCallTargetsAndLocalLoads) {
    const SourceFile source("test.stl",
                            "fn f(n: Int) -> Int { return n } fn main() { println(f(7)) }");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    auto checked = stalium::semantic::analyze(parsed.module);
    ASSERT_TRUE(checked.diagnostics.empty());
    auto lowered = stalium::mir::lower(std::move(checked.module));
    ASSERT_TRUE(stalium::mir::verify(lowered));
    bool checkedCall = false;
    bool checkedLoad = false;
    for (auto &expression : lowered.expressions) {
        if (expression.kind == stalium::hir::ExprKind::Call ||
            expression.kind == stalium::hir::ExprKind::Load) {
            const auto target = expression.target;
            expression.target = lowered.functions.size() + 10;
            EXPECT_FALSE(stalium::mir::verify(lowered));
            expression.target = target;
            if (expression.kind == stalium::hir::ExprKind::Call) {
                checkedCall = true;
            } else {
                checkedLoad = true;
            }
        }
    }
    EXPECT_TRUE(checkedCall);
    EXPECT_TRUE(checkedLoad);
    EXPECT_TRUE(stalium::mir::verify(lowered));
}
