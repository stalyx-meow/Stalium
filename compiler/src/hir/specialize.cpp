#include "stalium/hir/specialize.hpp"

#include "defer.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace stalium::hir {
namespace {

struct Instance {
    Id original;
    std::vector<Type> arguments;
    std::optional<Id> supplied;
    auto operator<=>(const Instance &) const = default;
};

class Specializer {
  public:
    explicit Specializer(Module &module) : module_(module) {}

    std::optional<diagnostics::Diagnostic> run() {
        for (Id id = 0; id < module_.functions.size(); ++id) {
            if (module_.functions[id].genericParameters.empty()) {
                register_instance({id, {}});
            }
        }
        for (Id id = 0; id < jobs_.size() && !diagnostic_; ++id) {
            materialize(id);
        }
        if (!diagnostic_) {
            module_.functions = std::move(functions_);
            module_.expressions = std::move(expressions_);
            substitute_enum_payloads();
            for (Id id = 0; id < module_.nominalTypes.size(); ++id) {
                const auto &nominal = module_.nominalTypes[id];
                if (nominal.nativeFields && nominal.genericParameters.empty()) {
                    const auto fields = *nominal.nativeFields;
                    for (const auto &field : fields) {
                        materialize_enum_layouts(field.type);
                    }
                }
            }
            for (const auto &function : module_.functions) {
                materialize_enum_layouts(function.result);
                for (const auto type : function.locals) {
                    materialize_enum_layouts(type);
                }
            }
            for (const auto &expression : module_.expressions) {
                materialize_enum_layouts(expression.type);
            }
        }
        return diagnostic_;
    }

  private:
    Id register_instance(Instance instance) {
        const auto id = jobs_.size();
        const auto [entry, inserted] = ids_.try_emplace(instance, id);
        if (inserted) {
            jobs_.push_back(std::move(instance));
        }
        return entry->second;
    }

    Type normalize_class(Type type, const TypeShape &shape) {
        if (shape.kind != StructuralKind::NominalInstance) {
            return type;
        }
        const auto &declaration = module_.nominalTypes.at(shape.declaration);
        if (declaration.kind != ast::NominalKind::Class || !declaration.nativeFields ||
            declaration.genericParameters.empty()) {
            return type;
        }
        if (const auto found = classInstances_.find(type); found != classInstances_.end()) {
            return found->second;
        }
        if (activeClasses_.size() >= 64 || !activeClasses_.insert(type).second) {
            return type;
        }
        auto prototype = declaration;
        auto &fields = *prototype.nativeFields;
        auto outerBindings = std::exchange(typeCache_, {});
        for (Id index = 0; index < prototype.genericParameters.size(); ++index) {
            typeCache_.emplace(prototype.genericParameters[index], shape.arguments[index]);
        }
        for (auto &field : fields) {
            field.type = substitute(field.type);
            materialize_enum_layouts(field.type);
        }
        typeCache_ = std::move(outerBindings);
        activeClasses_.erase(type);
        if (!std::ranges::all_of(fields, [&](const auto &field) {
                return is_native_class_field(field.type, module_.types, module_.nominalTypes);
            })) {
            return type;
        }
        prototype.name = describe(shape);
        prototype.genericParameters.clear();
        const auto concrete = nominal_type(module_.nominalTypes.size());
        module_.nominalTypes.push_back(std::move(prototype));
        classInstances_.emplace(type, concrete);
        return concrete;
    }

    Type substitute(Type type) {
        const auto found = typeCache_.find(type);
        if (found != typeCache_.end()) {
            return found->second;
        }
        const auto *structural = module_.types.find(type);
        if (!structural || structural->shape.arguments.empty()) {
            return type;
        }
        auto shape = structural->shape;
        for (auto &argument : shape.arguments) {
            argument = substitute(argument);
        }
        if (shape == structural->shape && shape.kind != StructuralKind::NominalInstance) {
            return type;
        }

        const auto canonical = native_specialization(shape);
        const auto application =
            shape == structural->shape
                ? type
                : (canonical ? *canonical : module_.types.intern(shape, describe(shape)));
        const auto concrete = normalize_class(application, shape);
        typeCache_.emplace(type, concrete);
        return concrete;
    }

    void substitute_enum_payloads() {
        typeCache_.clear();
        const auto count = module_.nominalTypes.size();
        for (Id id = 0; id < count; ++id) {
            const auto &nominal = module_.nominalTypes[id];
            if (nominal.kind != ast::NominalKind::Enum || !nominal.genericParameters.empty()) {
                continue;
            }
            auto cases = nominal.cases;
            for (auto &item : cases) {
                for (auto &payload : item.payload) {
                    payload = substitute(payload);
                }
            }
            module_.nominalTypes[id].cases = std::move(cases);
        }
    }

    void materialize_enum_instance(Type type, const TypeShape &shape) {
        const auto &nominal = module_.nominalTypes.at(shape.declaration);
        if (nominal.kind != ast::NominalKind::Enum || nominal.underlying ||
            nominal.genericParameters.size() != shape.arguments.size()) {
            return;
        }
        // Keep expanding, by-value recursive applications bounded.
        constexpr Id maxInstancesPerDeclaration = 256;
        auto &count = enumInstanceCounts_[shape.declaration];
        if (count >= maxInstancesPerDeclaration) {
            return;
        }
        ++count;
        auto outerBindings = std::exchange(typeCache_, {});
        for (Id index = 0; index < shape.arguments.size(); ++index) {
            typeCache_.emplace(nominal.genericParameters[index], shape.arguments[index]);
        }
        auto cases = nominal.cases;
        for (auto &item : cases) {
            for (auto &payload : item.payload) {
                payload = substitute(payload);
            }
        }
        typeCache_ = std::move(outerBindings);
        module_.types.set_enum_instance_cases(type, std::move(cases));
    }

    void materialize_enum_layouts(Type type) {
        type = storage_type(type, module_.nominalTypes);
        if (!processedLayouts_.insert(type).second) {
            return;
        }
        const auto *structural = module_.types.find(type);
        if (structural && structural->shape.kind == StructuralKind::NominalInstance) {
            materialize_enum_instance(type, structural->shape);
        }
        for (const auto &item : enum_cases(type, module_.types, module_.nominalTypes)) {
            for (const auto payload : item.payload) {
                materialize_enum_layouts(payload);
            }
        }
        if (const auto option = option_payload(type, module_.types)) {
            materialize_enum_layouts(*option);
        } else if (const auto result = result_value(type, module_.types)) {
            materialize_enum_layouts(*result);
            materialize_enum_layouts(result_error(type, module_.types).value());
        }
    }

    std::string_view name(Type type) const {
        if (const auto *structural = module_.types.find(type)) {
            return structural->name;
        }
        if (const auto id = nominal_id(type)) {
            return module_.nominalTypes.at(*id).name;
        }
        return type_name(type);
    }

    std::string describe(const TypeShape &shape) const {
        if (shape.kind == StructuralKind::Nullable) {
            return std::string(name(shape.arguments.front())) + "?";
        }
        if (shape.kind == StructuralKind::Function) {
            return shape.asynchronous ? "async function" : "function";
        }
        std::string result;
        switch (shape.kind) {
        case StructuralKind::Array:
            result = "Array";
            break;
        case StructuralKind::Map:
            result = "Map";
            break;
        case StructuralKind::Set:
            result = "Set";
            break;
        case StructuralKind::Option:
            result = "Option";
            break;
        case StructuralKind::Result:
            result = "Result";
            break;
        case StructuralKind::Task:
            result = "Task";
            break;
        case StructuralKind::NominalInstance:
            result = module_.nominalTypes.at(shape.declaration).name;
            break;
        default:
            break;
        }
        result += '<';
        for (Id index = 0; index < shape.arguments.size(); ++index) {
            if (index != 0) {
                result += ", ";
            }
            result += name(shape.arguments[index]);
            if (result.size() >= 256) {
                result.resize(253);
                return result + "...";
            }
        }
        return result + '>';
    }

    Id copy_expression(Id id) {
        if (const auto found = copies_.find(id); found != copies_.end()) {
            return found->second;
        }
        auto expr = module_.expressions.at(id);
        for (auto &operand : expr.operands) {
            operand = copy_expression(operand);
        }
        expr.type = substitute(expr.type);
        if (expr.kind == ExprKind::ConstructClass) {
            expr.target = nominal_id(expr.type).value_or(expr.target);
        }
        if (expr.kind == ExprKind::Call || expr.kind == ExprKind::ForeignCall ||
            expr.kind == ExprKind::FunctionReference) {
            for (auto &argument : expr.typeArguments) {
                argument = substitute(argument);
            }
            const auto &callee = module_.functions.at(expr.target);
            Instance instance{expr.target, std::move(expr.typeArguments)};
            if (expr.kind == ExprKind::Call && expr.operands.size() < callee.params.size()) {
                instance.supplied = expr.operands.size();
            }
            const auto found = ids_.find(instance);
            if (found != ids_.end()) {
                expr.target = found->second;
            } else {
                // A call that grows its own type arguments can demand infinitely many bodies.
                constexpr Id instanceLimit = 256;
                auto &count = instanceCounts_[instance.original];
                if (count == instanceLimit) {
                    diagnostic_ = diagnostics::Diagnostic{
                        diagnostics::Severity::Error,
                        "generic specialization limit exceeded for '" +
                            module_.functions.at(instance.original).name + "'",
                        expr.span, expr.source};
                } else {
                    ++count;
                    expr.target = register_instance(std::move(instance));
                }
            }
            expr.typeArguments.clear();
        } else if (expr.kind == ExprKind::TypeTest && expr.typeOperand) {
            expr.typeOperand = substitute(*expr.typeOperand);
            const auto operand = expressions_.at(expr.operands.front()).type;
            expr.integer = operand == *expr.typeOperand ? 1 : 0;
            expr.text = native_nullable_payload(operand, module_.types, module_.nominalTypes) ==
                                expr.typeOperand
                            ? "present"
                            : "";
        }
        const auto next = append(std::move(expr));
        copies_.emplace(id, next);
        return next;
    }

    void copy_optional(std::optional<Id> &expr) {
        if (expr) {
            expr = copy_expression(*expr);
        }
    }

    void copy_statements(std::vector<Stmt> &statements) {
        for (auto &statement : statements) {
            copy_optional(statement.value);
            copy_optional(statement.assignmentTarget);
            copy_statements(statement.body);
            copy_statements(statement.alternative);
            for (auto &arm : statement.arms) {
                copy_optional(arm.condition);
                copy_statements(arm.body);
            }
        }
    }

    Id append(Expr expression) {
        const auto id = expressions_.size();
        expressions_.push_back(std::move(expression));
        return id;
    }

    void materialize_default_wrapper(const Instance &instance, Function &function) {
        const auto supplied = *instance.supplied;
        const auto required = *function.requiredParameters;
        function.body.clear();
        function.locals = function.params;
        function.params.resize(supplied);

        for (Id index = supplied; index < function.locals.size(); ++index) {
            const auto value = copy_expression(function.defaultArguments.at(index - required));
            const auto &expr = expressions_[value];
            if (expr.type == Type::Never) {
                function.body.push_back(
                    {.kind = ast::StmtKind::Expression, .span = expr.span, .value = value});
                return;
            }
            function.body.push_back(
                {.kind = ast::StmtKind::Bind, .span = expr.span, .value = value, .local = index});
        }

        Expr call{.kind = ExprKind::Call,
                  .type = function.result,
                  .span = function.span,
                  .target = register_instance({instance.original, instance.arguments}),
                  .source = function.source};
        for (Id index = 0; index < function.locals.size(); ++index) {
            call.operands.push_back(append({.kind = ExprKind::Load,
                                            .type = function.locals[index],
                                            .span = function.span,
                                            .target = index,
                                            .source = function.source}));
        }
        auto value = append(std::move(call));
        if (function.asynchronous) {
            TypeShape task{.kind = StructuralKind::Task, .arguments = {function.result}};
            const auto native = native_specialization(task);
            expressions_[value].type =
                native ? *native : module_.types.intern(task, describe(task));
            value = append({.kind = ExprKind::Await,
                            .type = function.result,
                            .span = function.span,
                            .operands = {value},
                            .source = function.source});
        }
        const auto bodyKind =
            function.result == Type::Unit ? ast::StmtKind::Expression : ast::StmtKind::Return;
        function.body.push_back({.kind = bodyKind, .span = function.span, .value = value});
    }

    void materialize(Id id) {
        // Materializing calls can grow the job list.
        const auto instance = jobs_[id];
        auto function = module_.functions[instance.original];
        typeCache_.clear();
        copies_.clear();
        for (Id index = 0; index < instance.arguments.size(); ++index) {
            typeCache_.emplace(function.genericParameters.at(index), instance.arguments[index]);
        }
        if (!instance.arguments.empty() || instance.supplied) {
            function.name += '$' + std::to_string(id);
        }
        function.genericParameters.clear();
        function.result = substitute(function.result);
        for (auto &parameter : function.params) {
            parameter = substitute(parameter);
        }
        for (auto &local : function.locals) {
            local = substitute(local);
        }
        if (instance.supplied) {
            materialize_default_wrapper(instance, function);
        } else {
            copy_statements(function.body);
        }
        function.defaultArguments.clear();
        function.requiredParameters.reset();
        functions_.push_back(std::move(function));
    }

    Module &module_;
    std::map<Instance, Id> ids_;
    std::vector<Instance> jobs_;
    std::vector<Function> functions_;
    std::vector<Expr> expressions_;
    std::map<Id, Id> instanceCounts_;
    std::map<Id, Id> enumInstanceCounts_;
    std::map<Type, Type> classInstances_;
    std::set<Type> activeClasses_;
    std::set<Type> processedLayouts_;
    std::map<Type, Type> typeCache_;
    std::map<Id, Id> copies_;
    std::optional<diagnostics::Diagnostic> diagnostic_;
};

} // namespace

std::optional<diagnostics::Diagnostic> specialize(Module &module) {
    if (auto error = Specializer(module).run()) {
        return error;
    }
    return lower_defers(module);
}

} // namespace stalium::hir
