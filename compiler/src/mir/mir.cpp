#include "stalium/mir/mir.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace stalium::mir {
namespace {

using ast::StmtKind;

struct LoopTargets {
    Id repeat;
    Id exit;
};

class Lowerer {
  public:
    Lowerer(hir::Function signature, std::vector<hir::Expr> &expressions)
        : target_{std::move(signature), {}}, expressions_(expressions) {}

    Function lower() {
        if (target_.signature.foreignC) {
            return std::move(target_);
        }
        const auto entry = new_block();
        if (const auto end = lower_body(target_.signature.body, entry, std::nullopt)) {
            terminate(*end, {.flow = Flow::Return, .span = target_.signature.span});
        }
        target_.signature.body.clear();
        return std::move(target_);
    }

  private:
    Id new_block() {
        const auto id = target_.blocks.size();
        target_.blocks.emplace_back();
        return id;
    }

    void terminate(Id id, Terminator flow) {
        target_.blocks[id].terminator = flow;
    }

    Id append(hir::Expr expression) {
        const auto id = expressions_.size();
        expressions_.push_back(std::move(expression));
        return id;
    }

    bool contains_await(Id id) {
        const auto [entry, inserted] = awaits_.try_emplace(id, false);
        if (inserted) {
            const auto &expr = expressions_[id];
            entry->second = expr.kind == hir::ExprKind::Await ||
                            std::ranges::any_of(expr.operands,
                                                [this](Id child) { return contains_await(child); });
        }
        return entry->second;
    }

    Id temporary_local(hir::Type type) {
        const auto slot = target_.signature.locals.size();
        target_.signature.locals.push_back(type);
        return slot;
    }

    Id load(Id local, const hir::Expr &source) {
        return append({.kind = hir::ExprKind::Load,
                       .type = target_.signature.locals[local],
                       .span = source.span,
                       .target = local,
                       .source = source.source});
    }

    Id spill(Id value, Id block) {
        const auto source = expressions_[value];
        const auto slot = temporary_local(source.type);
        target_.blocks[block].instructions.push_back({Operation::Store, value, slot, source.span});
        return load(slot, source);
    }

    // Split expression evaluation only where it can suspend. Values evaluated before a
    // later await live in MIR locals, and lazy operands remain behind CFG branches.
    Id lower_expression(Id id, Id &block) {
        using hir::ExprKind;
        if (!target_.signature.asynchronous || !contains_await(id)) {
            return id;
        }
        auto expr = expressions_[id];
        if (expr.kind == ExprKind::Conditional || expr.kind == ExprKind::Coalesce ||
            (expr.kind == ExprKind::Binary && (expr.text == "&&" || expr.text == "||"))) {
            return lower_lazy(expr, block);
        }
        for (auto &operand : expr.operands) {
            operand = lower_expression(operand, block);
            operand = spill(operand, block);
        }
        return append(std::move(expr));
    }

    Id lower_lazy(const hir::Expr &expr, Id &block) {
        using hir::ExprKind;
        using hir::Type;
        auto left = lower_expression(expr.operands.front(), block);
        Id condition = left;
        Id whenTrue;
        Id whenFalse;
        if (expr.kind == ExprKind::Conditional) {
            whenTrue = expr.operands[1];
            whenFalse = expr.operands[2];
        } else if (expr.kind == ExprKind::Coalesce) {
            left = spill(left, block);
            condition = append({.kind = ExprKind::TypeTest,
                                .type = Type::Bool,
                                .span = expr.span,
                                .operands = {left},
                                .text = "present",
                                .source = expr.source});
            whenTrue = append({.kind = ExprKind::UnwrapNullable,
                               .type = expr.type,
                               .span = expr.span,
                               .operands = {left},
                               .source = expr.source});
            whenFalse = expr.operands[1];
        } else {
            const bool conjunction = expr.text == "&&";
            const auto shortcut = append({.kind = ExprKind::Boolean,
                                          .type = Type::Bool,
                                          .span = expr.span,
                                          .integer = !conjunction,
                                          .source = expr.source});
            whenTrue = conjunction ? expr.operands[1] : shortcut;
            whenFalse = conjunction ? shortcut : expr.operands[1];
        }
        auto yes = new_block();
        auto no = new_block();
        terminate(block, {Flow::Branch, condition, yes, no, expr.span});
        block = new_block();
        const auto slot = expr.type == Type::Unit || expr.type == Type::Never
                              ? std::nullopt
                              : std::optional(temporary_local(expr.type));
        const auto branch = [&](Id value, Id start) {
            value = lower_expression(value, start);
            if (expressions_[value].type == Type::Never) {
                terminate(start, {.flow = Flow::Unreachable, .value = value, .span = expr.span});
                return;
            }
            target_.blocks[start].instructions.push_back(
                {slot ? Operation::Store : Operation::Evaluate, value, slot.value_or(0),
                 expr.span});
            jump(start, block, expr.span);
        };
        branch(whenTrue, yes);
        branch(whenFalse, no);
        if (slot) {
            return load(*slot, expr);
        }
        return append(
            {.kind = ExprKind::Empty, .type = expr.type, .span = expr.span, .source = expr.source});
    }

    std::optional<Id> lower_body(const std::vector<hir::Stmt> &body, Id current,
                                 std::optional<LoopTargets> targets) {
        for (const auto &statement : body) {
            auto value = statement.value;
            if (value && statement.kind != StmtKind::While) {
                value = lower_expression(*value, current);
            }
            if ((statement.kind == StmtKind::Expression || statement.kind == StmtKind::Return) &&
                value && expressions_[*value].type == hir::Type::Never) {
                terminate(current,
                          {.flow = Flow::Unreachable, .value = value, .span = statement.span});
                return std::nullopt;
            }
            switch (statement.kind) {
            case StmtKind::Bind:
            case StmtKind::Assign:
                if (statement.assignmentTarget) {
                    throw std::logic_error("assignment target has no native lowering");
                }
                target_.blocks[current].instructions.push_back(
                    {Operation::Store, *value, statement.local, statement.span});
                break;
            case StmtKind::Expression:
                target_.blocks[current].instructions.push_back(
                    {Operation::Evaluate, *value, 0, statement.span});
                break;
            case StmtKind::Return:
                terminate(current, {.flow = Flow::Return, .value = value, .span = statement.span});
                return std::nullopt;
            case StmtKind::If: {
                const auto whenTrue = new_block();
                const auto whenFalse = new_block();
                terminate(current, {Flow::Branch, value, whenTrue, whenFalse, statement.span});
                const auto left = lower_body(statement.body, whenTrue, targets);
                const auto right = lower_body(statement.alternative, whenFalse, targets);
                if (!left && !right) {
                    return std::nullopt;
                }
                current = new_block();
                if (left) {
                    jump(*left, current, statement.span);
                }
                if (right) {
                    jump(*right, current, statement.span);
                }
                break;
            }
            case StmtKind::While: {
                const auto condition = new_block();
                const auto loop = new_block();
                const auto exit = new_block();
                jump(current, condition, statement.span);
                auto test = condition;
                const auto predicate = lower_expression(*value, test);
                terminate(test, {Flow::Branch, predicate, loop, exit, statement.span});
                if (const auto end =
                        lower_body(statement.body, loop, LoopTargets{condition, exit})) {
                    jump(*end, condition, statement.span);
                }
                current = exit;
                break;
            }
            case StmtKind::Loop: {
                const auto loop = new_block();
                const auto exit = new_block();
                jump(current, loop, statement.span);
                if (const auto end = lower_body(statement.body, loop, LoopTargets{loop, exit})) {
                    jump(*end, loop, statement.span);
                }
                if (statement.loopHasNoExit) {
                    terminate(exit, {.flow = Flow::Unreachable, .span = statement.span});
                    return std::nullopt;
                }
                current = exit;
                break;
            }
            case StmtKind::For:
                throw std::logic_error("a for loop must be desugared in HIR");
            case StmtKind::Try:
            case StmtKind::Throw:
            case StmtKind::Defer:
            case StmtKind::Unsafe:
                throw std::logic_error("unlowered structured statement");
            case StmtKind::Match:
                if (const auto end = lower_match(statement, current, targets)) {
                    current = *end;
                } else {
                    return std::nullopt;
                }
                break;
            case StmtKind::Block:
                if (const auto end = lower_body(statement.body, current, targets)) {
                    current = *end;
                } else {
                    return std::nullopt;
                }
                break;
            case StmtKind::Break:
            case StmtKind::Continue:
                jump(current, statement.kind == StmtKind::Break ? targets->exit : targets->repeat,
                     statement.span);
                return std::nullopt;
            }
        }
        return current;
    }

    std::optional<Id> lower_match(const hir::Stmt &statement, Id current,
                                  std::optional<LoopTargets> targets) {
        std::optional<Id> exit;
        for (const auto &arm : statement.arms) {
            auto selected = current;
            const auto next =
                arm.condition || arm.guard ? std::optional(new_block()) : std::nullopt;
            if (arm.condition) {
                selected = new_block();
                const auto condition = lower_expression(*arm.condition, current);
                terminate(current, {Flow::Branch, condition, selected, *next, arm.span});
            }
            selected = lower_body(arm.bindings, selected, targets).value();
            bool entersBody = true;
            if (arm.guard) {
                const auto guard = lower_expression(*arm.guard, selected);
                entersBody = expressions_[guard].type != hir::Type::Never;
                if (entersBody) {
                    const auto body = new_block();
                    terminate(selected, {Flow::Branch, guard, body, *next, arm.span});
                    selected = body;
                } else {
                    terminate(selected,
                              {.flow = Flow::Unreachable, .value = guard, .span = arm.span});
                }
            }
            if (const auto end =
                    entersBody ? lower_body(arm.body, selected, targets) : std::nullopt) {
                if (!exit) {
                    exit = new_block();
                }
                jump(*end, *exit, arm.span);
            }
            if (!next) {
                return exit;
            }
            current = *next;
        }
        throw std::logic_error("a typed match must be exhaustive");
    }

    void jump(Id from, Id to, ast::SourceSpan span) {
        terminate(from, {.flow = Flow::Jump, .next = to, .span = span});
    }

    Function target_;
    std::vector<hir::Expr> &expressions_;
    std::map<Id, bool> awaits_;
};

bool verify_call(const Module &module, const hir::Expr &expression) {
    if (expression.target >= module.functions.size()) {
        return false;
    }
    const auto &signature = module.functions[expression.target].signature;
    if (expression.text == "initialize-base" &&
        (expression.kind != hir::ExprKind::Call || signature.asynchronous ||
         signature.result != hir::Type::Unit || signature.params.empty() ||
         !hir::is_native_class(signature.params.front(), module.nominalTypes))) {
        return false;
    }
    if (signature.foreignC != (expression.kind == hir::ExprKind::ForeignCall) ||
        (signature.asynchronous
             ? hir::task_payload(expression.type, module.types) != signature.result
             : expression.type != signature.result) ||
        expression.operands.size() != signature.params.size()) {
        return false;
    }
    for (Id index = 0; index < expression.operands.size(); ++index) {
        if (module.expressions[expression.operands[index]].type != signature.params[index]) {
            return false;
        }
    }
    return true;
}

bool has_supported_algebraic_layout(const Module &module, hir::Type type) {
    type = hir::storage_type(type, module.nominalTypes);
    if (hir::option_payload(type, module.types) || hir::result_value(type, module.types) ||
        !hir::enum_cases(type, module.types, module.nominalTypes).empty()) {
        return hir::is_native_algebraic(type, module.types, module.nominalTypes);
    }
    const auto *structural = module.types.find(type);
    return !structural || structural->shape.kind != hir::StructuralKind::NominalInstance ||
           (structural->shape.declaration < module.nominalTypes.size() &&
            module.nominalTypes[structural->shape.declaration].kind != ast::NominalKind::Enum);
}

bool callable_conversion(const Module &module, hir::Type from, hir::Type to, unsigned depth = 0) {
    if (from == to) {
        return true;
    }
    if (depth == 64) {
        return false;
    }
    if (hir::is_managed_reference(from, module.types, module.nominalTypes) &&
        hir::is_managed_reference(to, module.types, module.nominalTypes) &&
        hir::is_reference_upcast(from, to, module.nominalTypes)) {
        return true;
    }
    const auto *source = module.types.find(from);
    const auto *target = module.types.find(to);
    if (!source || !target || source->shape.kind != hir::StructuralKind::Function ||
        target->shape.kind != hir::StructuralKind::Function ||
        source->shape.asynchronous != target->shape.asynchronous ||
        source->shape.arguments.empty() ||
        source->shape.arguments.size() != target->shape.arguments.size()) {
        return false;
    }
    const auto &inputs = source->shape.arguments;
    const auto &outputs = target->shape.arguments;
    for (Id index = 0; index + 1 < inputs.size(); ++index) {
        if (!callable_conversion(module, outputs[index], inputs[index], depth + 1)) {
            return false;
        }
    }
    return callable_conversion(module, inputs.back(), outputs.back(), depth + 1);
}

bool verify_expression_shape(const Module &module, const Function &function,
                             const hir::Expr &expr) {
    using hir::ExprKind;
    using hir::Type;
    const auto count = expr.operands.size();
    const auto operand_type = [&](Id index) {
        return module.expressions[expr.operands[index]].type;
    };
    const auto native_algebraic = [&](Type type) {
        return hir::is_native_algebraic(type, module.types, module.nominalTypes);
    };
    const auto enum_case = [&](Type type) -> const hir::EnumCase * {
        const auto cases = hir::enum_cases(type, module.types, module.nominalTypes);
        const auto item = std::ranges::find(cases, expr.integer, &hir::EnumCase::tag);
        return item == cases.end() ? nullptr : &*item;
    };
    const auto nullable = [&](Type type) {
        return hir::native_nullable_payload(type, module.types, module.nominalTypes);
    };
    const auto class_fields = [&](Type type) -> const std::vector<hir::NativeClassField> * {
        if (!hir::is_native_class(type, module.nominalTypes)) {
            return nullptr;
        }
        return &*module.nominalTypes[*hir::nominal_id(type)].nativeFields;
    };
    const auto option = [&](Type type) { return hir::option_payload(type, module.types); };
    const auto result = [&](Type type) { return hir::result_value(type, module.types); };
    const auto error = [&](Type type) { return hir::result_error(type, module.types); };
    const auto collection = [&](Type type, hir::StructuralKind kind, Id index = 0) {
        return hir::collection_argument(type, module.types, kind, index);
    };
    using hir::StructuralKind;
    switch (expr.kind) {
    case ExprKind::Integer:
        return count == 0 && hir::integer_width(expr.type) != 0;
    case ExprKind::Float:
        return count == 0 && (expr.type == Type::Float32 || expr.type == Type::Float64);
    case ExprKind::String:
        return count == 0 && expr.type == Type::String;
    case ExprKind::Boolean:
        return count == 0 && expr.type == Type::Bool;
    case ExprKind::Character:
        return count == 0 && expr.type == Type::Char;
    case ExprKind::Load:
        return count == 0 && expr.target < function.signature.locals.size() &&
               function.signature.locals[expr.target] == expr.type;
    case ExprKind::Unary:
        return count == 1 && operand_type(0) == expr.type && !native_algebraic(expr.type);
    case ExprKind::Binary:
        return count == 2 && operand_type(0) == operand_type(1) &&
               (!native_algebraic(operand_type(0)) ||
                (expr.type == Type::Bool && (expr.text == "==" || expr.text == "!=") &&
                 managed_paths(module, operand_type(0)).empty()));
    case ExprKind::Conditional:
        return count == 3 && operand_type(0) == Type::Bool &&
               (operand_type(1) == expr.type || operand_type(1) == Type::Never) &&
               (operand_type(2) == expr.type || operand_type(2) == Type::Never) &&
               (operand_type(1) == expr.type || operand_type(2) == expr.type);
    case ExprKind::TypeTest:
        return count == 1 && expr.type == Type::Bool && (expr.integer == 0 || expr.integer == 1) &&
               (expr.text.empty() || (expr.text == "present" && nullable(operand_type(0))) ||
                (expr.text == "runtime-type" && expr.typeOperand &&
                 hir::is_managed_reference(operand_type(0), module.types, module.nominalTypes) &&
                 hir::is_managed_reference(*expr.typeOperand, module.types, module.nominalTypes)));
    case ExprKind::Call:
    case ExprKind::ForeignCall:
        return verify_call(module, expr);
    case ExprKind::Lambda:
    case ExprKind::FunctionReference: {
        const auto *type = module.types.find(expr.type);
        if ((expr.kind == ExprKind::FunctionReference && count != 0) || !type ||
            type->shape.kind != hir::StructuralKind::Function ||
            expr.target >= module.functions.size()) {
            return false;
        }
        const auto &signature = module.functions[expr.target].signature;
        const auto &arguments = type->shape.arguments;
        if (signature.foreignC || signature.asynchronous != type->shape.asynchronous ||
            arguments.empty() || signature.params.size() + 1 != arguments.size() + count ||
            arguments.back() != signature.result ||
            !std::ranges::equal(std::span(signature.params).first(arguments.size() - 1),
                                std::span(arguments).first(arguments.size() - 1))) {
            return false;
        }
        for (Id index = 0; index < count; ++index) {
            if (operand_type(index) != signature.params[arguments.size() - 1 + index]) {
                return false;
            }
        }
        return true;
    }
    case ExprKind::IndirectCall: {
        const auto *type = count ? module.types.find(operand_type(0)) : nullptr;
        if (!type || type->shape.kind != hir::StructuralKind::Function ||
            type->shape.arguments.size() != count ||
            (type->shape.asynchronous
                 ? hir::task_payload(expr.type, module.types) != type->shape.arguments.back()
                 : type->shape.arguments.back() != expr.type)) {
            return false;
        }
        for (Id index = 1; index < count; ++index) {
            if (operand_type(index) != type->shape.arguments[index - 1]) {
                return false;
            }
        }
        return true;
    }
    case ExprKind::ConvertFunction: {
        const auto *shape = module.types.find(expr.type);
        return count == 1 && shape && shape->shape.kind == hir::StructuralKind::Function &&
               callable_conversion(module, operand_type(0), expr.type);
    }
    case ExprKind::Await:
        return count == 1 && hir::task_payload(operand_type(0), module.types) == expr.type &&
               function.signature.asynchronous;
    case ExprKind::ArrayLiteral: {
        const auto element = collection(expr.type, StructuralKind::Array);
        return element && *element != Type::Never && std::ranges::all_of(expr.operands, [&](Id id) {
                   return module.expressions[id].type == *element;
               });
    }
    case ExprKind::MapLiteral: {
        const auto key = collection(expr.type, StructuralKind::Map);
        const auto value = collection(expr.type, StructuralKind::Map, 1);
        if (!key || !value || *value == Type::Never || count % 2 != 0 ||
            !hir::is_native_collection_key(*key, module.types, module.nominalTypes)) {
            return false;
        }
        for (Id index = 0; index < count; index += 2) {
            if (operand_type(index) != *key || operand_type(index + 1) != *value) {
                return false;
            }
        }
        return true;
    }
    case ExprKind::SetLiteral: {
        const auto key = collection(expr.type, StructuralKind::Set);
        return key && hir::is_native_collection_key(*key, module.types, module.nominalTypes) &&
               std::ranges::all_of(expr.operands,
                                   [&](Id id) { return module.expressions[id].type == *key; });
    }
    case ExprKind::MapLookup:
        return count == 2 && collection(operand_type(0), StructuralKind::Map, 1) == expr.type &&
               collection(operand_type(0), StructuralKind::Map) == operand_type(1);
    case ExprKind::Contains:
        return count == 2 && expr.type == Type::Bool &&
               (collection(operand_type(0), StructuralKind::Map) == operand_type(1) ||
                collection(operand_type(0), StructuralKind::Set) == operand_type(1));
    case ExprKind::CollectionLength:
        return count == 1 && expr.type == Type::Int &&
               (collection(operand_type(0), StructuralKind::Map) ||
                collection(operand_type(0), StructuralKind::Set));
    case ExprKind::Null:
        return count == 0 && nullable(expr.type).has_value();
    case ExprKind::Empty:
        return count == 0 && (expr.type == Type::Unit || expr.type == Type::Never);
    case ExprKind::UnwrapNullable:
        return count == 1 && nullable(operand_type(0)) == expr.type;
    case ExprKind::LiftNullable:
        return count == 1 && nullable(expr.type) == operand_type(0);
    case ExprKind::Coalesce:
        return count == 2 && nullable(operand_type(0)) == expr.type && operand_type(1) == expr.type;
    case ExprKind::SafeMember: {
        if (count != 1) {
            return false;
        }
        if (const auto *fields = class_fields(nullable(operand_type(0)).value_or(Type::Error))) {
            if (expr.target >= fields->size()) {
                return false;
            }
            const auto type = (*fields)[expr.target].type;
            return (nullable(type) && type == expr.type) || nullable(expr.type) == type ||
                   (native_algebraic(expr.type) && option(expr.type) == type);
        }
        return expr.type == Type::IntOption && expr.text == "length" &&
               hir::is_collection(nullable(operand_type(0)).value_or(Type::Error), module.types);
    }
    case ExprKind::Field:
    case ExprKind::AssignField: {
        const auto store = expr.kind == ExprKind::AssignField;
        if (count != (store ? 2U : 1U)) {
            return false;
        }
        const auto *fields = class_fields(operand_type(0));
        return fields && expr.target < fields->size() &&
               (store ? expr.type == Type::Unit && operand_type(1) == (*fields)[expr.target].type
                      : expr.type == (*fields)[expr.target].type);
    }
    case ExprKind::UpcastReference:
        return count == 1 &&
               hir::is_managed_reference(expr.type, module.types, module.nominalTypes) &&
               hir::is_managed_reference(operand_type(0), module.types, module.nominalTypes) &&
               hir::is_reference_upcast(operand_type(0), expr.type, module.nominalTypes);
    case ExprKind::MethodCall: {
        if (count == 0 || expr.integer != 1) {
            return false;
        }
        const auto receiver = operand_type(0);
        if (!hir::is_native_class(receiver, module.nominalTypes) &&
            !hir::is_native_interface(receiver, module.nominalTypes)) {
            return false;
        }
        std::unordered_set<Type> seen;
        return std::ranges::all_of(expr.dispatchTargets, [&](const auto &target) {
            if (!seen.insert(target.receiver).second ||
                !hir::is_native_class(target.receiver, module.nominalTypes) ||
                !hir::is_reference_upcast(target.receiver, receiver, module.nominalTypes) ||
                target.function >= module.functions.size()) {
                return false;
            }
            const auto &callee = module.functions[target.function].signature;
            const auto result = callee.asynchronous ? hir::task_payload(expr.type, module.types)
                                                    : std::optional(expr.type);
            if (callee.foreignC || callee.params.size() != count ||
                !hir::is_reference_upcast(target.receiver, callee.params.front(),
                                          module.nominalTypes) ||
                !result || !hir::is_reference_upcast(callee.result, *result, module.nominalTypes)) {
                return false;
            }
            for (Id index = 1; index < count; ++index) {
                if (!hir::is_reference_upcast(operand_type(index), callee.params[index],
                                              module.nominalTypes)) {
                    return false;
                }
            }
            return true;
        });
    }
    case ExprKind::ConstructClass: {
        const auto *fields = class_fields(expr.type);
        return fields && count == 0 && hir::nominal_id(expr.type) == expr.target;
    }
    case ExprKind::InitializeClass: {
        const auto *fields = count ? class_fields(operand_type(0)) : nullptr;
        if (!fields || expr.type != Type::Unit || hir::nominal_id(operand_type(0)) != expr.target) {
            return false;
        }
        Id initializer = 1;
        for (const auto &field : *fields) {
            if (field.hasInitializer &&
                (initializer == count || operand_type(initializer++) != field.type)) {
                return false;
            }
        }
        return initializer == count;
    }
    case ExprKind::ConvertDistinct: {
        if (count != 1) {
            return false;
        }
        const auto source = operand_type(0);
        const auto underlying = [&](Type type) -> std::optional<Type> {
            const auto id = hir::nominal_id(type);
            if (id && *id < module.nominalTypes.size()) {
                return module.nominalTypes[*id].underlying;
            }
            return std::nullopt;
        };
        return underlying(source) == expr.type || underlying(expr.type) == source;
    }
    case ExprKind::EnumCase: {
        const auto *item = enum_case(expr.type);
        if (!item || count != item->payload.size() ||
            (hir::storage_type(expr.type, module.nominalTypes) != Type::Int &&
             !native_algebraic(expr.type))) {
            return false;
        }
        return std::equal(item->payload.begin(), item->payload.end(), expr.operands.begin(),
                          [&](Type type, Id id) { return module.expressions[id].type == type; });
    }
    case ExprKind::EnumTag:
        return count == 1 && expr.type == Type::Int &&
               !hir::enum_cases(operand_type(0), module.types, module.nominalTypes).empty() &&
               native_algebraic(operand_type(0));
    case ExprKind::EnumPayload: {
        if (count != 1 || !native_algebraic(operand_type(0))) {
            return false;
        }
        const auto *item = enum_case(operand_type(0));
        return item && expr.target < item->payload.size() &&
               item->payload[expr.target] == expr.type;
    }
    case ExprKind::MakeNone:
        return count == 0 && option(expr.type) && native_algebraic(expr.type);
    case ExprKind::MakeSome:
        return count == 1 && option(expr.type) == operand_type(0) && native_algebraic(expr.type);
    case ExprKind::MakeOk:
        return count == 1 && result(expr.type) == operand_type(0) && native_algebraic(expr.type);
    case ExprKind::MakeErr:
        return count == 1 && error(expr.type) == operand_type(0) && native_algebraic(expr.type);
    case ExprKind::VariantTag:
        return count == 1 && expr.type == Type::Bool && native_algebraic(operand_type(0)) &&
               (option(operand_type(0)) || result(operand_type(0)));
    case ExprKind::VariantValue:
        return count == 1 && native_algebraic(operand_type(0)) &&
               (option(operand_type(0)) == expr.type || result(operand_type(0)) == expr.type);
    case ExprKind::VariantError:
        return count == 1 && error(operand_type(0)) == expr.type &&
               native_algebraic(operand_type(0));
    case ExprKind::PropagateResult:
        return count == 1 && result(operand_type(0)) == expr.type &&
               native_algebraic(operand_type(0)) && native_algebraic(function.signature.result) &&
               error(function.signature.result) == error(operand_type(0));
    case ExprKind::Index:
        return count == 2 && collection(operand_type(0), StructuralKind::Array) == expr.type &&
               operand_type(1) == Type::Int;
    case ExprKind::AssignIndex:
        return count == 3 && expr.type == Type::Unit &&
               ((collection(operand_type(0), StructuralKind::Array) == operand_type(2) &&
                 operand_type(1) == Type::Int) ||
                (collection(operand_type(0), StructuralKind::Map, 1) == operand_type(2) &&
                 collection(operand_type(0), StructuralKind::Map) == operand_type(1)));
    case ExprKind::ArrayLength:
        return count == 1 && expr.type == Type::Int &&
               collection(operand_type(0), StructuralKind::Array).has_value();
    case ExprKind::Concurrency: {
        const auto *signature = hir::concurrency_signature(expr.target);
        if (!signature || expr.type != signature->result || count != signature->arity) {
            return false;
        }
        for (Id index = 0; index < count; ++index) {
            if (signature->callback != index) {
                if (operand_type(index) != signature->parameters[index]) {
                    return false;
                }
                continue;
            }
            const auto *callback = module.types.find(operand_type(index));
            if (!callback || callback->shape.kind != StructuralKind::Function ||
                callback->shape.asynchronous || callback->shape.arguments.size() != 2 ||
                callback->shape.arguments[0] != signature->callbackArgument ||
                callback->shape.arguments[1] != Type::Int) {
                return false;
            }
        }
        return true;
    }
    case ExprKind::Print:
        return count == 1 && expr.type == Type::Unit &&
               (hir::integer_width(operand_type(0)) != 0 || operand_type(0) == Type::Float32 ||
                operand_type(0) == Type::Float64 || operand_type(0) == Type::Bool ||
                operand_type(0) == Type::Char || operand_type(0) == Type::String);
    }
    return false;
}

bool verify_expression(const Module &module, const Function &function, Id root,
                       std::unordered_set<Id> &verified) {
    std::vector<Id> pending{root};
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (!verified.insert(id).second) {
            continue;
        }
        if (id >= module.expressions.size()) {
            return false;
        }
        const auto &expr = module.expressions[id];
        if (expr.type == hir::Type::Error || !has_supported_algebraic_layout(module, expr.type) ||
            std::ranges::any_of(expr.operands, [id](Id operand) { return operand >= id; }) ||
            !verify_expression_shape(module, function, expr)) {
            return false;
        }
        pending.insert(pending.end(), expr.operands.begin(), expr.operands.end());
    }
    return true;
}

} // namespace

Module lower(hir::Module module) {
    Module lowered{.expressions = std::move(module.expressions),
                   .nominalTypes = std::move(module.nominalTypes),
                   .types = std::move(module.types)};
    for (auto &function : module.functions) {
        lowered.functions.push_back(Lowerer(std::move(function), lowered.expressions).lower());
    }
    return lowered;
}

RootPaths managed_paths(const Module &module, hir::Type type) {
    const auto callable = [&](hir::Type candidate) {
        const auto type = hir::storage_type(candidate, module.nominalTypes);
        const auto *shape = module.types.find(
            hir::native_nullable_payload(type, module.types, module.nominalTypes).value_or(type));
        return shape && shape->shape.kind == hir::StructuralKind::Function;
    };
    if (hir::is_managed_reference(type, module.types, module.nominalTypes)) {
        return {RootPath{}};
    }
    if (callable(type)) {
        return {RootPath{1}};
    }
    if (!hir::is_native_algebraic(type, module.types, module.nominalTypes)) {
        return {};
    }

    std::map<hir::Type, RootPaths> cache;
    const auto visit = [&](auto &&self, hir::Type fieldType) -> RootPaths & {
        fieldType = hir::storage_type(fieldType, module.nominalTypes);
        const auto [entry, inserted] = cache.try_emplace(fieldType);
        auto &paths = entry->second;
        if (!inserted) {
            return paths;
        }
        if (hir::is_managed_reference(fieldType, module.types, module.nominalTypes)) {
            paths.emplace_back();
            return paths;
        }
        if (callable(fieldType)) {
            paths.push_back({1});
            return paths;
        }
        const auto field = [&](Id index, hir::Type payload) {
            for (const auto &suffix : self(self, payload)) {
                RootPath path{index};
                path.insert(path.end(), suffix.begin(), suffix.end());
                paths.push_back(std::move(path));
            }
        };
        if (const auto option = hir::option_payload(fieldType, module.types)) {
            field(1, *option);
        } else if (const auto value = hir::result_value(fieldType, module.types)) {
            field(1, *value);
            field(2, hir::result_error(fieldType, module.types).value());
        } else {
            Id index = 1;
            for (const auto &item : hir::enum_cases(fieldType, module.types, module.nominalTypes)) {
                for (const auto payload : item.payload) {
                    field(index++, payload);
                }
            }
        }
        return paths;
    };
    return std::move(visit(visit, type));
}

ManagedRoots managed_roots(const Module &module, const Function &function) {
    ManagedRoots roots;
    for (Id local = 0; local < function.signature.locals.size(); ++local) {
        auto paths = managed_paths(module, function.signature.locals[local]);
        if (!paths.empty()) {
            roots.locals.emplace(local, std::move(paths));
        }
    }

    std::vector<Id> pending;
    for (const auto &block : function.blocks) {
        for (const auto &instruction : block.instructions) {
            pending.push_back(instruction.expression);
        }
        if (block.terminator.value().value) {
            pending.push_back(block.terminator.value().value.value());
        }
    }

    std::unordered_set<Id> visited;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (!visited.insert(id).second) {
            continue;
        }
        const auto &expr = module.expressions.at(id);
        auto paths = managed_paths(module, expr.type);
        if (!paths.empty()) {
            roots.expressions.emplace(id, std::move(paths));
        }
        pending.insert(pending.end(), expr.operands.begin(), expr.operands.end());
    }
    return roots;
}

bool verify(const Module &module) {
    for (const auto &nominal : module.nominalTypes) {
        if (nominal.nativeFields &&
            std::ranges::any_of(*nominal.nativeFields, [&](const hir::NativeClassField &field) {
                return !has_supported_algebraic_layout(module, field.type);
            })) {
            return false;
        }
    }
    for (const auto &function : module.functions) {
        if (const auto &signature = function.signature; signature.foreignC) {
            if (!function.blocks.empty() || signature.asynchronous ||
                !hir::is_c_abi_symbol(signature.name) ||
                (signature.result != hir::Type::Unit && !hir::is_c_abi_scalar(signature.result)) ||
                !std::ranges::all_of(signature.params, hir::is_c_abi_scalar)) {
                return false;
            }
            continue;
        }
        if (function.blocks.empty() || function.signature.result == hir::Type::Error ||
            !has_supported_algebraic_layout(module, function.signature.result) ||
            function.signature.params.size() > function.signature.locals.size() ||
            !std::equal(function.signature.params.begin(), function.signature.params.end(),
                        function.signature.locals.begin()) ||
            std::ranges::any_of(function.signature.locals, [&](hir::Type type) {
                return type == hir::Type::Unit || type == hir::Type::Never ||
                       type == hir::Type::Error || !has_supported_algebraic_layout(module, type);
            })) {
            return false;
        }
        std::unordered_set<Id> verified;
        const auto blockCount = function.blocks.size();
        for (const auto &block : function.blocks) {
            for (const auto &instruction : block.instructions) {
                if (!verify_expression(module, function, instruction.expression, verified)) {
                    return false;
                }
                if (instruction.operation == Operation::Store &&
                    (instruction.local >= function.signature.locals.size() ||
                     function.signature.locals[instruction.local] !=
                         module.expressions[instruction.expression].type)) {
                    return false;
                }
            }
            if (!block.terminator) {
                return false;
            }
            const auto &term = *block.terminator;
            if (term.value && !verify_expression(module, function, *term.value, verified)) {
                return false;
            }
            switch (term.flow) {
            case Flow::Unreachable:
                if (term.value && module.expressions[*term.value].type != hir::Type::Never) {
                    return false;
                }
                break;
            case Flow::Jump:
                if (term.next >= blockCount || term.value) {
                    return false;
                }
                break;
            case Flow::Branch:
                if (term.next >= blockCount || term.alternative >= blockCount || !term.value ||
                    module.expressions[*term.value].type != hir::Type::Bool) {
                    return false;
                }
                break;
            case Flow::Return: {
                const auto actual =
                    term.value ? module.expressions[*term.value].type : hir::Type::Unit;
                if (actual == hir::Type::Never || actual != function.signature.result) {
                    return false;
                }
                break;
            }
            }
        }
    }
    return true;
}

} // namespace stalium::mir
