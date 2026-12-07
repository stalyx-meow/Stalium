#include "semantic/variance.hpp"
#include "stalium/lexer/lexer.hpp"
#include "stalium/parser/parser.hpp"

#include <algorithm>
#include <gtest/gtest.h>
#include <span>
#include <string_view>
#include <vector>

namespace {

using stalium::diagnostics::Diagnostic;
using stalium::diagnostics::SourceFile;
using stalium::lexer::Lexer;

TEST(VarianceTest, ChecksFunctionPolarityAndInvariantStorage) {
    const SourceFile source("variance.stl", R"(interface Combined<out A, in B> {
    fn read() -> Option<A>
    fn write(value: B)
    fn visit(callback: (A) -> B)
    fn shadow<A>(value: A)
    const visible: A = create()
    fn invalidInput(value: A)
    fn invalidOutput() -> B
    fn exposeArray() -> A[]
}
class Container<out T> {
    value: T
    init(ignored: T) {}
})");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.nominals.size(), 2U);

    std::vector<Diagnostic> diagnostics;
    for (const auto &nominal : parsed.module.nominals) {
        stalium::semantic::validate_variance(nominal, diagnostics, 3);
    }
    ASSERT_EQ(diagnostics.size(), 4U);
    for (const auto &diagnostic : diagnostics) {
        EXPECT_EQ(diagnostic.source, 3U);
        EXPECT_EQ(diagnostic.severity, stalium::diagnostics::Severity::Error);
    }
    const auto expected = {
        std::string_view("covariant parameter 'A' cannot occur in an input position"),
        std::string_view("contravariant parameter 'B' cannot occur in an output position"),
        std::string_view("covariant parameter 'A' cannot occur in an invariant position"),
        std::string_view("covariant parameter 'T' cannot occur in an invariant position"),
    };
    std::vector<std::string_view> messages;
    for (const auto &diagnostic : diagnostics) {
        messages.push_back(diagnostic.message);
    }
    EXPECT_EQ(messages, std::vector<std::string_view>(expected));
    EXPECT_EQ(source.position_at(diagnostics.front().span.start).line, 7U);
}

TEST(VarianceTest, ComposesResolvedGenericVariance) {
    const SourceFile source("variance.stl", R"(interface Source<out T> {}
interface Sink<in T> {}
interface Combined<out T> : Source<T> {
    fn attach(output: Sink<T>)
    fn invalid() -> Sink<T>
})");
    const auto lexed = Lexer(source).scan();
    ASSERT_TRUE(lexed.diagnostics.empty());
    const auto parsed = stalium::parser::parse(source, lexed.tokens);
    ASSERT_TRUE(parsed.diagnostics.empty());
    ASSERT_EQ(parsed.module.nominals.size(), 3U);

    const auto resolve =
        [&](const stalium::ast::Name &name) -> std::span<const stalium::ast::GenericParameter> {
        const auto definition = std::ranges::find_if(
            parsed.module.nominals, [&](const auto &node) { return node.name.text == name.text; });
        if (definition == parsed.module.nominals.end()) {
            return {};
        }
        return definition->generics;
    };
    std::vector<Diagnostic> diagnostics;
    stalium::semantic::validate_variance(parsed.module.nominals.back(), diagnostics, 0, resolve);
    ASSERT_EQ(diagnostics.size(), 1U);
    EXPECT_EQ(diagnostics.front().message,
              "covariant parameter 'T' cannot occur in an input position");
    EXPECT_EQ(source.position_at(diagnostics.front().span.start).line, 5U);
}

} // namespace
