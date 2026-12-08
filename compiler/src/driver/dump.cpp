#include "dump.hpp"

#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>

namespace stalium::driver {
namespace {

using hir::Id;
using hir::Type;

std::string_view kind_name(hir::ExprKind kind) {
    switch (kind) {
    case hir::ExprKind::Integer:
        return "integer";
    case hir::ExprKind::Float:
        return "float";
    case hir::ExprKind::String:
        return "string";
    case hir::ExprKind::Boolean:
        return "boolean";
    case hir::ExprKind::Character:
        return "character";
    case hir::ExprKind::Load:
        return "load";
    case hir::ExprKind::Unary:
        return "unary";
    case hir::ExprKind::Binary:
        return "binary";
    case hir::ExprKind::Conditional:
        return "conditional";
    case hir::ExprKind::TypeTest:
        return "type-test";
    case hir::ExprKind::ForeignCall:
        return "foreign-call";
    case hir::ExprKind::Call:
        return "call";
    case hir::ExprKind::Lambda:
        return "lambda";
    case hir::ExprKind::FunctionReference:
        return "function-reference";
    case hir::ExprKind::ConvertFunction:
        return "convert-function";
    case hir::ExprKind::IndirectCall:
        return "indirect-call";
    case hir::ExprKind::Concurrency:
        return "concurrency";
    case hir::ExprKind::Await:
        return "await";
    case hir::ExprKind::ArrayLiteral:
        return "array-literal";
    case hir::ExprKind::Null:
        return "null";
    case hir::ExprKind::Empty:
        return "empty";
    case hir::ExprKind::UnwrapNullable:
        return "unwrap-nullable";
    case hir::ExprKind::LiftNullable:
        return "lift-nullable";
    case hir::ExprKind::Coalesce:
        return "coalesce";
    case hir::ExprKind::SafeMember:
        return "safe-member";
    case hir::ExprKind::Field:
        return "field";
    case hir::ExprKind::AssignField:
        return "assign-field";
    case hir::ExprKind::UpcastReference:
        return "upcast-reference";
    case hir::ExprKind::MethodCall:
        return "method-call";
    case hir::ExprKind::ConstructClass:
        return "construct-class";
    case hir::ExprKind::InitializeClass:
        return "initialize-class";
    case hir::ExprKind::EnumCase:
        return "enum-case";
    case hir::ExprKind::EnumTag:
        return "enum-tag";
    case hir::ExprKind::EnumPayload:
        return "enum-payload";
    case hir::ExprKind::ConvertDistinct:
        return "convert-distinct";
    case hir::ExprKind::MakeSome:
        return "make-some";
    case hir::ExprKind::MakeNone:
        return "make-none";
    case hir::ExprKind::MakeOk:
        return "make-ok";
    case hir::ExprKind::MakeErr:
        return "make-err";
    case hir::ExprKind::VariantTag:
        return "variant-tag";
    case hir::ExprKind::VariantValue:
        return "variant-value";
    case hir::ExprKind::VariantError:
        return "variant-error";
    case hir::ExprKind::PropagateResult:
        return "propagate-result";
    case hir::ExprKind::MapLiteral:
        return "map-literal";
    case hir::ExprKind::SetLiteral:
        return "set-literal";
    case hir::ExprKind::MapLookup:
        return "map-lookup";
    case hir::ExprKind::Contains:
        return "contains";
    case hir::ExprKind::CollectionLength:
        return "collection-length";
    case hir::ExprKind::Index:
        return "index";
    case hir::ExprKind::AssignIndex:
        return "assign-index";
    case hir::ExprKind::ArrayLength:
        return "array-length";
    case hir::ExprKind::Print:
        return "print";
    }
    return "unknown";
}

std::string_view kind_name(ast::StmtKind kind) {
    switch (kind) {
    case ast::StmtKind::Bind:
        return "bind";
    case ast::StmtKind::Assign:
        return "assign";
    case ast::StmtKind::Return:
        return "return";
    case ast::StmtKind::Expression:
        return "expression";
    case ast::StmtKind::If:
        return "if";
    case ast::StmtKind::While:
        return "while";
    case ast::StmtKind::For:
        return "for";
    case ast::StmtKind::Match:
        return "match";
    case ast::StmtKind::Loop:
        return "loop";
    case ast::StmtKind::Break:
        return "break";
    case ast::StmtKind::Continue:
        return "continue";
    case ast::StmtKind::Block:
        return "block";
    case ast::StmtKind::Defer:
        return "defer";
    case ast::StmtKind::Unsafe:
        return "unsafe";
    case ast::StmtKind::Try:
        return "try";
    case ast::StmtKind::Throw:
        return "throw";
    }
    return "unknown";
}

template <class Module> std::string_view type_name(const Module &module, Type type) {
    if (const auto *structural = module.types.find(type)) {
        return structural->name;
    }
    if (const auto nominal = hir::nominal_id(type)) {
        return module.nominalTypes.at(*nominal).name;
    }
    return hir::type_name(type);
}

void span(std::ostream &out, ast::SourceSpan source) {
    out << " @" << source.start << ".." << source.end;
}

void operand(std::ostream &out, std::optional<Id> id) {
    if (id) {
        out << " %" << *id;
    }
}

template <class Module> void expressions(std::ostream &out, const Module &module) {
    for (Id id = 0; id < module.expressions.size(); ++id) {
        const auto &expr = module.expressions[id];
        out << '%' << id << " = " << kind_name(expr.kind) << " : " << type_name(module, expr.type);
        for (const auto value : expr.operands) {
            operand(out, value);
        }
        if (!expr.text.empty()) {
            out << ' ' << std::quoted(expr.text);
        }
        if (expr.kind == hir::ExprKind::Float) {
            out << " value=" << expr.floating;
        } else {
            out << " integer=" << expr.integer << " target=" << expr.target;
        }
        if (expr.typeOperand) {
            out << " tested-type=" << type_name(module, *expr.typeOperand);
        }
        for (const auto argument : expr.typeArguments) {
            out << " type-arg=" << type_name(module, argument);
        }
        for (const auto &target : expr.dispatchTargets) {
            out << " dispatch=" << type_name(module, target.receiver) << ':' << target.function;
        }
        out << " source=" << expr.source;
        span(out, expr.span);
        out << '\n';
    }
}

template <class Module>
void signature(std::ostream &out, const Module &module, Id id, const hir::Function &function) {
    out << "fn @" << id << ' ';
    if (function.asynchronous) {
        out << "async ";
    }
    out << function.name;
    if (!function.genericParameters.empty()) {
        out << '<';
        for (Id index = 0; index < function.genericParameters.size(); ++index) {
            out << (index == 0 ? "" : ", ") << type_name(module, function.genericParameters[index]);
        }
        out << '>';
    }
    out << '(';
    for (Id index = 0; index < function.params.size(); ++index) {
        out << (index == 0 ? "" : ", ") << type_name(module, function.params[index]);
    }
    out << ") -> " << type_name(module, function.result) << " source=" << function.source;
    span(out, function.span);
    out << '\n';
    for (Id index = 0; index < function.locals.size(); ++index) {
        out << "  local $" << index << " : " << type_name(module, function.locals[index]) << '\n';
    }
}

void statements(std::ostream &out, const std::vector<hir::Stmt> &body, const std::string &indent) {
    for (const auto &stmt : body) {
        out << indent << kind_name(stmt.kind);
        operand(out, stmt.value);
        if (stmt.assignmentTarget) {
            out << " -> %" << *stmt.assignmentTarget;
        } else if (stmt.kind == ast::StmtKind::Bind || stmt.kind == ast::StmtKind::Assign ||
                   stmt.kind == ast::StmtKind::For) {
            out << " -> $" << stmt.local;
        }
        span(out, stmt.span);
        out << '\n';
        const auto nested = indent + "  ";
        statements(out, stmt.body, nested);
        if (!stmt.alternative.empty()) {
            out << indent << "else\n";
            statements(out, stmt.alternative, nested);
        }
        for (const auto &arm : stmt.arms) {
            out << nested << "arm";
            operand(out, arm.condition);
            if (arm.guard) {
                out << " if";
                operand(out, arm.guard);
            }
            span(out, arm.span);
            out << '\n';
            statements(out, arm.bindings, nested + "  ");
            statements(out, arm.body, nested + "  ");
        }
    }
}

void terminator(std::ostream &out, const mir::Terminator &term) {
    out << "    ";
    switch (term.flow) {
    case mir::Flow::Return:
        out << "return";
        operand(out, term.value);
        break;
    case mir::Flow::Jump:
        out << "jump bb" << term.next;
        break;
    case mir::Flow::Branch:
        out << "branch";
        operand(out, term.value);
        out << " bb" << term.next << " bb" << term.alternative;
        break;
    case mir::Flow::Unreachable:
        out << "unreachable";
        break;
    }
    span(out, term.span);
    out << '\n';
}

template <class Module>
void prelude(std::ostream &out, std::string_view phase, const Module &module) {
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10) << phase << " module\n";
    for (Id id = 0; id < module.nominalTypes.size(); ++id) {
        const auto &nominal = module.nominalTypes[id];
        out << "type @" << id << ' ' << nominal.name << " source=" << nominal.source;
        if (nominal.underlying) {
            out << " : " << type_name(module, *nominal.underlying);
        }
        out << '\n';
        for (const auto &item : nominal.cases) {
            out << "  case " << item.name << " tag=" << item.tag;
            for (const auto field : item.payload) {
                out << " payload=" << type_name(module, field);
            }
            out << '\n';
        }
    }
    expressions(out, module);
}

} // namespace

void dump_hir(std::ostream &output, const hir::Module &module) {
    std::ostringstream out;
    prelude(out, "hir", module);
    for (Id id = 0; id < module.functions.size(); ++id) {
        const auto &function = module.functions[id];
        signature(out, module, id, function);
        statements(out, function.body, "  ");
    }
    output << out.str();
}

void dump_mir(std::ostream &output, const mir::Module &module) {
    std::ostringstream out;
    prelude(out, "mir", module);
    for (Id id = 0; id < module.functions.size(); ++id) {
        const auto &function = module.functions[id];
        signature(out, module, id, function.signature);
        for (Id block = 0; block < function.blocks.size(); ++block) {
            out << "  bb" << block << ":\n";
            const auto &basicBlock = function.blocks[block];
            for (const auto &instruction : basicBlock.instructions) {
                out << "    "
                    << (instruction.operation == mir::Operation::Store ? "store" : "eval");
                operand(out, instruction.expression);
                if (instruction.operation == mir::Operation::Store) {
                    out << " -> $" << instruction.local;
                }
                span(out, instruction.span);
                out << '\n';
            }
            terminator(out, basicBlock.terminator.value());
        }
    }
    output << out.str();
}

} // namespace stalium::driver
