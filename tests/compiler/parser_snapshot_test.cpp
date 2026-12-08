#include "stalium/lexer/lexer.hpp"
#include "stalium/parser/parser.hpp"

#include <gtest/gtest.h>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace ast = stalium::ast;
using stalium::diagnostics::SourceFile;
using stalium::lexer::Lexer;

void write_type(std::ostream &out, const ast::TypeSyntax &type) {
    switch (type.form) {
    case ast::TypeForm::Named:
        out << '(' << type.name.text;
        break;
    case ast::TypeForm::Nullable:
        out << "(nullable";
        break;
    case ast::TypeForm::Function:
        out << (type.asynchronous ? "(async-fn" : "(fn");
        break;
    }
    for (const auto &part : type.parts) {
        out << ' ';
        write_type(out, part);
    }
    out << ')';
}

std::string_view expression_kind(ast::ExprKind kind) {
    switch (kind) {
    case ast::ExprKind::Integer:
        return "integer";
    case ast::ExprKind::String:
        return "string";
    case ast::ExprKind::Boolean:
        return "bool";
    case ast::ExprKind::Null:
        return "null";
    case ast::ExprKind::Name:
        return "name";
    case ast::ExprKind::Unary:
        return "unary";
    case ast::ExprKind::Binary:
        return "binary";
    case ast::ExprKind::Call:
        return "call";
    case ast::ExprKind::Propagate:
        return "propagate";
    case ast::ExprKind::SafeMember:
        return "safe-member";
    case ast::ExprKind::Array:
        return "array";
    case ast::ExprKind::Map:
        return "map";
    case ast::ExprKind::Set:
        return "set";
    case ast::ExprKind::Conditional:
        return "conditional";
    case ast::ExprKind::Lambda:
        return "lambda";
    case ast::ExprKind::TypeTest:
        return "type-test";
    default:
        return "unexpected-expression";
    }
}

void write_expression(std::ostream &out, const ast::Module &module, ast::ExprId id) {
    const auto &expression = module.expressions.at(id);
    out << '(' << expression_kind(expression.kind) << ' ' << std::quoted(expression.token.text);
    for (const auto &parameter : expression.lambdaParameters) {
        out << " (param " << parameter.name.text << ' ';
        write_type(out, parameter.type);
        out << ')';
    }
    if (expression.conversionType) {
        out << ' ';
        write_type(out, *expression.conversionType);
    }
    for (const auto operand : expression.operands) {
        out << ' ';
        write_expression(out, module, operand);
    }
    out << ')';
}

void write_recovered_body(std::ostream &out, const ast::Module &module,
                          const std::vector<ast::Stmt> &statements, std::string_view indent) {
    for (const auto &statement : statements) {
        out << indent;
        switch (statement.kind) {
        case ast::StmtKind::Expression:
            write_expression(out, module, statement.value.value());
            out << '\n';
            break;
        case ast::StmtKind::Match:
            out << "match ";
            write_expression(out, module, statement.value.value());
            out << '\n';
            for (const auto &arm : statement.arms) {
                out << indent << "  arm ";
                write_expression(out, module, arm.pattern);
                out << '\n';
                write_recovered_body(out, module, arm.body, std::string(indent) + "    ");
            }
            break;
        case ast::StmtKind::Return:
            out << "return\n";
            break;
        default:
            out << "unexpected-statement\n";
        }
    }
}

TEST(ParserSnapshotTest, CapturesAliasNormalizationAndPrattPrecedence) {
    const SourceFile source("snapshot.stl", R"(use Callback = async (String?, Int[][]) -> Bool
fn compute() -> Int {
    return 2 ** 3 ** 2 + fetch()?.value ?? 0
}
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.aliases.size(), 1U);
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    const auto &alias = parsed.module.aliases.front();
    const auto &function = parsed.module.functions.front();
    ASSERT_EQ(function.body.size(), 1U);
    ASSERT_EQ(function.body.front().kind, ast::StmtKind::Return);
    ASSERT_TRUE(function.result);
    ASSERT_TRUE(function.body.front().value);

    std::ostringstream out;
    out << "alias " << alias.name.text << ' ';
    write_type(out, alias.target);
    out << "\nfunction " << function.name.text << ' ';
    write_type(out, *function.result);
    out << "\n  return ";
    write_expression(out, parsed.module, *function.body.front().value);
    out << '\n';
    const std::string_view expected =
        R"(alias Callback (async-fn (nullable (String)) (Array (Array (Int))) (Bool))
function compute (Int)
  return (binary "??" (binary "+" (binary "**" (integer "2") (binary "**" (integer "3") (integer "2"))) (safe-member "value" (call "fetch"))) (integer "0"))
)";
    EXPECT_EQ(out.str(), expected);
}

TEST(ParserSnapshotTest, RetainsSurvivingNodesAndDiagnosticOrder) {
    const SourceFile source("recovery.stl", R"(use Broken = Map<String,,>
fn run() {
    const invalid = {"x" 1}; println(4)
    match (true) {
        true println(1),
        false => println(2)
    }
}
fn after() { return }
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    EXPECT_TRUE(parsed.module.aliases.empty());

    std::ostringstream out;
    for (const auto &diagnostic : parsed.diagnostics) {
        EXPECT_EQ(diagnostic.severity, stalium::diagnostics::Severity::Error);
        const auto start = source.position_at(diagnostic.span.start);
        const auto end = source.position_at(diagnostic.span.end);
        out << start.line << ':' << start.column << '-' << end.line << ':' << end.column << ' '
            << diagnostic.message << '\n';
    }
    for (const auto &function : parsed.module.functions) {
        out << "function " << function.name.text << '\n';
        write_recovered_body(out, parsed.module, function.body, "  ");
    }
    const std::string_view expected = R"(1:25-1:26 expected an identifier
3:26-3:27 expected ':'
5:14-5:21 expected '=>'
function run
  (call "println" (integer "4"))
  match (bool "true")
    arm (bool "false")
      (call "println" (integer "2"))
function after
  return
)";
    EXPECT_EQ(out.str(), expected);
}

TEST(ParserSnapshotTest, DistinguishesMapLiteralFromStatementBlock) {
    const SourceFile source("collections.stl", R"(fn classify() {
    const table = {"ready": [1,], "done": Set {2,},}
    { println(0) }
}
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    const auto &body = parsed.module.functions.front().body;
    ASSERT_EQ(body.size(), 2U);
    ASSERT_EQ(body[0].kind, ast::StmtKind::Bind);
    EXPECT_TRUE(body[0].constant);
    ASSERT_TRUE(body[0].value);
    ASSERT_EQ(body[1].kind, ast::StmtKind::Block);

    std::ostringstream out;
    out << "bind " << body[0].name.text << ' ';
    write_expression(out, parsed.module, *body[0].value);
    out << "\nblock\n";
    write_recovered_body(out, parsed.module, body[1].body, "  ");
    const std::string_view expected =
        R"(bind table (map "{" (string "\"ready\"") (array "[" (integer "1")) (string "\"done\"") (set "Set" (integer "2")))
block
  (call "println" (integer "0"))
)";
    EXPECT_EQ(out.str(), expected);
}

TEST(ParserSnapshotTest, ReportsUnterminatedBlockAtEndOfFile) {
    const SourceFile source("eof.stl", "fn retained() {}\nfn unclosed() {\n");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 1U);
    EXPECT_EQ(parsed.diagnostics.front().message, "expected '}' before end of file");
    EXPECT_EQ(parsed.diagnostics.front().span.start, source.text().size());
    EXPECT_EQ(parsed.diagnostics.front().span.end, source.text().size());
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    EXPECT_EQ(parsed.module.functions.front().name.text, "retained");
}

TEST(ParserSnapshotTest, SpacedConditionalAndPostfixPropagationHaveDistinctTrees) {
    const SourceFile source("branches.stl", R"(fn choose() {
    const branch = (item: Int) => item is Int ? read(item)? : false ? 1 : 0
}
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    const auto &body = parsed.module.functions.front().body;
    ASSERT_EQ(body.size(), 1U);
    const auto &binding = body.front();
    ASSERT_EQ(binding.kind, ast::StmtKind::Bind);
    ASSERT_TRUE(binding.value);

    std::ostringstream out;
    write_expression(out, parsed.module, binding.value.value());
    const std::string_view expected =
        R"((lambda "=>" (param item (Int)) (conditional "?" (type-test "is" (Int) (name "item")) (propagate "?" (call "read" (name "item"))) (conditional "?" (bool "false") (integer "1") (integer "0")))))";
    EXPECT_EQ(out.str(), expected);
}

TEST(ParserSnapshotTest, ParsesAssociatedTypesAndContinuesAfterMalformedMember) {
    const SourceFile source("associated.stl", R"(interface Iterable {
    use Item: Display + Clone
    use Invalid:
    use State = Int
    use Marker
    fn next() -> Option<Item>
}
class Counter {
    value: Int = ;
    fn read() -> Int { return this.value }
}
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 2U);
    ASSERT_EQ(parsed.module.nominals.size(), 2U);
    const auto &iterable = parsed.module.nominals.front();
    EXPECT_EQ(iterable.name.text, "Iterable");
    ASSERT_EQ(iterable.associatedTypes.size(), 2U);
    const auto &item = iterable.associatedTypes.front();
    EXPECT_EQ(item.name.text, "Item");
    ASSERT_EQ(item.bounds.size(), 2U);
    EXPECT_EQ(item.bounds.front().name.text, "Display");
    EXPECT_EQ(item.bounds.back().name.text, "Clone");
    EXPECT_EQ(source.text().substr(item.span.start, item.span.end - item.span.start),
              "use Item: Display + Clone");
    EXPECT_EQ(iterable.associatedTypes.back().name.text, "Marker");
    EXPECT_TRUE(iterable.associatedTypes.back().bounds.empty());
    ASSERT_EQ(iterable.aliases.size(), 1U);
    EXPECT_EQ(iterable.aliases.front().name.text, "State");
    ASSERT_EQ(iterable.methods.size(), 1U);
    EXPECT_EQ(iterable.methods.front().name.text, "next");
    const auto &counter = parsed.module.nominals.back();
    EXPECT_EQ(counter.name.text, "Counter");
    EXPECT_TRUE(counter.fields.empty());
    ASSERT_EQ(counter.methods.size(), 1U);
    EXPECT_EQ(counter.methods.front().name.text, "read");
}

TEST(ParserSnapshotTest, AcceptsVarianceOnlyOnClassAndInterfaceParameters) {
    const SourceFile source("variance.stl", R"(interface Both<out A, in B, out> {
    fn read() -> A
    fn write(value: B)
}
class Producer<out T: Display> {}
fn invalid<out T>() {}
enum Invalid<in T> { Value(T) }
fn following() {}
)");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 2U);
    EXPECT_EQ(parsed.diagnostics.front().message,
              "variance is only allowed on class and interface parameters");
    EXPECT_EQ(parsed.diagnostics.back().message,
              "variance is only allowed on class and interface parameters");
    ASSERT_EQ(parsed.module.nominals.size(), 2U);
    ASSERT_EQ(parsed.module.nominals.front().generics.size(), 3U);
    const auto &parameters = parsed.module.nominals.front().generics;
    EXPECT_EQ(parameters.front().variance, ast::Variance::Covariant);
    ASSERT_TRUE(parameters.front().varianceSpan);
    const auto varianceSpan = parameters.front().varianceSpan.value();
    EXPECT_EQ(source.text().substr(varianceSpan.start, varianceSpan.end - varianceSpan.start),
              "out");
    EXPECT_EQ(parameters.at(1).variance, ast::Variance::Contravariant);
    EXPECT_EQ(parameters.back().variance, ast::Variance::Invariant);
    EXPECT_EQ(parameters.back().name.text, "out");
    EXPECT_EQ(parsed.module.nominals.back().generics.front().variance, ast::Variance::Covariant);
    ASSERT_EQ(parsed.module.functions.size(), 1U);
    EXPECT_EQ(parsed.module.functions.front().name.text, "following");
}

TEST(ParserSnapshotTest, ParsesCompoundTypeOperandsWithoutStealingOperators) {
    const SourceFile source("typed.stl", R"(
fn main() {
    const first = name is Map<String, Array<Int>> ? 1 : 2
    const second = value as Count < 4
    const third = value as Count<limit
    const fourth = value is Int[]?
    const fifth = (value as (Int, Bool) -> String)?
    const sixth = *(ptr)
    unsafe { *ptr = 3 }
}
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    const auto &body = parsed.module.functions.at(0).body;
    ASSERT_EQ(body.size(), 7U);
    const auto &expressions = parsed.module.expressions;
    const auto &conditional = expressions.at(*body[0].value);
    EXPECT_EQ(conditional.kind, ast::ExprKind::Conditional);
    const auto &test = expressions.at(conditional.operands[0]);
    ASSERT_TRUE(test.conversionType);
    EXPECT_EQ(test.conversionType->name.text, "Map");
    EXPECT_EQ(test.conversionType->parts.at(1).name.text, "Array");
    EXPECT_EQ(expressions.at(*body[1].value).token.text, "<");
    EXPECT_EQ(expressions.at(*body[2].value).token.text, "<");
    ASSERT_TRUE(expressions.at(*body[3].value).conversionType);
    EXPECT_EQ(expressions.at(*body[3].value).conversionType->form, ast::TypeForm::Nullable);
    EXPECT_EQ(expressions.at(*body[4].value).kind, ast::ExprKind::Propagate);
    EXPECT_EQ(expressions.at(*body[5].value).token.text, "*");
    const auto &assignment = body[6].body.at(0);
    ASSERT_EQ(assignment.kind, ast::StmtKind::Assign);
    ASSERT_TRUE(assignment.target);
    EXPECT_EQ(expressions.at(*assignment.target).token.text, "*");
}

TEST(ParserSnapshotTest, RejectsExpressionPatternsAndRetainsTheNextArm) {
    const SourceFile source("patterns.stl", R"(
fn main() {
    match (value) {
        1 + 2 => {}
        Event.Change(Option.Some(label), _) => {}
    }
}
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 1U);
    EXPECT_EQ(parsed.diagnostics.front().message, "expected '=>'");
    const auto &arms = parsed.module.functions.at(0).body.at(0).arms;
    ASSERT_EQ(arms.size(), 1U);
    const auto &pattern = parsed.module.expressions.at(arms[0].pattern);
    EXPECT_EQ(pattern.kind, ast::ExprKind::Invoke);
    EXPECT_EQ(pattern.operands.size(), 3U);
}

TEST(ParserSnapshotTest, RetainsGuardExpressionAndRecoversFromMissingParentheses) {
    const SourceFile source("guards.stl", R"(
fn main() {
    match (value) {
        Some(item) if item => {}
        Some(item) if (item > 1) => {}
        _ => {}
    }
}
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_EQ(parsed.diagnostics.size(), 1U);
    EXPECT_EQ(parsed.diagnostics.front().message, "expected '('");
    const auto &arms = parsed.module.functions.at(0).body.at(0).arms;
    ASSERT_EQ(arms.size(), 2U);
    ASSERT_TRUE(arms[0].guard);
    const auto &guard = parsed.module.expressions.at(*arms[0].guard);
    EXPECT_EQ(guard.kind, ast::ExprKind::Binary);
    EXPECT_EQ(source.text().substr(guard.span.start, guard.span.end - guard.span.start),
              "item > 1");
    EXPECT_FALSE(arms[1].guard);
}

TEST(ParserSnapshotTest, PreservesCompleteDeclarationSubnodeSpans) {
    const SourceFile source("declarations.stl", R"(
import app.data.{Record as Entry, Cursor}
@abi(C)
extern "C" fn read<T: Display + Clone>(count: Int = 2) -> Int;
fn main() { const increment = (amount: Int) => amount + 1 }
)");
    const auto lexed = Lexer(source).scan();
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    const auto text = [&](ast::SourceSpan span) {
        return source.text().substr(span.start, span.end - span.start);
    };
    EXPECT_EQ(text(parsed.module.imports.at(0).members.at(0).span), "Record as Entry");
    const auto &foreign = parsed.module.functions.at(0);
    EXPECT_FALSE(foreign.hasBody);
    ASSERT_TRUE(foreign.foreignAbi);
    EXPECT_EQ(text(foreign.foreignAbi->span), "\"C\"");
    EXPECT_EQ(text(foreign.modifiers.attributes.at(0).span), "@abi(C)");
    EXPECT_EQ(text(foreign.generics.at(0).span), "T: Display + Clone");
    EXPECT_EQ(text(foreign.params.at(0).span), "count: Int = 2");
    const auto id = *parsed.module.functions.at(1).body.at(0).value;
    EXPECT_EQ(text(parsed.module.expressions.at(id).lambdaParameters.at(0).span), "amount: Int");
}

} // namespace
