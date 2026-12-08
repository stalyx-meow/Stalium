#include "stalium/parser/parser.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace stalium::parser {
namespace {

using namespace ast;
using lexer::TokenKind;

struct ParseError {};

constexpr int rangePrecedence = 1;
constexpr int conditionalPrecedence = 0;
constexpr int equalityPrecedence = 8;
constexpr int comparisonPrecedence = 9;
constexpr int conversionPrecedence = 13;
constexpr int powerPrecedence = 14;

bool is_assignment(std::string_view op) {
    return op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
           op == "?"
                 "?=";
}

int precedence(std::string_view op) {
    if (op == ".." || op == "..=") {
        return rangePrecedence;
    }
    if (op == "??") {
        return 2;
    }
    if (op == "||") {
        return 3;
    }
    if (op == "&&") {
        return 4;
    }
    if (op == "|") {
        return 5;
    }
    if (op == "^") {
        return 6;
    }
    if (op == "&") {
        return 7;
    }
    if (op == "==" || op == "!=") {
        return equalityPrecedence;
    }
    if (op == "<" || op == "<=" || op == ">" || op == ">=" || op == "is") {
        return comparisonPrecedence;
    }
    if (op == "<<" || op == ">>") {
        return 10;
    }
    if (op == "+" || op == "-") {
        return 11;
    }
    if (op == "*" || op == "/" || op == "%") {
        return 12;
    }
    if (op == "**") {
        return powerPrecedence;
    }
    return -1;
}

class Parser {
  public:
    Parser(const diagnostics::SourceFile &source, std::span<const lexer::Token> tokens)
        : source_(source), tokens_(tokens) {}

    Result run() {
        while (!done()) {
            try {
                declaration();
            } catch (const ParseError &) {
                // Top-level declarations are the recovery boundary.
                while (!done() && (braceDepth_ != 0 || !declaration_start())) {
                    (void)take();
                }
            }
        }
        return std::move(result_);
    }

  private:
    const lexer::Token &current() const {
        return remainder_ ? *remainder_ : tokens_[index_];
    }

    bool done() const {
        return current().kind == TokenKind::EndOfFile;
    }

    bool at(std::string_view spelling) const {
        return current().lexeme == spelling;
    }

    bool ahead(std::string_view spelling) const {
        const auto next = index_ + (remainder_ ? 0 : 1);
        return next < tokens_.size() && tokens_[next].lexeme == spelling;
    }

    Name take() {
        Name node{current().lexeme, current().span};
        if (remainder_) {
            remainder_.reset();
        } else {
            ++index_;
        }
        if (node.text == "{") {
            ++braceDepth_;
        } else if (node.text == "}" && braceDepth_ != 0) {
            --braceDepth_;
        }
        lastEnd_ = node.span.end;
        return node;
    }

    bool match(std::string_view spelling) {
        if (!at(spelling)) {
            return false;
        }
        (void)take();
        return true;
    }

    [[noreturn]] void fail(std::string message) {
        result_.diagnostics.push_back(
            {diagnostics::Severity::Error, std::move(message), current().span});
        throw ParseError{};
    }

    Name require(std::string_view spelling) {
        if (!at(spelling)) {
            fail("expected '" + std::string(spelling) + "'");
        }
        return take();
    }

    Name name() {
        if (current().kind != TokenKind::Identifier) {
            fail("expected an identifier");
        }
        return take();
    }

    bool after_line_break() const {
        return lastEnd_.has_value() &&
               source_.position_at(*lastEnd_).line < source_.position_at(current().span.start).line;
    }

    void declaration_end() {
        if (!match(";") && !done() && !at("}") && !after_line_break()) {
            fail("expected a line break or ';' after declaration");
        }
    }

    bool modifier() const {
        return at("public") || at("private") || at("protected") || at("static") || at("async") ||
               at("extern");
    }

    bool declaration_start() const {
        return modifier() || at("@") || at("module") || at("import") || at("use") || at("fn") ||
               at("class") || at("interface") || at("enum") || at("const") ||
               (current().kind == TokenKind::Identifier && ahead(":"));
    }

    Modifiers modifiers() {
        Modifiers result;
        while (modifier() || at("@")) {
            if (!at("@")) {
                auto keyword = take();
                if (std::ranges::any_of(result.keywords, [&keyword](const auto &previous) {
                        return previous.text == keyword.text;
                    })) {
                    fail("duplicate declaration modifier");
                }
                result.keywords.push_back(std::move(keyword));
                continue;
            }
            const auto start = require("@").span.start;
            auto attributeName = name();
            std::vector<ExprId> args;
            if (match("(")) {
                args = arguments(")", 1);
                require(")");
            }
            result.attributes.push_back(
                {std::move(attributeName), std::move(args), {start, *lastEnd_}});
        }
        return result;
    }

    std::optional<Name> optional_abi(const Modifiers &options) {
        if (current().kind == TokenKind::StringLiteral &&
            std::ranges::any_of(options.keywords,
                                [](const auto &item) { return item.text == "extern"; })) {
            return take();
        }
        return std::nullopt;
    }

    void declaration() {
        const auto start = current().span.start;
        if (match("module")) {
            if (result_.module.moduleName) {
                fail("only one module declaration is allowed per file");
            }
            auto path = dotted_path();
            declaration_end();
            result_.module.moduleName = ModuleName{std::move(path), {start, *lastEnd_}};
            return;
        }
        if (match("import")) {
            result_.module.imports.push_back(import_declaration(start));
            return;
        }

        auto options = modifiers();
        auto abi = optional_abi(options);
        if (at("fn")) {
            const bool external = std::ranges::any_of(
                options.keywords, [](const auto &item) { return item.text == "extern"; });
            result_.module.functions.push_back(
                function(start, std::move(options), external, std::move(abi)));
        } else if (abi) {
            fail("expected 'fn' after the foreign ABI");
        } else if (at("use")) {
            result_.module.aliases.push_back(type_alias(start, std::move(options)));
        } else if (at("class") || at("interface") || at("enum")) {
            result_.module.nominals.push_back(nominal(start, std::move(options)));
        } else if (at("const") || (current().kind == TokenKind::Identifier && ahead(":"))) {
            result_.module.globals.push_back(field(start, std::move(options), true));
        } else {
            fail("expected a top-level declaration");
        }
    }

    std::vector<Name> dotted_path() {
        std::vector<Name> path;
        path.push_back(name());
        while (at(".") && !ahead("{")) {
            require(".");
            path.push_back(name());
        }
        return path;
    }

    Import import_declaration(std::size_t start) {
        Import result{.path = dotted_path()};
        if (match(".")) {
            require("{");
            do {
                ImportMember member{.name = name()};
                if (match("as")) {
                    member.alias = name();
                }
                member.span = {member.name.span.start, *lastEnd_};
                result.members.push_back(std::move(member));
            } while (match(",") && !at("}"));
            require("}");
        } else if (match("as")) {
            result.alias = name();
        }
        declaration_end();
        result.span = {start, *lastEnd_};
        return result;
    }

    bool at_type_close() const {
        return at(">") || at(">>") || at(">=");
    }

    void close_type_arguments() {
        if (match(">")) {
            return;
        }
        if (!at(">>") && !at(">=")) {
            fail("expected '>' to close type arguments");
        }
        const auto token = take();
        const auto midpoint = token.span.start + 1;
        remainder_ =
            lexer::Token{TokenKind::Operator, token.text.substr(1), {midpoint, token.span.end}};
        lastEnd_ = midpoint;
    }

    void type_node() {
        if (++typeNodes_ > 256) {
            fail("compound type exceeds syntax limit");
        }
    }

    Name qualified_type_name() {
        auto result = name();
        while (at(".") && !after_line_break()) {
            require(".");
            const auto segment = name();
            result.text += "." + segment.text;
            result.span.end = segment.span.end;
        }
        return result;
    }

    std::vector<TypeSyntax> type_arguments(unsigned depth) {
        require("<");
        std::vector<TypeSyntax> parts;
        do {
            parts.push_back(type(depth + 1));
        } while (match(",") && !at_type_close());
        close_type_arguments();
        return parts;
    }

    std::vector<TypeSyntax> expression_type_arguments(unsigned depth) {
        const auto start = index_;
        const auto end = lastEnd_;
        const auto fragment = remainder_;
        const auto nodes = typeNodes_;
        const auto diagnostics = result_.diagnostics.size();
        try {
            return type_arguments(depth);
        } catch (const ParseError &) {
            index_ = start;
            lastEnd_ = end;
            remainder_ = fragment;
            typeNodes_ = nodes;
            result_.diagnostics.resize(diagnostics);
            return {};
        }
    }

    TypeSyntax type(unsigned depth = 0, bool expressionOperand = false) {
        if (depth == 0) {
            typeNodes_ = 0;
        }
        if (depth >= 64) {
            fail("type nesting limit exceeded");
        }
        type_node();
        const auto start = current().span.start;
        const bool asynchronous = match("async");
        TypeSyntax node{.form = TypeForm::Named, .span = {start, start}};
        if (asynchronous || at("(")) {
            require("(");
            if (!at(")")) {
                do {
                    node.parts.push_back(type(depth + 1));
                } while (match(",") && !at(")"));
            }
            require(")");
            if (!asynchronous && node.parts.size() == 1 && !at("->")) {
                auto grouped = std::move(node.parts.front());
                node = std::move(grouped);
                node.span.start = start;
            } else {
                require("->");
                node.parts.push_back(type(depth + 1, expressionOperand));
                node.form = TypeForm::Function;
                node.asynchronous = asynchronous;
            }
        } else {
            node.name = qualified_type_name();
            if (at("<") && (!expressionOperand || !after_line_break())) {
                if (!expressionOperand) {
                    node.parts = type_arguments(depth);
                } else if (current().span.start == *lastEnd_) {
                    node.parts = expression_type_arguments(depth);
                }
            }
        }
        node.span.end = *lastEnd_;
        while (!after_line_break() && (at("?") || at("["))) {
            if (expressionOperand &&
                ((at("?") && current().span.start != *lastEnd_) || (at("[") && !ahead("]")))) {
                break;
            }
            type_node();
            const auto suffix = take();
            const bool array = suffix.text == "[";
            if (array) {
                require("]");
            }
            TypeSyntax wrapper{.form = array ? TypeForm::Named : TypeForm::Nullable,
                               .name = array ? Name{"Array", suffix.span} : suffix,
                               .span = {start, *lastEnd_}};
            wrapper.parts.push_back(std::move(node));
            node = std::move(wrapper);
        }
        return node;
    }

    std::vector<GenericParameter> generics(bool allowVariance = false) {
        std::vector<GenericParameter> result;
        if (match("<")) {
            do {
                GenericParameter parameter{};
                const auto start = current().span.start;
                const auto next = index_ + (remainder_ ? 0U : 1U);
                if ((at("in") || at("out")) && next < tokens_.size() &&
                    tokens_[next].kind == TokenKind::Identifier) {
                    if (!allowVariance) {
                        fail("variance is only allowed on class and interface parameters");
                    }
                    const auto annotation = take();
                    parameter.variance =
                        annotation.text == "out" ? Variance::Covariant : Variance::Contravariant;
                    parameter.varianceSpan = annotation.span;
                }
                parameter.name = name();
                parameter.bounds = type_bounds();
                parameter.span = {start, *lastEnd_};
                result.push_back(std::move(parameter));
            } while (match(",") && !at_type_close());
            close_type_arguments();
        }
        return result;
    }

    std::vector<TypeSyntax> type_bounds() {
        std::vector<TypeSyntax> result;
        if (match(":")) {
            do {
                result.push_back(type());
            } while (match("+"));
        }
        return result;
    }

    TypeAlias type_alias(std::size_t start, Modifiers options) {
        require("use");
        const auto distinct = match("distinct");
        return finish_type_alias(start, std::move(options), distinct, name());
    }

    TypeAlias finish_type_alias(std::size_t start, Modifiers options, bool distinct,
                                Name aliasName) {
        require("=");
        auto target = type();
        declaration_end();
        return {std::move(aliasName),
                std::move(target),
                {start, *lastEnd_},
                distinct,
                std::move(options)};
    }

    Function function(std::size_t start, Modifiers options, bool signatureOnly = false,
                      std::optional<Name> abi = std::nullopt, bool constructor = false) {
        auto functionName = constructor ? require("init") : function_name();
        Function node{.name = std::move(functionName),
                      .span = {start, start},
                      .modifiers = std::move(options),
                      .foreignAbi = std::move(abi)};
        if (!constructor) {
            node.generics = generics();
        }
        require("(");
        if (!at(")")) {
            do {
                auto paramName = name();
                require(":");
                Parameter param{std::move(paramName), type(), std::nullopt};
                if (match("=")) {
                    param.defaultValue = expression();
                }
                param.span = {param.name.span.start, *lastEnd_};
                node.params.push_back(std::move(param));
            } while (match(",") && !at(")"));
        }
        require(")");
        if (!constructor && match("->")) {
            node.result = type();
        }
        if (at("{") || !signatureOnly) {
            node.body = block();
            node.hasBody = true;
        } else {
            declaration_end();
        }
        node.span.end = *lastEnd_;
        return node;
    }

    Name function_name() {
        require("fn");
        return name();
    }

    Field field(std::size_t start, Modifiers options, bool requireInitializer) {
        Field node{
            .span = {start, start}, .modifiers = std::move(options), .constant = match("const")};
        node.name = name();
        if (match(":")) {
            node.type = type();
        }
        if (match("=")) {
            node.initializer = expression();
        } else if (requireInitializer || !node.type || node.constant) {
            fail("expected a field initializer");
        }
        declaration_end();
        node.span.end = *lastEnd_;
        return node;
    }

    EnumCase enum_case() {
        EnumCase node{.name = name()};
        if (match("(")) {
            if (!at(")")) {
                do {
                    node.payload.push_back(type());
                } while (match(",") && !at(")"));
            }
            require(")");
        }
        if (match("=")) {
            node.tag = expression();
        }
        node.span = {node.name.span.start, *lastEnd_};
        if (!match(",") && !at("}") && !after_line_break()) {
            fail("expected ',' or a line break after enum case");
        }
        return node;
    }

    void nominal_use(Nominal &node, std::size_t start, Modifiers options) {
        require("use");
        const auto distinct = match("distinct");
        auto memberName = name();
        if (node.kind != NominalKind::Interface || distinct || at("=")) {
            node.aliases.push_back(
                finish_type_alias(start, std::move(options), distinct, std::move(memberName)));
            return;
        }
        auto bounds = type_bounds();
        declaration_end();
        node.associatedTypes.push_back(
            {std::move(memberName), {start, *lastEnd_}, std::move(options), std::move(bounds)});
    }

    void nominal_member(Nominal &node, std::size_t start) {
        auto options = modifiers();
        if (at("fn")) {
            node.methods.push_back(
                function(start, std::move(options), node.kind == NominalKind::Interface));
        } else if (at("init") && node.kind == NominalKind::Class) {
            node.constructors.push_back(
                function(start, std::move(options), false, std::nullopt, true));
        } else if (at("use")) {
            nominal_use(node, start, std::move(options));
        } else if (node.kind == NominalKind::Enum) {
            if (!options.keywords.empty() || !options.attributes.empty()) {
                fail("enum case does not accept declaration modifiers");
            }
            node.cases.push_back(enum_case());
        } else {
            node.fields.push_back(field(start, std::move(options), false));
        }
    }

    Nominal nominal(std::size_t start, Modifiers options) {
        const auto keyword = take();
        const auto kind = keyword.text == "class"       ? NominalKind::Class
                          : keyword.text == "interface" ? NominalKind::Interface
                                                        : NominalKind::Enum;
        Nominal node{
            .kind = kind, .name = name(), .span = {start, start}, .modifiers = std::move(options)};
        node.generics = generics(kind != NominalKind::Enum);
        if (match(":")) {
            do {
                node.bases.push_back(type());
            } while (match(","));
        }
        require("{");
        const auto ownDepth = braceDepth_;
        while (!at("}") && !done()) {
            const auto memberStart = current().span.start;
            try {
                nominal_member(node, memberStart);
            } catch (const ParseError &) {
                recover_statement(ownDepth, memberStart, kind == NominalKind::Enum);
            }
        }
        require("}");
        node.span.end = *lastEnd_;
        return node;
    }

    std::vector<Stmt> block(unsigned depth = 0) {
        if (depth >= 256) {
            fail("block nesting limit exceeded");
        }
        require("{");
        const auto ownDepth = braceDepth_;
        std::vector<Stmt> body;
        while (!at("}")) {
            if (done()) {
                fail("expected '}' before end of file");
            }
            const auto start = current().span.start;
            try {
                body.push_back(statement(depth));
            } catch (const ParseError &) {
                recover_statement(ownDepth, start);
            }
        }
        require("}");
        return body;
    }

    void recover_statement(std::size_t ownDepth, std::size_t failedStart,
                           bool commaBoundary = false) {
        while (!done()) {
            if (braceDepth_ == ownDepth) {
                if (at("}") || match(";") || (commaBoundary && match(","))) {
                    return;
                }
                if (current().span.start != failedStart && after_line_break()) {
                    return;
                }
            }
            (void)take();
        }
    }

    Stmt statement(unsigned depth) {
        if (depth >= 256) {
            fail("statement nesting limit exceeded");
        }
        const auto start = current().span.start;
        Stmt node{.kind = StmtKind::Expression, .span = {start, start}};
        if (match("if")) {
            node.kind = StmtKind::If;
            require("(");
            node.value = expression();
            require(")");
            node.body = block(depth + 1);
            if (match("else")) {
                if (at("if")) {
                    node.alternative.push_back(statement(depth + 1));
                } else {
                    node.alternative = block(depth + 1);
                }
            }
        } else if (match("while")) {
            node.kind = StmtKind::While;
            require("(");
            node.value = expression();
            require(")");
            node.body = block(depth + 1);
        } else if (match("for")) {
            node.kind = StmtKind::For;
            require("(");
            node.name = name();
            require("in");
            node.value = expression();
            require(")");
            node.body = block(depth + 1);
        } else if (match("match")) {
            node.kind = StmtKind::Match;
            require("(");
            node.value = expression();
            require(")");
            require("{");
            const auto ownDepth = braceDepth_;
            while (!at("}") && !done()) {
                const auto armStart = current().span.start;
                try {
                    node.arms.push_back(match_arm(depth));
                } catch (const ParseError &) {
                    recover_statement(ownDepth, armStart, true);
                }
            }
            require("}");
        } else if (match("loop")) {
            node.kind = StmtKind::Loop;
            node.body = block(depth + 1);
        } else if (match("unsafe")) {
            node.kind = StmtKind::Unsafe;
            node.body = block(depth + 1);
        } else if (match("try")) {
            node.kind = StmtKind::Try;
            try_statement(node, depth + 1);
        } else if (at("defer") && ahead("{")) {
            (void)take();
            node.kind = StmtKind::Defer;
            node.body = block(depth + 1);
        } else if (at("{")) {
            node.kind = StmtKind::Block;
            node.body = block(depth + 1);
        } else {
            simple_statement(node);
            if (!match(";") && !at("}") && !done() && !after_line_break()) {
                fail("expected a line break, ';', or '}' after statement");
            }
        }
        node.span.end = *lastEnd_;
        return node;
    }

    void try_statement(Stmt &node, unsigned depth) {
        node.body = block(depth);
        bool catchesAll = false;
        while (at("catch")) {
            if (catchesAll) {
                fail("catch cannot follow a catch-all clause");
            }
            const auto start = take().span.start;
            CatchClause clause{.span = {start, start}};
            catchesAll = at("{");
            if (!catchesAll) {
                require("(");
                clause.name = name();
                require(":");
                clause.type = type();
                require(")");
            }
            clause.body = block(depth);
            clause.span.end = *lastEnd_;
            node.catches.push_back(std::move(clause));
        }
        if (at("finally")) {
            const auto start = take().span.start;
            node.alternative = block(depth);
            node.finallySpan = SourceSpan{start, *lastEnd_};
        } else if (node.catches.empty()) {
            fail("try requires a catch or finally");
        }
    }

    MatchArm match_arm(unsigned depth) {
        const auto start = current().span.start;
        const auto pattern = match_pattern(0);
        std::optional<ExprId> guard;
        if (match("if")) {
            require("(");
            guard = expression();
            require(")");
        }
        require("=>");
        std::vector<Stmt> body;
        if (at("{")) {
            body = block(depth + 1);
            (void)match(",");
        } else {
            const auto bodyStart = current().span.start;
            Stmt single{.kind = StmtKind::Expression, .span = {bodyStart, bodyStart}};
            simple_statement(single);
            single.span.end = *lastEnd_;
            body.push_back(std::move(single));
            if (!match(",") && !match(";") && !at("}") && !after_line_break()) {
                fail("expected a line break, ',', ';', or '}' after match arm");
            }
        }
        return {.pattern = pattern,
                .span = {start, *lastEnd_},
                .guard = guard,
                .body = std::move(body)};
    }

    ExprId match_pattern(unsigned depth) {
        if (depth >= 256) {
            fail("pattern nesting limit exceeded");
        }
        const auto start = current().span.start;
        if (match("(")) {
            const auto inner = match_pattern(depth + 1);
            const auto end = require(")").span.end;
            result_.module.expressions[inner].span = {start, end};
            return inner;
        }
        if (at("-") || at("+")) {
            auto sign = take();
            if (current().kind != TokenKind::IntegerLiteral &&
                current().kind != TokenKind::FloatLiteral) {
                fail("expected a numeric literal after the pattern sign");
            }
            const auto literal = atom(depth);
            return add({ExprKind::Unary,
                        {start, result_.module.expressions[literal].span.end},
                        std::move(sign),
                        {literal}});
        }
        if (current().kind != TokenKind::Identifier) {
            if (at("true") || at("false") || at("None") || at("null") ||
                current().kind == TokenKind::IntegerLiteral ||
                current().kind == TokenKind::FloatLiteral ||
                current().kind == TokenKind::StringLiteral ||
                current().kind == TokenKind::CharacterLiteral) {
                return atom(depth);
            }
            fail("expected a match pattern");
        }
        auto identifier = name();
        auto value = add({ExprKind::Name, identifier.span, std::move(identifier), {}});
        while (!after_line_break() && match(".")) {
            auto member = at("None") ? take() : name();
            const auto end = member.span.end;
            value = add({ExprKind::Member, {start, end}, std::move(member), {value}});
        }
        if (after_line_break() || !match("(")) {
            return value;
        }
        std::vector<ExprId> args;
        if (!at(")")) {
            do {
                args.push_back(match_pattern(depth + 1));
            } while (match(",") && !at(")"));
        }
        const auto end = require(")").span.end;
        return call(value, std::move(args), end);
    }

    void simple_statement(Stmt &node) {
        if (match("throw")) {
            node.kind = StmtKind::Throw;
            node.value = expression();
            return;
        }
        if (match("defer")) {
            node.kind = StmtKind::Defer;
            node.value = expression();
            return;
        }
        if (match("break")) {
            node.kind = StmtKind::Break;
            return;
        }
        if (match("continue")) {
            node.kind = StmtKind::Continue;
            return;
        }
        if (match("return")) {
            node.kind = StmtKind::Return;
            if (!at(";") && !at(",") && !at("}") && !done() && !after_line_break()) {
                node.value = expression();
            }
            return;
        }
        if (at("const") || (current().kind == TokenKind::Identifier && ahead(":"))) {
            node.kind = StmtKind::Bind;
            node.constant = match("const");
            node.name = name();
            if (match(":")) {
                node.type = type();
            }
            require("=");
        }
        node.value = expression();
        if (node.kind == StmtKind::Expression && !after_line_break() &&
            is_assignment(current().lexeme)) {
            const auto &left = result_.module.expressions[*node.value];
            if (left.kind == ExprKind::Name) {
                node.name = left.token;
            } else if (left.kind == ExprKind::Index || left.kind == ExprKind::Member ||
                       (left.kind == ExprKind::Unary && left.token.text == "*")) {
                node.target = node.value;
            } else {
                fail("expected a writable assignment target");
            }
            node.kind = StmtKind::Assign;
            node.assignmentOperator = take();
            node.value = expression();
        }
    }

    ExprId add(Expr node) {
        unsigned depth = 1;
        for (const auto operand : node.operands) {
            depth = std::max(depth, expressionDepths_[operand] + 1);
        }
        if (depth > 256) {
            fail("expression tree limit exceeded");
        }
        const auto id = result_.module.expressions.size();
        result_.module.expressions.push_back(std::move(node));
        expressionDepths_.push_back(depth);
        return id;
    }

    ExprId expression(int minimum = conditionalPrecedence, unsigned depth = 0) {
        if (depth >= 256) {
            fail("expression nesting limit exceeded");
        }
        auto left = primary(depth);
        while (!after_line_break()) {
            if (at("?") && minimum == conditionalPrecedence) {
                auto op = take();
                const auto whenTrue = expression(conditionalPrecedence, depth + 1);
                require(":");
                const auto whenFalse = expression(conditionalPrecedence, depth + 1);
                const auto &nodes = result_.module.expressions;
                left = add({ExprKind::Conditional,
                            {nodes[left].span.start, nodes[whenFalse].span.end},
                            std::move(op),
                            {left, whenTrue, whenFalse}});
                continue;
            }
            const auto typeOperator = at("is") ? comparisonPrecedence : conversionPrecedence;
            if ((at("as") || at("is")) && minimum <= typeOperator) {
                const auto op = take();
                auto target = type(0, true);
                const auto start = result_.module.expressions[left].span.start;
                const auto end = target.span.end;
                left = add({.kind = op.text == "is" ? ExprKind::TypeTest : ExprKind::Conversion,
                            .span = {start, end},
                            .token = op,
                            .operands = {left},
                            .conversionType = std::move(target)});
                if (op.text == "is" && !after_line_break() &&
                    precedence(current().lexeme) == comparisonPrecedence) {
                    fail("comparison operators cannot be chained");
                }
                continue;
            }
            const auto priority = precedence(current().lexeme);
            if (priority < minimum) {
                break;
            }
            auto op = take();
            const auto right =
                expression(priority == powerPrecedence ? priority : priority + 1, depth + 1);
            const auto &nodes = result_.module.expressions;
            left = add({ExprKind::Binary,
                        {nodes[left].span.start, nodes[right].span.end},
                        std::move(op),
                        {left, right}});
            if (!after_line_break() && precedence(current().lexeme) == priority) {
                if (priority == rangePrecedence) {
                    fail("range operators cannot be chained");
                }
                if (priority == equalityPrecedence || priority == comparisonPrecedence) {
                    fail("comparison operators cannot be chained");
                }
            }
        }
        return left;
    }

    ExprId primary(unsigned depth) {
        if (at("-") || at("+") || at("!") || at("~") || at("*") || at("await") || at("move")) {
            if (depth >= 255) {
                fail("expression nesting limit exceeded");
            }
            auto op = take();
            const auto child = primary(depth + 1);
            const auto start = op.span.start;
            const auto end = result_.module.expressions[child].span.end;
            return add({ExprKind::Unary, {start, end}, std::move(op), {child}});
        }
        auto value = atom(depth);
        while (!after_line_break()) {
            const auto start = result_.module.expressions[value].span.start;
            if (match("[")) {
                const auto index = expression(conditionalPrecedence, depth + 1);
                const auto end = require("]").span.end;
                value = add({ExprKind::Index, {start, end}, {}, {value, index}});
            } else if (at("?") && current().span.start == *lastEnd_) {
                auto op = take();
                const auto end = op.span.end;
                value = add({ExprKind::Propagate, {start, end}, std::move(op), {value}});
            } else if (at(".") || at("?.")) {
                const auto op = take();
                auto member = name();
                const auto end = member.span.end;
                value = add({op.text == "." ? ExprKind::Member : ExprKind::SafeMember,
                             {start, end},
                             std::move(member),
                             {value}});
            } else if (match("(")) {
                auto args = arguments(")", depth + 1);
                const auto end = require(")").span.end;
                value = call(value, std::move(args), end);
            } else {
                break;
            }
        }
        return value;
    }

    ExprId call(ExprId value, std::vector<ExprId> args, std::size_t end) {
        const auto &callee = result_.module.expressions[value];
        const SourceSpan span{callee.span.start, end};
        if (callee.kind == ExprKind::Name) {
            return add({ExprKind::Call, span, callee.token, std::move(args)});
        }
        args.insert(args.begin(), value);
        return add({ExprKind::Invoke, span, {}, std::move(args)});
    }

    std::vector<ExprId> arguments(std::string_view closing, unsigned depth) {
        std::vector<ExprId> args;
        if (!at(closing)) {
            do {
                args.push_back(expression(conditionalPrecedence, depth));
            } while (match(",") && !at(closing));
        }
        return args;
    }

    ExprId collection(ExprKind kind, Name opener, std::string_view closing, unsigned depth) {
        std::vector<ExprId> values;
        if (!at(closing)) {
            do {
                values.push_back(expression(conditionalPrecedence, depth + 1));
                if (kind == ExprKind::Map) {
                    require(":");
                    values.push_back(expression(conditionalPrecedence, depth + 1));
                }
            } while (match(",") && !at(closing));
        }
        const auto end = require(closing).span.end;
        const auto start = opener.span.start;
        return add({kind, {start, end}, std::move(opener), std::move(values)});
    }

    ExprId atom(unsigned depth) {
        if (at("(")) {
            const auto start = take().span.start;
            if (at(")") || (current().kind == TokenKind::Identifier && ahead(":"))) {
                return lambda(start, depth);
            }
            const auto child = expression(conditionalPrecedence, depth + 1);
            const auto end = require(")").span.end;
            result_.module.expressions[child].span = {start, end};
            return child;
        }
        if (at("[")) {
            return collection(ExprKind::Array, take(), "]", depth);
        }
        if (at("{")) {
            return collection(ExprKind::Map, take(), "}", depth);
        }
        if (at("Set") && ahead("{")) {
            auto opener = take();
            require("{");
            return collection(ExprKind::Set, std::move(opener), "}", depth);
        }
        if (current().kind == TokenKind::IntegerLiteral) {
            return literal(ExprKind::Integer);
        }
        if (current().kind == TokenKind::FloatLiteral) {
            return literal(ExprKind::Float);
        }
        if (current().kind == TokenKind::StringLiteral) {
            return literal(ExprKind::String);
        }
        if (current().kind == TokenKind::CharacterLiteral) {
            return literal(ExprKind::Character);
        }
        if (at("true") || at("false")) {
            return literal(ExprKind::Boolean);
        }
        if (at("null") || at("None")) {
            return literal(ExprKind::Null);
        }
        auto identifier = at("this") || at("super") ? take() : name();
        const auto span = identifier.span;
        return add({ExprKind::Name, span, std::move(identifier), {}});
    }

    ExprId lambda(std::size_t start, unsigned depth) {
        std::vector<LambdaParameter> parameters;
        if (!at(")")) {
            do {
                auto parameter = name();
                require(":");
                const auto start = parameter.span.start;
                auto parameterType = type();
                parameters.push_back(
                    {std::move(parameter), std::move(parameterType), {start, *lastEnd_}});
            } while (match(",") && !at(")"));
        }
        require(")");
        auto arrow = require("=>");
        const auto body = expression(conditionalPrecedence, depth + 1);
        const auto end = result_.module.expressions[body].span.end;
        return add({.kind = ExprKind::Lambda,
                    .span = {start, end},
                    .token = std::move(arrow),
                    .operands = {body},
                    .lambdaParameters = std::move(parameters)});
    }

    ExprId literal(ExprKind kind) {
        auto quoted = current().quoted;
        auto token = take();
        return add({kind, token.span, std::move(token), {}, std::move(quoted)});
    }

    const diagnostics::SourceFile &source_;
    std::span<const lexer::Token> tokens_;
    std::size_t index_{};
    std::optional<lexer::Token> remainder_;
    std::optional<std::size_t> lastEnd_;
    unsigned typeNodes_{};
    std::size_t braceDepth_{};
    Result result_;
    std::vector<unsigned> expressionDepths_;
};

} // namespace

Result parse(const diagnostics::SourceFile &source, std::span<const lexer::Token> tokens) {
    if (tokens.empty() || tokens.back().kind != TokenKind::EndOfFile) {
        return {{},
                {{diagnostics::Severity::Error,
                  "expected complete token stream",
                  {source.text().size(), source.text().size()}}}};
    }
    const auto is_syntax = [](const auto &token) { return token.kind != TokenKind::DocComment; };
    if (std::ranges::all_of(tokens, is_syntax)) {
        return Parser(source, tokens).run();
    }
    std::vector<lexer::Token> significant;
    std::ranges::copy_if(tokens, std::back_inserter(significant), is_syntax);
    return Parser(source, significant).run();
}

} // namespace stalium::parser
