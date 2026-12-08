#include "stalium/semantic/analyzer.hpp"

#include "variance.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace stalium::semantic {
namespace {

using namespace hir;
using ast::SourceSpan;
using ast::StmtKind;

struct Local {
    Id id;
    Type type;
    bool constant;
    std::optional<Type> referenceView;
};

struct Alias {
    const ast::TypeAlias *declaration;
    std::optional<Type> type;
    bool visiting{};
    std::optional<Id> distinctId;
};

struct FunctionSymbol {
    const ast::Function *declaration;
    Id id;
};

struct ImportBinding {
    Id unit;
    std::optional<std::string> member;
};

struct NominalSymbol {
    const ast::Nominal *declaration;
    Id id;
};

struct MethodSignature {
    const ast::Function *source;
    Id owner;
    std::vector<Type> params;
    std::vector<Type> generics;
    std::optional<Id> requiredParameters;
    Type result{Type::Unit};
    bool asynchronous{};
    bool staticMethod{};
};

struct EffectiveMethod {
    MethodSignature signature;
    std::vector<Id> defaults;
    bool interfaceMethod{};
    bool classImplementation{};
    std::vector<Id> interfaceSlots;
};

enum class InheritanceState { Pending, Active, Complete, Invalid };
enum class MemberTypeState { Pending, Collecting, Resolving, Complete };

struct AssociatedMember {
    Type type;
    bool abstract;
    std::vector<Type> bounds;
};

struct FieldSignature {
    const ast::Field *source;
    Type type;
    Id owner{};
    std::optional<Id> nativeSlot;
};

struct NominalContract {
    const ast::Nominal *declaration{};
    std::vector<Id> bases;
    std::vector<Type> baseTypes;
    std::vector<MethodSignature> methods;
    std::vector<MethodSignature> constructors;
    std::vector<EffectiveMethod> effective;
    std::unordered_map<std::string, AssociatedMember> associated;
    std::unordered_map<std::string, Alias> aliases;
    std::unordered_map<std::string, FieldSignature> fields;
    InheritanceState state{InheritanceState::Pending};
    MemberTypeState memberTypeState{MemberTypeState::Pending};
};

struct UnitScope {
    std::unordered_map<std::string, std::vector<FunctionSymbol>> functions;
    std::unordered_map<std::string, Alias> aliases;
    std::unordered_map<std::string, NominalSymbol> nominals;
    std::unordered_map<std::string, ImportBinding> imports;
};

struct SymbolLocation {
    Id unit;
    std::string name;
    bool external{};
};

bool is_variant_constructor(std::string_view name) {
    return name == "Some" || name == "Ok" || name == "Err";
}

bool is_builtin_type_name(std::string_view name) {
    return parse_type(name).has_value() || name == "Array" || name == "Map" || name == "Set" ||
           name == "Option" || name == "Result" || name == "Task";
}

bool is_public(const ast::Modifiers &modifiers) {
    return std::ranges::any_of(modifiers.keywords,
                               [](const auto &keyword) { return keyword.text == "public"; });
}

struct Body {
    std::vector<Stmt> statements;
    bool returns{};
};

bool is_range(const ast::Expr &expression) {
    return expression.kind == ast::ExprKind::Binary &&
           (expression.token.text == ".." || expression.token.text == "..=");
}

class Analyzer {
  public:
    explicit Analyzer(std::span<const Unit> units) : units_(units), moduleScopes_(units.size()) {}

    Result run() {
        for (currentUnit_ = 0; currentUnit_ < units_.size(); ++currentUnit_) {
            declare_unit();
        }
        for (currentUnit_ = 0; currentUnit_ < units_.size(); ++currentUnit_) {
            bind_imports();
        }
        register_nominal_parameters();
        validate_nominals();
        Id id = 0;
        for (currentUnit_ = 0; currentUnit_ < units_.size(); ++currentUnit_) {
            for (const auto &alias : input().aliases) {
                (void)named_type(alias.name, currentUnit_, 0);
            }
            for (const auto &source : input().functions) {
                add_signature(source, id++);
            }
        }
        prepare_native_classes();
        prepare_method_implementations();
        analyze_nominal_bodies();
        id = 0;
        for (currentUnit_ = 0; currentUnit_ < units_.size(); ++currentUnit_) {
            for (const auto &function : input().functions) {
                analyze_function(function, id++);
            }
        }
        for (const auto &use : pendingBounds_) {
            validate_bounds(use);
        }
        const auto firstLambda = result_.module.functions.size();
        for (auto &expression : result_.module.expressions) {
            if (expression.kind == ExprKind::Lambda && expression.type != Type::Error) {
                expression.target += firstLambda;
            }
        }
        for (auto &lambda : lambdaFunctions_) {
            result_.module.functions.push_back(std::move(lambda));
        }
        return std::move(result_);
    }

  private:
    const ast::Module &input() const {
        return units_[currentUnit_].syntax.get();
    }

    void report_at(Id unit, SourceSpan span, std::string message) {
        result_.diagnostics.push_back(
            {diagnostics::Severity::Error, std::move(message), span, unit});
    }

    void report(SourceSpan span, std::string message) {
        report_at(currentUnit_, span, std::move(message));
    }

    void require_native_support(SourceSpan span, std::string message) {
        result_.nativeDiagnostics.push_back({diagnostics::Severity::Error,
                                             "native code generation does not support " + message,
                                             span, currentUnit_});
    }

    void check_visibility(const ast::Modifiers &modifiers, SourceSpan span) {
        const auto count = std::ranges::count_if(modifiers.keywords, [](const auto &keyword) {
            return keyword.text == "public" || keyword.text == "private" ||
                   keyword.text == "protected";
        });
        if (count > 1) {
            report(span, "conflicting visibility modifiers");
        }
    }

    void declare_unit() {
        report_unimplemented_declarations();
        auto &scope = moduleScopes_[currentUnit_];
        for (const auto &nominal : input().nominals) {
            declare_nominal(nominal, scope);
        }
        for (const auto &alias : input().aliases) {
            check_visibility(alias.modifiers, alias.name.span);
            const auto [entry, inserted] =
                scope.aliases.try_emplace(alias.name.text, Alias{&alias, std::nullopt});
            if (is_builtin_type_name(alias.name.text) || scope.nominals.contains(alias.name.text) ||
                !inserted) {
                if (inserted) {
                    scope.aliases.erase(entry);
                }
                report(alias.name.span, "duplicate type name '" + alias.name.text + "'");
            } else if (alias.distinct) {
                entry->second.distinctId = result_.module.nominalTypes.size();
                result_.module.nominalTypes.push_back(
                    {.name = alias.name.text, .source = currentUnit_});
            }
        }
        for (const auto &source : input().functions) {
            check_visibility(source.modifiers, source.name.span);
            const auto id = functionCount_++;
            if (source.name.text == "println" || is_variant_constructor(source.name.text) ||
                concurrency_operation(source.name.text)) {
                report(source.name.span, "reserved function name '" + source.name.text + "'");
            }
            scope.functions[source.name.text].push_back({&source, id});
        }
    }

    void declare_nominal(const ast::Nominal &declaration, UnitScope &scope) {
        check_visibility(declaration.modifiers, declaration.name.span);
        if (!declaration.modifiers.attributes.empty() ||
            std::ranges::any_of(declaration.modifiers.keywords, [](const auto &modifier) {
                return modifier.text != "public" && modifier.text != "private";
            })) {
            report(declaration.span, "unsupported nominal declaration modifiers");
        }
        const auto id = result_.module.nominalTypes.size();
        if (is_builtin_type_name(declaration.name.text) ||
            !scope.nominals.try_emplace(declaration.name.text, NominalSymbol{&declaration, id})
                 .second) {
            report(declaration.name.span, "duplicate type name '" + declaration.name.text + "'");
            return;
        }
        result_.module.nominalTypes.push_back(
            {.name = declaration.name.text, .source = currentUnit_, .kind = declaration.kind});
    }

    void validate_enum(const ast::Nominal &declaration, NominalType &type) {
        if (!declaration.bases.empty() || !declaration.methods.empty() ||
            !declaration.aliases.empty()) {
            report(declaration.span, "enum bases and member declarations are not supported");
        }
        std::unordered_set<std::string_view> names;
        std::unordered_set<std::int64_t> tags;
        std::optional<std::int64_t> next = 0;
        for (const auto &item : declaration.cases) {
            const auto tag = item.tag ? explicit_tag(*item.tag) : next;
            if (!tag) {
                if (!item.tag) {
                    report(item.span, "implicit enum tag is out of range");
                }
                continue;
            }
            if (!names.insert(item.name.text).second) {
                report(item.name.span, "duplicate enum case '" + item.name.text + "'");
            }
            if (!tags.insert(*tag).second) {
                report(item.span, "duplicate enum tag");
            }
            EnumCase entry{.name = item.name.text, .tag = *tag};
            for (const auto &payload : item.payload) {
                entry.payload.push_back(value_type(payload));
            }
            type.cases.push_back(std::move(entry));
            next = *tag == std::numeric_limits<std::int64_t>::max() ? std::nullopt
                                                                    : std::optional(*tag + 1);
        }
    }

    static bool has_modifier(const ast::Modifiers &modifiers, std::string_view keyword) {
        return std::ranges::any_of(modifiers.keywords,
                                   [keyword](const auto &name) { return name.text == keyword; });
    }

    using Substitution = std::unordered_map<Type, Type>;

    struct BoundUse {
        std::vector<Type> parameters;
        std::vector<Type> arguments;
        SourceSpan span;
        Id unit;
    };

    std::vector<Type> declare_parameters(std::span<const ast::GenericParameter> declarations) {
        std::vector<Type> parameters;
        for (const auto &decl : declarations) {
            auto type = result_.module.types.intern(
                {.kind = StructuralKind::TypeParameter, .declaration = nextTypeParameter_++},
                decl.name.text);
            parameters.push_back(type);
        }
        return parameters;
    }

    void enter_parameters(std::span<const ast::GenericParameter> declarations,
                          std::span<const Type> parameters, bool resolveBounds,
                          bool preserveExisting = false) {
        if (!preserveExisting) {
            activeTypeParameters_.clear();
        }
        std::unordered_set<std::string_view> declared;
        for (Id index = 0; index < declarations.size(); ++index) {
            const auto &name = declarations[index].name;
            if (declared.insert(name.text).second) {
                activeTypeParameters_.insert_or_assign(name.text, parameters[index]);
            } else if (resolveBounds) {
                report(name.span, "duplicate type parameter '" + name.text + "'");
            }
        }
        if (!resolveBounds) {
            return;
        }
        for (Id index = 0; index < declarations.size(); ++index) {
            auto &bounds = genericBounds_[parameters[index]];
            for (const auto &syntax : declarations[index].bounds) {
                const auto type = type_of(syntax, currentUnit_);
                const auto nominal = declaration_id(type);
                if (nominal &&
                    result_.module.nominalTypes[*nominal].kind == ast::NominalKind::Interface &&
                    !result_.module.nominalTypes[*nominal].underlying) {
                    bounds.push_back(type);
                } else if (type != Type::Error) {
                    report(syntax.span, "generic bounds must be interface types");
                }
            }
        }
    }

    void register_nominal_parameters() {
        nominalGenericParameters_.resize(result_.module.nominalTypes.size());
        nominalDeclarations_.resize(result_.module.nominalTypes.size());
        nominalBaseTypes_.resize(result_.module.nominalTypes.size());
        for (Id unit = 0; unit < units_.size(); ++unit) {
            const auto &symbols = moduleScopes_[unit].nominals;
            for (const auto &declaration : units_[unit].syntax.get().nominals) {
                const auto symbol = symbols.find(declaration.name.text);
                if (symbol != symbols.end() && symbol->second.declaration == &declaration) {
                    const auto id = symbol->second.id;
                    nominalDeclarations_[id] = &declaration;
                    nominalGenericParameters_[id] = declare_parameters(declaration.generics);
                    result_.module.nominalTypes[id].genericParameters =
                        nominalGenericParameters_[id];
                    for (const auto &parameter : declaration.generics) {
                        result_.module.nominalTypes[id].variance.push_back(parameter.variance);
                    }
                }
            }
        }
    }

    std::optional<Id> declaration_id(Type type) const {
        if (const auto *instance = result_.module.types.find(type);
            instance && instance->shape.kind == StructuralKind::NominalInstance) {
            return instance->shape.declaration;
        }
        return nominal_id(type);
    }

    std::span<const Type> instance_arguments(Type type) const {
        if (const auto *instance = result_.module.types.find(type);
            instance && instance->shape.kind == StructuralKind::NominalInstance) {
            return instance->shape.arguments;
        }
        return {};
    }

    static Substitution substitutions(std::span<const Type> parameters,
                                      std::span<const Type> arguments) {
        Substitution result;
        for (Id index = 0; index < parameters.size() && index < arguments.size(); ++index) {
            result.try_emplace(parameters[index], arguments[index]);
        }
        return result;
    }

    Type substitute(Type type, const Substitution &replacements) {
        if (const auto it = replacements.find(type); it != replacements.end()) {
            return it->second;
        }
        const auto *entry = result_.module.types.find(type);
        if (!entry || entry->shape.arguments.empty()) {
            return type;
        }
        auto shape = entry->shape;
        for (auto &argument : shape.arguments) {
            argument = substitute(argument, replacements);
        }
        if (shape == entry->shape) {
            return type;
        }
        const auto name = entry->name.substr(0, entry->name.find('<'));
        return structural_type(std::move(shape), name);
    }

    bool assignable(Type actual, Type expected, unsigned depth = 0) {
        if (actual == expected) {
            return true;
        }
        if (depth >= 64) {
            return false;
        }
        if (const auto *wanted = result_.module.types.find(expected);
            wanted && wanted->shape.kind == StructuralKind::Function) {
            const auto *provided = result_.module.types.find(actual);
            if (!provided || provided->shape.kind != StructuralKind::Function ||
                provided->shape.asynchronous != wanted->shape.asynchronous ||
                provided->shape.arguments.size() != wanted->shape.arguments.size()) {
                return false;
            }
            const auto &input = wanted->shape.arguments;
            const auto &output = provided->shape.arguments;
            for (Id index = 0; index + 1 < input.size(); ++index) {
                if (!assignable(input[index], output[index], depth + 1)) {
                    return false;
                }
            }
            return assignable(output.back(), input.back(), depth + 1);
        }
        const auto target = declaration_id(expected);
        if (!target || result_.module.nominalTypes[*target].underlying) {
            return false;
        }
        if (const auto known = genericBounds_.find(actual); known != genericBounds_.end()) {
            return std::ranges::any_of(
                known->second, [&](Type bound) { return assignable(bound, expected, depth + 1); });
        }
        const auto origin = declaration_id(actual);
        if (!origin || result_.module.nominalTypes[*origin].underlying) {
            return false;
        }
        const auto provided = instance_arguments(actual);
        if (origin == target) {
            const auto wanted = instance_arguments(expected);
            const auto *decl = nominalDeclarations_[*origin];
            if (!decl || provided.size() != wanted.size() ||
                provided.size() != decl->generics.size()) {
                return false;
            }
            for (Id index = 0; index < provided.size(); ++index) {
                const auto variance = decl->generics[index].variance;
                if (provided[index] != wanted[index] &&
                    (variance == ast::Variance::Invariant ||
                     (variance == ast::Variance::Covariant &&
                      !assignable(provided[index], wanted[index], depth + 1)) ||
                     (variance == ast::Variance::Contravariant &&
                      !assignable(wanted[index], provided[index], depth + 1)))) {
                    return false;
                }
            }
            return true;
        }
        const auto bindings = substitutions(nominalGenericParameters_[*origin], provided);
        return std::ranges::any_of(nominalBaseTypes_[*origin], [&](Type base) {
            return assignable(substitute(base, bindings), expected, depth + 1);
        });
    }

    std::optional<std::pair<Type, Type>> unsatisfied_bound(const BoundUse &use) {
        const auto bindings = substitutions(use.parameters, use.arguments);
        for (Id index = 0; index < use.parameters.size(); ++index) {
            const auto entry = genericBounds_.find(use.parameters[index]);
            if (entry == genericBounds_.end()) {
                continue;
            }
            for (const auto bound : entry->second) {
                const auto expected = substitute(bound, bindings);
                if (!assignable(use.arguments[index], expected)) {
                    return std::pair(use.arguments[index], expected);
                }
            }
        }
        return std::nullopt;
    }

    void validate_bounds(const BoundUse &use) {
        if (const auto violation = unsatisfied_bound(use)) {
            report_at(use.unit, use.span,
                      std::string(describe_type(violation->first)) +
                          " does not satisfy interface bound " +
                          std::string(describe_type(violation->second)));
        }
    }

    void validate_nominals() {
        nominalContracts_.resize(result_.module.nominalTypes.size());
        auto &contracts = nominalContracts_;
        for (currentUnit_ = 0; currentUnit_ < units_.size(); ++currentUnit_) {
            const auto &symbols = moduleScopes_[currentUnit_].nominals;
            for (const auto &nominal : input().nominals) {
                const auto symbol = symbols.find(nominal.name.text);
                if (symbol == symbols.end() || symbol->second.declaration != &nominal) {
                    continue;
                }
                const auto id = symbol->second.id;
                validate_variance(nominal, result_.diagnostics, currentUnit_);
                enter_parameters(nominal.generics, nominalGenericParameters_[id], true);
                if (nominal.kind == ast::NominalKind::Enum) {
                    validate_enum(nominal, result_.module.nominalTypes[id]);
                } else {
                    auto &contract = contracts[id];
                    contract.declaration = &nominal;
                    resolve_bases(contract);
                    nominalBaseTypes_[id] = contract.baseTypes;
                }
                activeTypeParameters_.clear();
            }
        }
        nominalBasesReady_ = true;
        for (Id id = 0; id < contracts.size(); ++id) {
            resolve_inheritance(id, contracts);
        }
    }

    void resolve_bases(NominalContract &contract) {
        using Kind = ast::NominalKind;
        const auto &nominal = *contract.declaration;
        std::unordered_set<Id> seen;
        bool hasClass = false;
        for (const auto &source : nominal.bases) {
            const auto type = type_of(source, currentUnit_);
            if (type == Type::Error) {
                contract.state = InheritanceState::Invalid;
                continue;
            }
            const auto id = declaration_id(type);
            const auto validBase = id && !result_.module.nominalTypes[*id].underlying;
            const auto baseKind = validBase ? result_.module.nominalTypes[*id].kind : Kind::Enum;
            if (nominal.kind == Kind::Interface && baseKind != Kind::Interface) {
                report(source.span, "interface bases must be interfaces");
            } else if (baseKind == Kind::Enum) {
                report(source.span, "class bases must be classes or interfaces");
            } else if (!seen.insert(*id).second) {
                report(source.span,
                       "duplicate base type '" + std::string(describe_type(type)) + "'");
            } else if (baseKind == Kind::Class && std::exchange(hasClass, true)) {
                report(source.span, "a class may have at most one base class");
            } else {
                contract.bases.push_back(*id);
                contract.baseTypes.push_back(type);
                continue;
            }
            contract.state = InheritanceState::Invalid;
        }
    }

    MethodSignature member_signature(const ast::Function &source, Id owner) {
        check_visibility(source.modifiers, source.name.span);
        MethodSignature method{.source = &source,
                               .owner = owner,
                               .generics = declare_parameters(source.generics),
                               .asynchronous = has_modifier(source.modifiers, "async"),
                               .staticMethod = has_modifier(source.modifiers, "static")};
        auto saved = activeTypeParameters_;
        enter_parameters(source.generics, method.generics, true, true);
        std::unordered_set<std::string_view> names;
        for (Id index = 0; index < source.params.size(); ++index) {
            const auto &param = source.params[index];
            if (!names.insert(param.name.text).second) {
                report(param.name.span, "duplicate parameter '" + param.name.text + "'");
            }
            if (param.defaultValue && !method.requiredParameters) {
                method.requiredParameters = index;
            } else if (!param.defaultValue && method.requiredParameters) {
                report(param.span, "required parameters must precede default parameters");
            }
            method.params.push_back(value_type(param.type));
        }
        if (source.result) {
            method.result = type_of(*source.result, currentUnit_);
        }
        activeTypeParameters_ = std::move(saved);
        return method;
    }

    bool same_method(const MethodSignature &left, const MethodSignature &right) {
        if (left.source->name.text != right.source->name.text ||
            left.params.size() != right.params.size() ||
            left.generics.size() != right.generics.size()) {
            return false;
        }
        const auto bindings = substitutions(right.generics, left.generics);
        return std::ranges::equal(left.params, right.params, [&](Type first, Type second) {
            return first == substitute(second, bindings);
        });
    }

    bool compatible_method(const MethodSignature &left, const MethodSignature &right) {
        const auto bindings = substitutions(right.generics, left.generics);
        if (left.result != substitute(right.result, bindings) ||
            left.asynchronous != right.asynchronous || left.staticMethod != right.staticMethod) {
            return false;
        }
        for (Id index = 0; index < left.generics.size(); ++index) {
            const auto &leftBounds = genericBounds_.at(left.generics[index]);
            const auto &rightBounds = genericBounds_.at(right.generics[index]);
            if (!std::ranges::is_permutation(
                    leftBounds, rightBounds,
                    [&](Type first, Type second) { return first == second; }, std::identity{},
                    [&](Type second) { return substitute(second, bindings); })) {
                return false;
            }
        }
        return true;
    }

    MethodSignature specialize_method(MethodSignature method, Substitution bindings) {
        const auto affectsBounds = std::ranges::any_of(method.generics, [&](Type parameter) {
            return std::ranges::any_of(genericBounds_.at(parameter), [&](Type bound) {
                return substitute(bound, bindings) != bound;
            });
        });
        if (affectsBounds) {
            const auto original = method.generics;
            method.generics = declare_parameters(method.source->generics);
            for (Id index = 0; index < original.size(); ++index) {
                bindings.emplace(original[index], method.generics[index]);
            }
            for (Id index = 0; index < original.size(); ++index) {
                // Copy first. Inserting specialized bounds may rehash the table.
                const auto bounds = genericBounds_.at(original[index]);
                auto &specialized = genericBounds_[method.generics[index]];
                for (const auto bound : bounds) {
                    specialized.push_back(substitute(bound, bindings));
                }
            }
        }
        for (auto &parameter : method.params) {
            parameter = substitute(parameter, bindings);
        }
        method.result = substitute(method.result, bindings);
        return method;
    }

    Type abstract_member(const ast::Nominal &nominal, std::string_view name) {
        return result_.module.types.intern(
            {.kind = StructuralKind::TypeParameter, .declaration = nextTypeParameter_++},
            nominal.name.text + "." + std::string(name));
    }

    std::optional<Type> member_type(const ast::TypeSyntax &syntax, Id unit, unsigned depth) {
        if (!activeMemberTypes_ || currentUnit_ != unit || !syntax.parts.empty()) {
            return std::nullopt;
        }
        const auto &name = syntax.name.text;
        if (const auto it = activeMemberTypes_->aliases.find(name);
            it != activeMemberTypes_->aliases.end()) {
            auto &alias = it->second;
            if (alias.visiting) {
                report(syntax.span, "cyclic member type alias involving '" + name + "'");
                return Type::Error;
            }
            if (!alias.type) {
                alias.visiting = true;
                alias.type = type_of(alias.declaration->target, unit, depth + 1);
                alias.visiting = false;
            }
            return alias.type;
        }
        if (const auto it = activeMemberTypes_->associated.find(name);
            it != activeMemberTypes_->associated.end()) {
            return it->second.type;
        }
        return std::nullopt;
    }

    void register_member_types(NominalContract &contract) {
        const auto &nominal = *contract.declaration;
        for (const auto &member : nominal.associatedTypes) {
            check_visibility(member.modifiers, member.name.span);
            if (nominal.kind != ast::NominalKind::Interface) {
                report(member.name.span,
                       "only interfaces can declare associated type requirements");
            } else if (has_modifier(member.modifiers, "private") ||
                       has_modifier(member.modifiers, "protected")) {
                report(member.name.span, "associated type requirements must be public");
            } else if (is_builtin_type_name(member.name.text) ||
                       activeTypeParameters_.contains(member.name.text) ||
                       contract.associated.contains(member.name.text)) {
                report(member.name.span, "duplicate member type '" + member.name.text + "'");
            } else {
                contract.associated.emplace(
                    member.name.text,
                    AssociatedMember{abstract_member(nominal, member.name.text), true, {}});
            }
        }
        for (const auto &alias : nominal.aliases) {
            check_visibility(alias.modifiers, alias.name.span);
            const auto name = alias.name.text;
            if (alias.distinct) {
                report(alias.span, "distinct member type aliases are not supported");
            } else if (is_builtin_type_name(name) || activeTypeParameters_.contains(name) ||
                       !contract.aliases.try_emplace(name, Alias{&alias, std::nullopt}).second) {
                report(alias.name.span, "duplicate member type '" + name + "'");
            }
        }
    }

    Substitution associated_substitutions(const NominalContract &base,
                                          const NominalContract &derived) const {
        Substitution bindings;
        for (const auto &[name, member] : base.associated) {
            if (member.abstract) {
                bindings.emplace(member.type, derived.associated.at(name).type);
            }
        }
        return bindings;
    }

    void resolve_member_types(NominalContract &contract,
                              std::span<const NominalContract> contracts) {
        const auto &nominal = *contract.declaration;
        for (Id edge = 0; edge < contract.bases.size(); ++edge) {
            const auto base = contract.bases[edge];
            const auto bindings = substitutions(nominalGenericParameters_[base],
                                                instance_arguments(contract.baseTypes[edge]));
            for (const auto &[name, member] : contracts[base].associated) {
                const auto found = contract.associated.find(name);
                const auto type = member.abstract ? Type::Error : substitute(member.type, bindings);
                if (found == contract.associated.end()) {
                    contract.associated.emplace(
                        name,
                        AssociatedMember{member.abstract ? abstract_member(nominal, name) : type,
                                         member.abstract,
                                         {}});
                } else if (!member.abstract) {
                    auto &prior = found->second;
                    if (!prior.abstract && prior.type != type) {
                        report(nominal.name.span,
                               "conflicting definitions for associated type '" + name + "'");
                    }
                    prior.type = type;
                    prior.abstract = false;
                }
            }
        }
        register_member_types(contract);
        contract.memberTypeState = MemberTypeState::Resolving;
        for (const auto &alias : nominal.aliases) {
            const auto &name = alias.name.text;
            if (!contract.aliases.contains(name) ||
                contract.aliases.at(name).declaration != &alias) {
                continue;
            }
            const auto type = *member_type(
                {.form = ast::TypeForm::Named, .name = alias.name, .span = alias.name.span},
                currentUnit_, 0);
            if (const auto member = contract.associated.find(name);
                member != contract.associated.end()) {
                if (has_modifier(alias.modifiers, "private") ||
                    has_modifier(alias.modifiers, "protected")) {
                    report(alias.name.span, "associated type definitions must be public");
                }
                if (!member->second.abstract && member->second.type != type) {
                    report(alias.name.span, "cannot redefine associated type '" + name + "'");
                }
                if (type == Type::Unit) {
                    report(alias.target.span, "associated types must be storable");
                }
                member->second.type = type;
                member->second.abstract = false;
            }
        }
        for (Id edge = 0; edge < contract.bases.size(); ++edge) {
            const auto base = contract.bases[edge];
            const auto generics = substitutions(nominalGenericParameters_[base],
                                                instance_arguments(contract.baseTypes[edge]));
            const auto &parent = contracts[base];
            const auto associated = associated_substitutions(parent, contract);
            for (const auto &[name, member] : parent.associated) {
                auto &bounds = contract.associated.at(name).bounds;
                for (const auto bound : member.bounds) {
                    const auto resolved = substitute(substitute(bound, generics), associated);
                    if (std::ranges::find(bounds, resolved) == bounds.end()) {
                        bounds.push_back(resolved);
                    }
                }
            }
        }
        for (const auto &member : nominal.associatedTypes) {
            const auto found = contract.associated.find(member.name.text);
            if (found == contract.associated.end()) {
                continue;
            }
            for (const auto &syntax : member.bounds) {
                const auto bound = type_of(syntax, currentUnit_);
                const auto declaration = declaration_id(bound);
                if (declaration && *declaration < nominalContracts_.size() &&
                    result_.module.nominalTypes[*declaration].kind == ast::NominalKind::Interface) {
                    found->second.bounds.push_back(bound);
                } else if (bound != Type::Error) {
                    report(syntax.span, "associated type bounds must be interface types");
                }
            }
        }
        for (const auto &[name, member] : contract.associated) {
            if (member.abstract) {
                genericBounds_[member.type] = member.bounds;
                if (nominal.kind == ast::NominalKind::Class) {
                    report(nominal.name.span, "class '" + nominal.name.text +
                                                  "' does not define associated type '" + name +
                                                  "'");
                }
            } else if (member.type != Type::Error) {
                for (const auto bound : member.bounds) {
                    if (!assignable(member.type, bound)) {
                        report(nominal.name.span, "associated type '" + name +
                                                      "' does not satisfy bound '" +
                                                      std::string(describe_type(bound)) + "'");
                    }
                }
            }
        }
    }

    bool ensure_member_types(Id id, unsigned depth = 0) {
        auto &contract = nominalContracts_[id];
        if (contract.memberTypeState == MemberTypeState::Complete) {
            return true;
        }
        if (contract.memberTypeState != MemberTypeState::Pending ||
            contract.state == InheritanceState::Invalid || depth >= 64) {
            return false;
        }
        contract.memberTypeState = MemberTypeState::Collecting;
        for (const auto base : contract.bases) {
            if (!ensure_member_types(base, depth + 1)) {
                // Keep the declaration retryable after an independent resolution finishes.
                contract.memberTypeState = MemberTypeState::Pending;
                return false;
            }
        }
        const auto savedUnit = std::exchange(currentUnit_, result_.module.nominalTypes[id].source);
        const auto savedNominal = std::exchange(activeNominal_, id);
        auto *savedMembers = std::exchange(activeMemberTypes_, &contract);
        auto savedParameters = std::move(activeTypeParameters_);
        enter_parameters(contract.declaration->generics, nominalGenericParameters_[id], false);
        resolve_member_types(contract, nominalContracts_);
        activeTypeParameters_ = std::move(savedParameters);
        activeMemberTypes_ = savedMembers;
        activeNominal_ = savedNominal;
        currentUnit_ = savedUnit;
        contract.memberTypeState = MemberTypeState::Complete;
        return true;
    }

    std::optional<Type> qualified_member_type(const ast::Name &name, Id unit, unsigned depth) {
        const auto dot = name.text.rfind('.');
        if (dot == std::string::npos) {
            return std::nullopt;
        }
        const auto owner = name.text.substr(0, dot);
        const auto location = locate(unit, owner);
        const auto &symbols = moduleScopes_[location.unit].nominals;
        const auto found = symbols.find(location.name);
        if (found == symbols.end() || found->second.declaration->kind == ast::NominalKind::Enum) {
            return std::nullopt;
        }
        const auto id = found->second.id;
        auto &contract = nominalContracts_[id];
        const auto &declaration = *found->second.declaration;
        if (location.external && !is_public(declaration.modifiers)) {
            report_at(unit, name.span, "type '" + owner + "' is not public");
            return Type::Error;
        }
        if (!declaration.generics.empty() && activeNominal_ != id) {
            report_at(unit, name.span, "qualified member type requires a concrete owner type");
            return Type::Error;
        }
        if (!nominalBasesReady_) {
            report_at(unit, name.span,
                      "qualified member types require a complete nominal declaration header");
            return Type::Error;
        }
        if (contract.memberTypeState != MemberTypeState::Resolving && !ensure_member_types(id)) {
            report_at(unit, name.span,
                      "cyclic member type resolution involving '" + name.text + "'");
            return Type::Error;
        }
        const auto member = name.text.substr(dot + 1);
        if (const auto alias = contract.aliases.find(member); alias != contract.aliases.end()) {
            if (!can_access_member(alias->second.declaration->modifiers, id)) {
                report_at(unit, name.span, "member type '" + name.text + "' is not accessible");
                return Type::Error;
            }
            if (alias->second.visiting) {
                report_at(unit, name.span,
                          "cyclic member type alias involving '" + name.text + "'");
                return Type::Error;
            }
            const auto savedUnit = std::exchange(currentUnit_, location.unit);
            const auto savedNominal = std::exchange(activeNominal_, id);
            auto *savedMembers = std::exchange(activeMemberTypes_, &contract);
            auto savedParameters = std::move(activeTypeParameters_);
            enter_parameters(declaration.generics, nominalGenericParameters_[id], false);
            const auto type = member_type(
                {.form = ast::TypeForm::Named, .name = {member, name.span}, .span = name.span},
                currentUnit_, depth);
            activeTypeParameters_ = std::move(savedParameters);
            activeMemberTypes_ = savedMembers;
            activeNominal_ = savedNominal;
            currentUnit_ = savedUnit;
            return type.value_or(Type::Error);
        }
        if (const auto associated = contract.associated.find(member);
            associated != contract.associated.end()) {
            if (!associated->second.abstract) {
                return associated->second.type;
            }
            report_at(unit, name.span,
                      "associated type '" + member + "' has no concrete definition");
            return Type::Error;
        }
        report_at(unit, name.span, "unknown member type '" + name.text + "'");
        return Type::Error;
    }

    void resolve_members(NominalContract &contract, Id id) {
        const auto &nominal = *contract.declaration;
        for (const auto &field : nominal.fields) {
            check_visibility(field.modifiers, field.name.span);
            if (nominal.kind == ast::NominalKind::Interface) {
                report(field.name.span, "interfaces cannot declare fields");
            }
            const auto type = field.type ? value_type(*field.type) : Type::Error;
            if (!contract.fields.try_emplace(field.name.text, FieldSignature{&field, type, id})
                     .second) {
                report(field.name.span, "duplicate field '" + field.name.text + "'");
            }
        }
        for (const auto &constructor : nominal.constructors) {
            auto signature = member_signature(constructor, id);
            if (signature.staticMethod || signature.asynchronous) {
                report(constructor.name.span, "constructors cannot be static or async");
            }
            if (std::ranges::any_of(contract.constructors, [&](const auto &other) {
                    return same_method(signature, other);
                })) {
                report(constructor.name.span, "duplicate constructor signature");
            } else {
                contract.constructors.push_back(std::move(signature));
            }
        }
        for (const auto &method : nominal.methods) {
            if (contract.fields.contains(method.name.text)) {
                report(method.name.span, "method conflicts with field '" + method.name.text + "'");
            }
            if (nominal.kind == ast::NominalKind::Class && !method.hasBody) {
                report(method.name.span, "class methods require a body");
            }
            auto signature = member_signature(method, id);
            if (std::ranges::any_of(contract.methods, [&](const auto &other) {
                    return same_method(signature, other);
                })) {
                report(method.name.span,
                       "duplicate method signature for '" + method.name.text + "'");
            } else {
                contract.methods.push_back(std::move(signature));
            }
        }
    }

    static bool inherits(Id child, Id ancestor, std::span<const NominalContract> contracts) {
        std::vector<Id> pending{child};
        std::unordered_set<Id> visited;
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (node == ancestor) {
                return true;
            }
            if (visited.insert(node).second) {
                const auto &bases = contracts[node].bases;
                pending.insert(pending.end(), bases.begin(), bases.end());
            }
        }
        return false;
    }

    void complete_contract(Id id, std::span<NominalContract> contracts) {
        auto &contract = contracts[id];
        const auto &nominal = *contract.declaration;
        const auto source = result_.module.nominalTypes[id].source;
        const bool interface = nominal.kind == ast::NominalKind::Interface;
        if (!ensure_member_types(id)) {
            contract.state = InheritanceState::Invalid;
            return;
        }
        currentUnit_ = source;
        enter_parameters(nominal.generics, nominalGenericParameters_[id], false);
        activeNominal_ = id;
        activeMemberTypes_ = &contract;
        resolve_members(contract, id);
        activeMemberTypes_ = nullptr;
        activeNominal_.reset();
        activeTypeParameters_.clear();
        const auto find = [&](const MethodSignature &signature) {
            return std::ranges::find_if(contract.effective, [&](const auto &method) {
                return same_method(signature, method.signature);
            });
        };
        const auto report_incompatible = [&](SourceSpan span, const MethodSignature &signature) {
            report_at(source, span,
                      "incompatible signature for inherited method '" +
                          signature.source->name.text + "'");
        };
        for (Id edge = 0; edge < contract.bases.size(); ++edge) {
            const auto base = contract.bases[edge];
            const auto bindings = substitutions(nominalGenericParameters_[base],
                                                instance_arguments(contract.baseTypes[edge]));
            const auto associated = associated_substitutions(contracts[base], contract);
            for (auto method : contracts[base].effective) {
                method.signature = specialize_method(
                    specialize_method(std::move(method.signature), bindings), associated);
                const auto prior = find(method.signature);
                if (prior == contract.effective.end()) {
                    contract.effective.push_back(method);
                    continue;
                }
                if (!compatible_method(prior->signature, method.signature)) {
                    report_incompatible(nominal.name.span, method.signature);
                    continue;
                }
                prior->interfaceMethod |= method.interfaceMethod;
                for (const auto slot : method.interfaceSlots) {
                    if (std::ranges::find(prior->interfaceSlots, slot) ==
                        prior->interfaceSlots.end()) {
                        prior->interfaceSlots.push_back(slot);
                    }
                }
                if (method.classImplementation && !prior->classImplementation) {
                    prior->signature = method.signature;
                }
                prior->classImplementation |= method.classImplementation;
                for (const auto provider : method.defaults) {
                    if (std::ranges::find(prior->defaults, provider) == prior->defaults.end()) {
                        prior->defaults.push_back(provider);
                    }
                }
            }
        }
        for (const auto &method : contract.methods) {
            const bool hidden = has_modifier(method.source->modifiers, "private") ||
                                has_modifier(method.source->modifiers, "protected");
            const auto prior = find(method);
            if (prior != contract.effective.end() && !compatible_method(prior->signature, method)) {
                report_incompatible(method.source->name.span, method);
                continue;
            }
            if (hidden &&
                (interface || (prior != contract.effective.end() && prior->interfaceMethod))) {
                report_at(source, method.source->name.span, "interface method must be public");
                continue;
            }
            if (has_modifier(method.source->modifiers, "private")) {
                continue;
            }
            EffectiveMethod effective{
                .signature = method,
                .interfaceMethod =
                    interface || (prior != contract.effective.end() && prior->interfaceMethod),
                .classImplementation = !interface};
            if (prior != contract.effective.end()) {
                effective.interfaceSlots = prior->interfaceSlots;
            }
            if (interface && !method.staticMethod) {
                const auto slot =
                    interfaceSlots_.try_emplace(method.source, interfaceSlots_.size());
                effective.interfaceSlots.push_back(slot.first->second);
            }
            if (interface && method.source->hasBody) {
                effective.defaults.push_back(id);
            }
            if (prior != contract.effective.end()) {
                *prior = std::move(effective);
            } else {
                contract.effective.push_back(std::move(effective));
            }
        }
        for (auto &method : contract.effective) {
            if (!method.interfaceMethod || method.classImplementation) {
                method.defaults.clear();
                continue;
            }
            const auto &name = method.signature.source->name.text;
            if (!interface && method.defaults.empty()) {
                report_at(source, nominal.name.span,
                          "class '" + nominal.name.text + "' does not implement method '" + name +
                              "'");
            }
            std::vector<Id> mostSpecific;
            for (const auto provider : method.defaults) {
                if (std::ranges::none_of(method.defaults, [&](Id other) {
                        return provider != other && inherits(other, provider, contracts);
                    })) {
                    mostSpecific.push_back(provider);
                }
            }
            method.defaults = std::move(mostSpecific);
            if (method.defaults.size() > 1) {
                report_at(source, nominal.name.span,
                          "conflicting defaults for method '" + name + "'");
            }
        }
    }

    void resolve_inheritance(Id start, std::span<NominalContract> contracts) {
        using State = InheritanceState;
        if (!contracts[start].declaration || contracts[start].state != State::Pending) {
            return;
        }
        struct Step {
            Id id;
            std::size_t nextBase{};
        };
        std::vector<Step> pending{{start}};
        contracts[start].state = State::Active;
        while (!pending.empty()) {
            auto &step = pending.back();
            auto &contract = contracts[step.id];
            if (contract.state == State::Invalid) {
                pending.pop_back();
            } else if (step.nextBase == contract.bases.size()) {
                complete_contract(step.id, contracts);
                if (contract.state == State::Active) {
                    contract.state = State::Complete;
                }
                pending.pop_back();
            } else {
                const auto base = contract.bases[step.nextBase];
                switch (contracts[base].state) {
                case State::Pending:
                    contracts[base].state = State::Active;
                    pending.push_back({base});
                    break;
                case State::Active:
                    report_at(result_.module.nominalTypes[step.id].source,
                              contract.declaration->name.span,
                              "cyclic inheritance involving '" + contract.declaration->name.text +
                                  "'");
                    [[fallthrough]];
                case State::Invalid:
                    contract.state = State::Invalid;
                    break;
                case State::Complete:
                    ++step.nextBase;
                    break;
                }
            }
        }
    }

    std::optional<std::int64_t> explicit_tag(ast::ExprId id) {
        const auto &source = input().expressions[id];
        const auto signedLiteral = source.kind == ast::ExprKind::Unary &&
                                   (source.token.text == "-" || source.token.text == "+");
        const auto &digits = signedLiteral ? input().expressions[source.operands.front()] : source;
        if (digits.kind != ast::ExprKind::Integer) {
            report(source.span, "enum tag must be a signed integer literal");
            return std::nullopt;
        }
        Expr parsed{.kind = ExprKind::Integer, .type = Type::Error, .span = source.span};
        set_integer(parsed, digits.token.text, signedLiteral && source.token.text == "-");
        return parsed.type == Type::Int ? std::optional(parsed.integer) : std::nullopt;
    }

    void check_foreign_function(const ast::Function &source, const Function &function, Id id) {
        if (!source.foreignAbi || source.foreignAbi->text != "\"C\"") {
            report(source.span, "foreign functions require the explicit \"C\" ABI");
        }
        if (source.hasBody || !source.generics.empty() || function.asynchronous ||
            function.requiredParameters) {
            report(source.span, "C ABI declarations cannot have a body, generic parameters, "
                                "async, or default arguments");
        }
        if (!hir::is_c_abi_symbol(source.name.text)) {
            report(source.name.span, "invalid or reserved C ABI symbol");
        } else if (source.name.text == "putchar" && (function.result != Type::Int32 ||
                                                     function.params != std::vector{Type::Int32})) {
            report(source.span, "C ABI declaration conflicts with the platform putchar signature");
        }
        for (Id index = 0; index < function.params.size(); ++index) {
            const auto type = function.params[index];
            if (type != Type::Error && !hir::is_c_abi_scalar(type)) {
                report(source.params[index].type.span, "C ABI parameter type must be a 32-bit or "
                                                       "64-bit integer or floating-point scalar");
            }
        }
        if (function.result != Type::Unit && function.result != Type::Error &&
            !hir::is_c_abi_scalar(function.result)) {
            report(source.result->span, "C ABI result type must be Unit or a 32-bit or "
                                        "64-bit integer or floating-point scalar");
        }
        const auto [symbol, inserted] = foreignSymbols_.try_emplace(function.name, id);
        if (!inserted) {
            const auto &prior = result_.module.functions[symbol->second];
            if (prior.params != function.params || prior.result != function.result) {
                report(source.name.span, "conflicting C ABI signature for '" + function.name + "'");
            }
        }
    }

    void add_signature(const ast::Function &source, Id id) {
        const bool foreign = has_modifier(source.modifiers, "extern");
        if ((!source.hasBody && !foreign) || !source.modifiers.attributes.empty() ||
            std::ranges::any_of(source.modifiers.keywords, [](const auto &item) {
                return item.text != "public" && item.text != "private" && item.text != "async" &&
                       item.text != "extern";
            })) {
            report(source.span, "this function declaration is not supported by the native checker");
        }
        auto genericParameters = declare_parameters(source.generics);
        enter_parameters(source.generics, genericParameters, true);
        Function function{
            .name = source.name.text,
            .result = source.result ? type_of(*source.result, currentUnit_) : Type::Unit,
            .span = source.span,
            .source = currentUnit_,
            .asynchronous = std::ranges::any_of(
                source.modifiers.keywords, [](const auto &item) { return item.text == "async"; }),
            .genericParameters = std::move(genericParameters),
            .foreignC = foreign};
        for (Id index = 0; index < source.params.size(); ++index) {
            const auto &param = source.params[index];
            if (param.defaultValue && !function.requiredParameters) {
                function.requiredParameters = index;
            } else if (!param.defaultValue && function.requiredParameters) {
                report(param.span, "required parameter follows a default argument");
            }
            function.params.push_back(value_type(param.type));
        }
        if (foreign) {
            check_foreign_function(source, function, id);
        }
        activeTypeParameters_.clear();
        if (currentUnit_ == 0 && function.name == "main" &&
            (!function.params.empty() || !function.genericParameters.empty() ||
             (function.result != Type::Unit && function.result != Type::Int))) {
            report(source.name.span, "main must take no parameters and return Unit or Int");
        }
        for (const auto &overload : moduleScopes_[currentUnit_].functions.at(source.name.text)) {
            if (overload.id >= id) {
                break;
            }
            const auto &prior = result_.module.functions[overload.id];
            const auto equivalent =
                substitutions(function.genericParameters, prior.genericParameters);
            if (prior.genericParameters.size() == function.genericParameters.size() &&
                prior.params.size() == function.params.size() &&
                std::ranges::equal(
                    prior.params, function.params, std::equal_to<>{}, std::identity{},
                    [&](Type parameter) { return substitute(parameter, equivalent); })) {
                report(source.name.span,
                       "duplicate function signature for '" + source.name.text + "'");
                break;
            }
        }
        if (id != result_.module.functions.size()) {
            throw std::logic_error("function IDs are not in declaration order");
        }
        result_.module.functions.push_back(std::move(function));
    }

    void bind_imports() {
        const auto targets = units_[currentUnit_].imports;
        const auto &imports = input().imports;
        if (targets.size() != imports.size()) {
            if (!imports.empty()) {
                report(imports.front().span, "module import could not be resolved");
            }
            return;
        }
        for (Id index = 0; index < imports.size(); ++index) {
            const auto &import = imports[index];
            const auto &target = targets[index];
            if (target.unit >= units_.size()) {
                report(import.span, "invalid resolved module");
                continue;
            }
            if (!import.members.empty()) {
                for (const auto &member : import.members) {
                    bind_import(member.alias.value_or(member.name), target.unit, member.name);
                }
            } else if (target.member) {
                bind_import(import.alias.value_or(*target.member), target.unit, target.member);
            } else {
                bind_import(import.alias.value_or(import.path.back()), target.unit, std::nullopt);
            }
        }
    }

    void bind_import(const ast::Name &name, Id unit, const std::optional<ast::Name> &member) {
        const auto &target = moduleScopes_[unit];
        if (member) {
            const auto function = target.functions.find(member->text);
            const auto alias = target.aliases.find(member->text);
            const auto nominal = target.nominals.find(member->text);
            if (function == target.functions.end() && alias == target.aliases.end() &&
                nominal == target.nominals.end()) {
                report(member->span, "unknown imported member '" + member->text + "'");
                return;
            }
            const bool visibleFunction =
                function != target.functions.end() &&
                std::ranges::any_of(function->second, [](const FunctionSymbol &symbol) {
                    return is_public(symbol.declaration->modifiers);
                });
            const bool visibleAlias =
                alias != target.aliases.end() && is_public(alias->second.declaration->modifiers);
            const bool visibleNominal = nominal != target.nominals.end() &&
                                        is_public(nominal->second.declaration->modifiers);
            if (!visibleFunction && !visibleAlias && !visibleNominal) {
                report(member->span, "imported member '" + member->text + "' is not public");
                return;
            }
        }
        auto &scope = moduleScopes_[currentUnit_];
        if (scope.functions.contains(name.text) || scope.aliases.contains(name.text) ||
            scope.nominals.contains(name.text) || is_builtin_type_name(name.text) ||
            name.text == "println" || is_variant_constructor(name.text) ||
            concurrency_operation(name.text) ||
            !scope.imports
                 .try_emplace(name.text, ImportBinding{unit, member ? std::optional(member->text)
                                                                    : std::nullopt})
                 .second) {
            report(name.span, "duplicate import binding '" + name.text + "'");
        }
    }

    SymbolLocation locate(Id unit, const std::string &name) const {
        const auto &scope = moduleScopes_[unit];
        const auto dot = name.find('.');
        if (dot != std::string::npos) {
            if (const auto binding = scope.imports.find(name.substr(0, dot));
                binding != scope.imports.end() && !binding->second.member) {
                return {binding->second.unit, name.substr(dot + 1), true};
            }
        } else if (const auto binding = scope.imports.find(name);
                   binding != scope.imports.end() && binding->second.member) {
            return {binding->second.unit, *binding->second.member, true};
        }
        return {unit, name, false};
    }

    void report_unimplemented_declarations() {
        for (const auto &item : input().globals) {
            report(item.span, "global bindings are not supported by the native checker");
        }
        for (const auto &alias : input().aliases) {
            if (!alias.modifiers.attributes.empty() ||
                std::ranges::any_of(alias.modifiers.keywords, [](const auto &modifier) {
                    return modifier.text != "public" && modifier.text != "private";
                })) {
                report(alias.span, "type alias modifiers are not supported by the native checker");
            }
        }
    }

    bool can_be_nullable(Type type) const {
        type = storage_type(type, result_.module.nominalTypes);
        if (const auto nominal = nominal_id(type)) {
            const auto kind = result_.module.nominalTypes[*nominal].kind;
            return kind == ast::NominalKind::Class || kind == ast::NominalKind::Interface;
        }
        if (type == Type::String || type == Type::IntArray || type == Type::StringIntMap ||
            type == Type::StringSet) {
            return true;
        }
        if (const auto *structural = result_.module.types.find(type)) {
            const auto kind = structural->shape.kind;
            if (kind == StructuralKind::NominalInstance) {
                const auto nominal =
                    result_.module.nominalTypes[structural->shape.declaration].kind;
                return nominal == ast::NominalKind::Class || nominal == ast::NominalKind::Interface;
            }
            return kind == StructuralKind::Array || kind == StructuralKind::Map ||
                   kind == StructuralKind::Set || kind == StructuralKind::Function;
        }
        return false;
    }

    std::string structural_name(const TypeShape &shape, std::string_view name) const {
        constexpr std::size_t maxLength = 256;
        std::string description;
        const auto append = [&](std::string_view part) {
            if (description.size() <= maxLength) {
                description += part.substr(0, maxLength + 1 - description.size());
            }
        };
        const auto &args = shape.arguments;
        if (shape.kind == StructuralKind::Nullable) {
            const auto *payload = result_.module.types.find(args[0]);
            const bool grouped = payload && payload->shape.kind == StructuralKind::Function;
            append(grouped ? "(" : "");
            append(describe_type(args[0]));
            append(grouped ? ")?" : "?");
        } else {
            const bool function = shape.kind == StructuralKind::Function;
            if (shape.asynchronous) {
                append("async ");
            }
            append(name);
            append(function ? "(" : "<");
            const auto arguments = args.size() - static_cast<std::size_t>(function);
            for (Id index = 0; index < arguments; ++index) {
                if (index != 0) {
                    append(", ");
                }
                append(describe_type(args[index]));
            }
            if (function) {
                append(") -> ");
                append(describe_type(args.back()));
            } else {
                append(">");
            }
        }
        if (description.size() > maxLength) {
            description.resize(maxLength - 3);
            description += "...";
        }
        return description;
    }

    Type type_of(const ast::TypeSyntax &syntax, Id unit, unsigned depth = 0) {
        if (depth >= 64) {
            report_at(unit, syntax.span, "type resolution nesting limit exceeded");
            return Type::Error;
        }
        struct Constructor {
            std::string_view name;
            StructuralKind kind;
            std::size_t arity;
        };
        static constexpr Constructor constructors[]{
            {"Array", StructuralKind::Array, 1},   {"Map", StructuralKind::Map, 2},
            {"Set", StructuralKind::Set, 1},       {"Option", StructuralKind::Option, 1},
            {"Result", StructuralKind::Result, 2}, {"Task", StructuralKind::Task, 1},
        };
        TypeShape shape{.kind = StructuralKind::Function, .asynchronous = syntax.asynchronous};
        std::string_view name;
        if (syntax.form == ast::TypeForm::Named) {
            if (unit == currentUnit_) {
                if (const auto found = activeTypeParameters_.find(syntax.name.text);
                    found != activeTypeParameters_.end()) {
                    if (!syntax.parts.empty()) {
                        report_at(unit, syntax.span, "type parameter does not accept arguments");
                        return Type::Error;
                    }
                    return found->second;
                }
            }
            if (const auto member = member_type(syntax, unit, depth)) {
                return *member;
            }
            const auto *constructor =
                std::ranges::find(constructors, syntax.name.text, &Constructor::name);
            if (constructor == std::end(constructors)) {
                if (syntax.parts.empty()) {
                    return named_type(syntax.name, unit, depth);
                }
                return apply_nominal(syntax, unit, depth);
            }
            if (syntax.parts.size() != constructor->arity) {
                report_at(unit, syntax.span,
                          syntax.name.text + " expects " + std::to_string(constructor->arity) +
                              " type arguments");
                return Type::Error;
            }
            shape.kind = constructor->kind;
            name = constructor->name;
        } else if (syntax.form == ast::TypeForm::Nullable) {
            shape.kind = StructuralKind::Nullable;
        }
        const bool collection = shape.kind == StructuralKind::Array ||
                                shape.kind == StructuralKind::Map ||
                                shape.kind == StructuralKind::Set;
        for (const auto &part : syntax.parts) {
            auto type = type_of(part, unit, depth + 1);
            if (collection && type == Type::Unit) {
                report_at(unit, part.span, "Unit cannot be stored in a collection");
                type = Type::Error;
            }
            shape.arguments.push_back(type);
        }
        if (std::ranges::find(shape.arguments, Type::Error) != shape.arguments.end()) {
            return Type::Error;
        }
        if (shape.kind == StructuralKind::Nullable && !can_be_nullable(shape.arguments[0])) {
            report_at(unit, syntax.span, "nullable types require a reference payload");
            return Type::Error;
        }
        return structural_type(std::move(shape), name);
    }

    Type structural_type(TypeShape shape, std::string_view name = {}) {
        if (const auto native = hir::native_specialization(shape)) {
            return *native;
        }
        auto display = structural_name(shape, name);
        return result_.module.types.intern(std::move(shape), std::move(display));
    }

    Type apply_nominal(const ast::TypeSyntax &syntax, Id unit, unsigned depth) {
        const auto location = locate(unit, syntax.name.text);
        const auto &nominals = moduleScopes_[location.unit].nominals;
        const auto symbol = nominals.find(location.name);
        if (symbol == nominals.end()) {
            report_at(unit, syntax.span, "unsupported generic type '" + syntax.name.text + "'");
            return Type::Error;
        }
        const auto &declaration = *symbol->second.declaration;
        if (location.external && !is_public(declaration.modifiers)) {
            report_at(unit, syntax.span, "type '" + syntax.name.text + "' is not public");
            return Type::Error;
        }
        const auto id = symbol->second.id;
        const auto &parameters = nominalGenericParameters_[id];
        if (parameters.size() != syntax.parts.size()) {
            report_at(unit, syntax.span,
                      syntax.name.text + " expects " + std::to_string(parameters.size()) +
                          " type arguments");
            return Type::Error;
        }
        TypeShape shape{.kind = StructuralKind::NominalInstance, .declaration = id};
        for (const auto &part : syntax.parts) {
            const auto argument = type_of(part, unit, depth + 1);
            if (argument == Type::Error) {
                return Type::Error;
            }
            shape.arguments.push_back(argument);
        }
        pendingBounds_.push_back({parameters, shape.arguments, syntax.span, unit});
        return structural_type(std::move(shape), declaration.name.text);
    }

    Type named_type(const ast::Name &name, Id unit, unsigned depth) {
        const ast::Name *current = &name;
        std::vector<Alias *> path;
        Type type = Type::Error;
        while (true) {
            auto savedNominal = activeNominal_;
            if (!path.empty()) {
                activeNominal_.reset();
            }
            const auto projection = qualified_member_type(*current, unit, depth);
            activeNominal_ = savedNominal;
            if (projection) {
                type = *projection;
                break;
            }
            if (const auto builtin = parse_type(current->text)) {
                type = *builtin;
                break;
            }
            const auto location = locate(unit, current->text);
            const auto &nominals = moduleScopes_[location.unit].nominals;
            if (const auto declaration = nominals.find(location.name);
                declaration != nominals.end()) {
                if (location.external && !is_public(declaration->second.declaration->modifiers)) {
                    report_at(unit, current->span, "type '" + current->text + "' is not public");
                } else if (!declaration->second.declaration->generics.empty()) {
                    report_at(unit, current->span,
                              "generic type '" + current->text + "' requires type arguments");
                } else {
                    type = nominal_type(declaration->second.id);
                }
                break;
            }
            auto &aliases = moduleScopes_[location.unit].aliases;
            const auto entry = aliases.find(location.name);
            if (entry == aliases.end()) {
                report_at(unit, current->span, "unsupported type '" + current->text + "'");
                break;
            }
            auto &alias = entry->second;
            if (location.external && !is_public(alias.declaration->modifiers)) {
                report_at(unit, current->span, "type '" + current->text + "' is not public");
                break;
            }
            if (alias.type) {
                type = *alias.type;
                break;
            }
            if (alias.visiting) {
                report_at(unit, current->span,
                          "cyclic type alias involving '" + current->text + "'");
                break;
            }
            alias.visiting = true;
            path.push_back(&alias);
            unit = location.unit;
            const auto &target = alias.declaration->target;
            if (alias.distinctId) {
                auto savedParameters = std::exchange(activeTypeParameters_, {});
                auto *savedMembers = std::exchange(activeMemberTypes_, nullptr);
                const auto savedNominal = std::exchange(activeNominal_, std::nullopt);
                const auto base = type_of(target, unit, depth + 1);
                activeNominal_ = savedNominal;
                activeMemberTypes_ = savedMembers;
                activeTypeParameters_ = std::move(savedParameters);
                if (base != Type::Error && base != Type::Unit && base != Type::Never) {
                    result_.module.nominalTypes[*alias.distinctId].underlying = base;
                    type = nominal_type(*alias.distinctId);
                } else if (base != Type::Error) {
                    report_at(unit, target.span,
                              "distinct types require a storable underlying type");
                }
                break;
            }
            if (target.form != ast::TypeForm::Named || !target.parts.empty()) {
                auto savedParameters = std::exchange(activeTypeParameters_, {});
                auto *savedMembers = std::exchange(activeMemberTypes_, nullptr);
                const auto savedNominal = std::exchange(activeNominal_, std::nullopt);
                type = type_of(target, unit, depth + 1);
                activeNominal_ = savedNominal;
                activeMemberTypes_ = savedMembers;
                activeTypeParameters_ = std::move(savedParameters);
                break;
            }
            current = &target.name;
        }
        for (auto *alias : path) {
            alias->visiting = false;
            alias->type = type;
        }
        return type;
    }

    Type value_type(const ast::TypeSyntax &syntax) {
        const auto type = type_of(syntax, currentUnit_);
        if (type == Type::Unit || type == Type::Never) {
            report(syntax.span, std::string(type_name(type)) + " cannot be stored as a value");
            return Type::Error;
        }
        return type;
    }

    std::string_view describe_type(Type type) const {
        if (const auto id = nominal_id(type)) {
            return result_.module.nominalTypes.at(*id).name;
        }
        if (const auto *structural = result_.module.types.find(type)) {
            return structural->name;
        }
        return type_name(type);
    }

    void require_type(Type actual, Type expected, SourceSpan span, std::string context) {
        if (actual != Type::Error && expected != Type::Error && !assignable(actual, expected)) {
            report(span, std::move(context) + ": expected " + std::string(describe_type(expected)) +
                             ", found " + std::string(describe_type(actual)));
        }
    }

    void analyze_function(const ast::Function &source, Id id) {
        auto &function = result_.module.functions[id];
        if (function.foreignC) {
            return;
        }
        enter_parameters(source.generics, function.genericParameters, false);
        analyze_function_body(source, function);
        activeTypeParameters_.clear();
    }

    void analyze_function_body(const ast::Function &source, Function &function,
                               std::optional<Type> receiver = std::nullopt,
                               bool initializing = false) {
        activeReturnType_ = function.result;
        activeAsync_ = function.asynchronous;
        scopes_.emplace_back();
        if (receiver) {
            const auto self = bind(function, {"this", source.name.span}, *receiver, true);
            if (const auto base = class_base(*receiver)) {
                scopes_.back().emplace("super", Local{self, *receiver, true, base});
            }
        }
        for (Id index = 0; index < source.params.size(); ++index) {
            const auto &parameter = source.params[index];
            const auto expected = function.params[index];
            if (parameter.defaultValue) {
                const auto value = analyze_expr(*parameter.defaultValue, expected);
                const auto &actual = result_.module.expressions[value];
                require_type(actual.type, expected, actual.span, "default argument type");
                function.defaultArguments.push_back(value);
            }
            bind(function, parameter.name, expected, false);
        }
        const auto skip = !source.body.empty() && is_super_init(input(), source.body.front()) &&
                          source.name.text == "init";
        if (skip || initializing) {
            const auto base = receiver ? class_base(*receiver) : std::nullopt;
            const auto self = append({.kind = ExprKind::Load,
                                      .type = receiver.value_or(Type::Error),
                                      .span = source.name.span,
                                      .target = 0});
            if (skip && !base) {
                report(source.body.front().span, "super(...) requires a base class");
            } else if (skip) {
                auto call = explicit_base_initialization(
                    self, *base, input().expressions[*source.body.front().value]);
                if (initializing) {
                    function.body.push_back(std::move(call));
                }
            } else if (base) {
                function.body.push_back(default_base_initialization(self, *base, source.name.span));
            }
            if (initializing) {
                function.body.push_back(initialize_fields(self, *receiver, source.name.span));
            }
        }
        auto body = analyze_block(function, std::span(source.body).subspan(skip ? 1 : 0));
        if (source.hasBody && function.result != Type::Unit && function.result != Type::Error &&
            !body.returns) {
            report(source.name.span, "function may exit without returning a value");
        }
        function.body.insert(function.body.end(), std::make_move_iterator(body.statements.begin()),
                             std::make_move_iterator(body.statements.end()));
        scopes_.pop_back();
    }

    Type self_type(Id id) {
        if (nominalGenericParameters_[id].empty()) {
            return nominal_type(id);
        }
        return structural_type({.kind = StructuralKind::NominalInstance,
                                .arguments = nominalGenericParameters_[id],
                                .declaration = id},
                               nominalContracts_[id].declaration->name.text);
    }

    std::optional<Type> class_base(Type type) {
        const auto id = declaration_id(type);
        if (!id || nominalContracts_[*id].state != InheritanceState::Complete) {
            return std::nullopt;
        }
        const auto &contract = nominalContracts_[*id];
        for (Id edge = 0; edge < contract.bases.size(); ++edge) {
            const auto base = contract.bases[edge];
            if (result_.module.nominalTypes[base].kind == ast::NominalKind::Class) {
                const auto bindings =
                    substitutions(nominalGenericParameters_[*id], instance_arguments(type));
                return substitute(contract.baseTypes[edge], bindings);
            }
        }
        return std::nullopt;
    }

    bool can_access_member(const ast::Modifiers &modifiers, Id owner) const {
        if (has_modifier(modifiers, "private")) {
            return activeNominal_ == owner;
        }
        if (has_modifier(modifiers, "protected")) {
            return activeNominal_ && inherits(*activeNominal_, owner, nominalContracts_);
        }
        return true;
    }

    std::optional<FieldSignature> nominal_field(Type receiver, const ast::Name &name,
                                                bool staticAccess = false) {
        const auto originalReceiver = receiver;
        auto current = declaration_id(receiver);
        if (!current || !nominalContracts_[*current].declaration) {
            return std::nullopt;
        }
        do {
            const auto &contract = nominalContracts_[*current];
            if (const auto found = contract.fields.find(name.text);
                found != contract.fields.end()) {
                auto field = found->second;
                if (!can_access_member(field.source->modifiers, field.owner)) {
                    report(name.span, "field '" + name.text + "' is not accessible");
                    return FieldSignature{nullptr, Type::Error};
                }
                const auto declaredStatic = has_modifier(field.source->modifiers, "static");
                if (declaredStatic != staticAccess) {
                    report(name.span,
                           declaredStatic
                               ? "static field '" + name.text + "' requires a type receiver"
                               : "instance field '" + name.text + "' requires an object receiver");
                    return FieldSignature{nullptr, Type::Error};
                }
                const auto bindings = substitutions(nominalGenericParameters_[*current],
                                                    instance_arguments(receiver));
                field.type = substitute(field.type, bindings);
                if (staticAccess || !field.nativeSlot ||
                    !result_.module.nominalTypes[*declaration_id(originalReceiver)].nativeFields) {
                    field.nativeSlot.reset();
                    require_native_support(name.span, "nominal field access");
                }
                return field;
            }
            receiver = class_base(receiver).value_or(Type::Error);
            current = declaration_id(receiver);
        } while (current);
        report(name.span, "unknown field '" + name.text + "'");
        return FieldSignature{nullptr, Type::Error};
    }

    std::optional<FieldSignature> static_field(const ast::Expr &source) {
        if (source.kind != ast::ExprKind::Member) {
            return std::nullopt;
        }
        const auto receiver = qualified_name(source.operands.front());
        const auto *owner = call_type(receiver, source.span);
        if (!owner) {
            return std::nullopt;
        }
        if (!owner->declaration->generics.empty() && activeNominal_ != owner->id) {
            report(source.span, "static field access requires a concrete class type");
            return FieldSignature{nullptr, Type::Error};
        }
        return nominal_field(self_type(owner->id), source.token, true);
    }

    Id reserve_native_member() {
        const auto id = result_.module.functions.size();
        result_.module.functions.emplace_back();
        return id;
    }

    static bool is_this(const ast::Expr &expr) {
        return expr.kind == ast::ExprKind::Name && expr.token.text == "this";
    }

    static bool references_this(const ast::Module &syntax, ast::ExprId root) {
        std::vector<ast::ExprId> pending{root};
        while (!pending.empty()) {
            const auto expr = pending.back();
            pending.pop_back();
            const auto &node = syntax.expressions[expr];
            if (is_this(node) || (node.kind == ast::ExprKind::Name && node.token.text == "super")) {
                return true;
            }
            pending.insert(pending.end(), node.operands.begin(), node.operands.end());
        }
        return false;
    }

    bool is_super_init(const ast::Module &syntax, const ast::Stmt &stmt) const {
        if (stmt.kind != StmtKind::Expression || !stmt.value) {
            return false;
        }
        const auto &expr = syntax.expressions[*stmt.value];
        return expr.kind == ast::ExprKind::Call && expr.token.text == "super";
    }

    bool initializes_fields(const NominalContract &contract, Id unit) const {
        std::unordered_set<std::string_view> uninitialized;
        for (const auto &field : contract.declaration->fields) {
            if (!field.initializer) {
                uninitialized.insert(field.name.text);
            }
        }
        if (uninitialized.empty()) {
            return true;
        }
        if (contract.constructors.empty()) {
            return false;
        }
        const auto &syntax = units_[unit].syntax.get();
        return std::ranges::all_of(contract.constructors, [&](const MethodSignature &constructor) {
            auto remaining = uninitialized;
            const auto &body = constructor.source->body;
            for (Id index = 0; index < body.size(); ++index) {
                const auto &stmt = body[index];
                if (index == 0 && is_super_init(syntax, stmt)) {
                    continue;
                }
                if (stmt.kind != StmtKind::Assign || !stmt.target || !stmt.value ||
                    (stmt.assignmentOperator && stmt.assignmentOperator->text != "=")) {
                    return false;
                }
                const auto &target = syntax.expressions[*stmt.target];
                if (target.kind != ast::ExprKind::Member ||
                    !is_this(syntax.expressions[target.operands.front()]) ||
                    remaining.erase(target.token.text) == 0 ||
                    references_this(syntax, *stmt.value)) {
                    return false;
                }
                if (remaining.empty()) {
                    return true;
                }
            }
            return false;
        });
    }

    bool native_field_layout(Type type, std::span<const Type> parameters,
                             std::unordered_set<Type> &active) {
        const auto &module = result_.module;
        if (std::ranges::find(parameters, type) != parameters.end() ||
            hir::is_native_class_field(type, module.types, module.nominalTypes)) {
            return true;
        }
        if (active.size() >= 64 || !active.insert(type).second) {
            return false;
        }
        const auto supported = [&](Type payload) {
            return native_field_layout(payload, parameters, active);
        };
        bool valid = false;
        if (const auto option = hir::option_payload(type, module.types)) {
            valid = supported(*option);
        } else if (const auto result = hir::result_value(type, module.types)) {
            valid = supported(*result) && supported(hir::result_error(type, module.types).value());
        } else if (const auto id = declaration_id(type);
                   id && module.nominalTypes[*id].kind == ast::NominalKind::Enum) {
            const auto cases = match_cases(type);
            valid = !cases.empty() && std::ranges::all_of(cases, [&](const auto &item) {
                return std::ranges::all_of(item.payload, supported);
            });
        }
        active.erase(type);
        return valid;
    }

    bool collect_native_fields(Id id, std::vector<bool> &seen) {
        auto &nominal = result_.module.nominalTypes[id];
        if (seen[id]) {
            return nominal.nativeFields.has_value();
        }
        seen[id] = true;
        auto &contract = nominalContracts_[id];
        if (contract.state != InheritanceState::Complete ||
            nominal.kind != ast::NominalKind::Class) {
            return false;
        }
        std::vector<NativeClassField> fields;
        if (const auto base = class_base(self_type(id))) {
            const auto parent = *declaration_id(*base);
            if (!collect_native_fields(parent, seen)) {
                return false;
            }
            fields = *result_.module.nominalTypes[parent].nativeFields;
            const auto bindings =
                substitutions(nominalGenericParameters_[parent], instance_arguments(*base));
            for (auto &field : fields) {
                field.type = substitute(field.type, bindings);
                // A base initializer writes its own segment after allocation.
                field.hasInitializer = false;
            }
        }
        if (!initializes_fields(contract, nominal.source)) {
            return false;
        }
        for (const auto &field : contract.declaration->fields) {
            if (has_modifier(field.modifiers, "static") || !field.type) {
                return false;
            }
            auto &signature = contract.fields.at(field.name.text);
            signature.nativeSlot = fields.size();
            fields.push_back({signature.type, field.initializer.has_value()});
        }
        nominal.nativeFields = std::move(fields);
        return true;
    }

    void prepare_native_classes() {
        auto &nominals = result_.module.nominalTypes;
        std::vector<bool> seen(nominals.size());
        for (Id id = 0; id < nominalContracts_.size(); ++id) {
            nominals[id].referenceBases = nominalContracts_[id].baseTypes;
            (void)collect_native_fields(id, seen);
        }
        // Removing an unsupported layout can invalidate fields in other classes.
        bool changed = false;
        do {
            changed = false;
            for (Id id = 0; id < nominalContracts_.size(); ++id) {
                auto &nominal = nominals[id];
                if (!nominal.nativeFields) {
                    continue;
                }
                const auto base = class_base(self_type(id));
                if ((base && !nominals[*declaration_id(*base)].nativeFields) ||
                    !std::ranges::all_of(*nominal.nativeFields, [&](const NativeClassField &field) {
                        std::unordered_set<Type> active;
                        return native_field_layout(field.type, nominal.genericParameters, active);
                    })) {
                    nominal.nativeFields.reset();
                    changed = true;
                }
            }
        } while (changed);
        for (Id id = 0; id < nominalContracts_.size(); ++id) {
            const bool native = nominals[id].nativeFields.has_value();
            if (!native && nominals[id].kind != ast::NominalKind::Interface) {
                continue;
            }
            auto &contract = nominalContracts_[id];
            if (native) {
                fieldInitializers_.emplace(id, reserve_native_member());
            }
            if (native && contract.constructors.empty()) {
                defaultConstructors_.emplace(id, reserve_native_member());
            }
            const auto reserve = [&](const MethodSignature &method, bool constructor) {
                if ((!method.source->hasBody &&
                     (!method.requiredParameters || method.staticMethod)) ||
                    (constructor && method.asynchronous) ||
                    (constructor && !method.generics.empty())) {
                    return;
                }
                nativeMethods_.emplace(method.source, reserve_native_member());
                if (constructor) {
                    nativeConstructors_.emplace(method.source, reserve_native_member());
                }
            };
            for (const auto &method : contract.methods) {
                reserve(method, false);
            }
            for (const auto &constructor : contract.constructors) {
                reserve(constructor, true);
            }
        }
    }

    std::vector<Id> analyze_field_initializers(Id id, NominalContract &contract) {
        Function fieldContext;
        std::vector<Id> values;
        const auto native = result_.module.nominalTypes[id].nativeFields.has_value();
        scopes_.emplace_back();
        for (const auto &field : contract.declaration->fields) {
            auto &signature = contract.fields.at(field.name.text);
            if (signature.source != &field || !field.initializer) {
                continue;
            }
            scopes_.back().clear();
            if (!has_modifier(field.modifiers, "static")) {
                bind(fieldContext, {"this", field.name.span}, self_type(id), true);
            }
            const auto index = analyze_expr(*field.initializer, signature.type);
            const auto actual = result_.module.expressions[index].type;
            if (field.type) {
                require_type(actual, signature.type, field.span, "field initializer type");
            } else if (actual == Type::Unit || actual == Type::Never) {
                report(field.span, std::string(type_name(actual)) + " cannot be stored as a value");
            } else if (actual == Type::Error) {
                report(field.span, "cannot infer type of field '" + field.name.text + "'");
            } else {
                signature.type = actual;
            }
            if (native && actual == Type::Never) {
                require_native_support(field.span, "a non-returning field initializer");
            }
            if (native && references_this(input(), *field.initializer)) {
                require_native_support(field.span, "a field initializer that references this");
            }
            values.push_back(index);
        }
        scopes_.pop_back();
        return values;
    }

    void emit_constructor(Id wrapper, Id nominal, std::span<const Type> params, SourceSpan span,
                          std::optional<Id> body = std::nullopt) {
        const auto type = self_type(nominal);
        auto &function = result_.module.functions.at(wrapper);
        function = {.name = result_.module.nominalTypes[nominal].name + ".init",
                    .result = type,
                    .span = span,
                    .params = {params.begin(), params.end()},
                    .locals = {params.begin(), params.end()},
                    .source = currentUnit_,
                    .genericParameters = nominalGenericParameters_[nominal]};
        const auto object = function.locals.size();
        function.locals.push_back(type);
        const auto allocation = append(
            {.kind = ExprKind::ConstructClass, .type = type, .span = span, .target = nominal});
        function.body.push_back(
            {.kind = StmtKind::Bind, .span = span, .value = allocation, .local = object});
        const auto load =
            append({.kind = ExprKind::Load, .type = type, .span = span, .target = object});
        if (!body) {
            function.body.push_back(initialize_fields(load, type, span));
        }
        if (body) {
            std::vector<Id> arguments{load};
            for (Id index = 0; index < params.size(); ++index) {
                arguments.push_back(append({.kind = ExprKind::Load,
                                            .type = params[index],
                                            .span = span,
                                            .target = index}));
            }
            const auto call = append({.kind = ExprKind::Call,
                                      .type = Type::Unit,
                                      .span = span,
                                      .operands = std::move(arguments),
                                      .target = *body,
                                      .typeArguments = nominalGenericParameters_[nominal]});
            function.body.push_back({.kind = StmtKind::Expression, .span = span, .value = call});
        }
        function.body.push_back({.kind = StmtKind::Return, .span = span, .value = load});
    }

    Stmt call_initializer(Id receiver, Type owner, SourceSpan span, Id target,
                          std::vector<Id> arguments = {}) {
        const bool initializesBase = result_.module.expressions[receiver].type != owner;
        arguments.insert(arguments.begin(), coerce_reference(receiver, owner));
        const auto types = instance_arguments(owner);
        const auto call = append({.kind = ExprKind::Call,
                                  .type = Type::Unit,
                                  .span = span,
                                  .operands = std::move(arguments),
                                  .text = initializesBase ? "initialize-base" : "",
                                  .target = target,
                                  .typeArguments = {types.begin(), types.end()}});
        return {.kind = StmtKind::Expression, .span = span, .value = call};
    }

    Stmt initialize_fields(Id receiver, Type owner, SourceSpan span) {
        return call_initializer(receiver, owner, span,
                                fieldInitializers_.at(*declaration_id(owner)));
    }

    Stmt default_base_initialization(Id receiver, Type base, SourceSpan span) {
        const auto &constructors = nominalContracts_[*declaration_id(base)].constructors;
        if (constructors.empty()) {
            return initialize_fields(receiver, base, span);
        }
        for (const auto &constructor : constructors) {
            if (constructor.params.empty() &&
                can_access_member(constructor.source->modifiers, constructor.owner)) {
                if (const auto found = nativeMethods_.find(constructor.source);
                    found != nativeMethods_.end()) {
                    return call_initializer(receiver, base, span, found->second);
                }
            }
        }
        require_native_support(
            span,
            "implicit base initialization without an accessible zero-argument base constructor");
        return {.kind = StmtKind::Block, .span = span};
    }

    Stmt explicit_base_initialization(Id receiver, Type base, const ast::Expr &source) {
        if (std::ranges::any_of(source.operands,
                                [&](auto value) { return references_this(input(), value); })) {
            report(source.span, "super(...) arguments cannot use this or super");
        }
        const auto owner = *declaration_id(base);
        const auto &constructors = nominalContracts_[owner].constructors;
        if (constructors.empty() && source.operands.empty()) {
            if (fieldInitializers_.contains(owner)) {
                return initialize_fields(receiver, base, source.span);
            }
            require_native_support(source.span, "base class construction");
            return {.kind = StmtKind::Block, .span = source.span};
        }
        const auto bindings =
            substitutions(nominalGenericParameters_[owner], instance_arguments(base));
        std::vector<Function> signatures;
        std::vector<const ast::Function *> declarations;
        std::vector<Id> ids;
        for (auto constructor : constructors) {
            if (!can_access_member(constructor.source->modifiers, constructor.owner)) {
                continue;
            }
            constructor = specialize_method(std::move(constructor), bindings);
            ids.push_back(signatures.size());
            declarations.push_back(constructor.source);
            signatures.push_back({.name = "super",
                                  .result = Type::Unit,
                                  .params = std::move(constructor.params),
                                  .requiredParameters = constructor.requiredParameters});
        }
        std::vector<Id> arguments;
        const auto selected =
            bind_call_arguments(source, source.operands, ids, arguments, Type::Unit,
                                [&](Id id) -> const Function & { return signatures[id]; });
        if (selected) {
            if (const auto native = nativeMethods_.find(declarations[selected->id]);
                native != nativeMethods_.end()) {
                return call_initializer(receiver, base, source.span, native->second,
                                        std::move(arguments));
            }
            require_native_support(source.span, "base class construction");
        }
        return {.kind = StmtKind::Block, .span = source.span};
    }

    void emit_field_initializer(Id target, Id nominal, std::vector<Id> initializers,
                                SourceSpan span) {
        const auto type = self_type(nominal);
        Function function{.name = result_.module.nominalTypes[nominal].name + ".fields",
                          .result = Type::Unit,
                          .span = span,
                          .params = {type},
                          .locals = {type},
                          .source = currentUnit_,
                          .genericParameters = nominalGenericParameters_[nominal]};
        const auto object =
            append({.kind = ExprKind::Load, .type = type, .span = span, .target = 0});
        if (nominalContracts_[nominal].constructors.empty()) {
            if (const auto base = class_base(type)) {
                function.body.push_back(default_base_initialization(object, *base, span));
            }
        }
        const auto initialization = append({.kind = ExprKind::InitializeClass,
                                            .type = Type::Unit,
                                            .span = span,
                                            .operands = {object},
                                            .target = nominal});
        auto &store = result_.module.expressions[initialization];
        store.operands.insert(store.operands.end(), initializers.begin(), initializers.end());
        function.body.push_back(
            {.kind = StmtKind::Expression, .span = span, .value = initialization});
        result_.module.functions[target] = std::move(function);
    }

    void analyze_nominal_bodies() {
        for (Id id = 0; id < nominalContracts_.size(); ++id) {
            auto &contract = nominalContracts_[id];
            if (contract.state != InheritanceState::Complete) {
                continue;
            }
            const auto expressions = result_.module.expressions.size();
            const auto lambdas = lambdaFunctions_.size();
            const auto nativeDiagnostics = result_.nativeDiagnostics.size();
            currentUnit_ = result_.module.nominalTypes[id].source;
            enter_parameters(contract.declaration->generics, nominalGenericParameters_[id], false);
            activeNominal_ = id;
            activeMemberTypes_ = &contract;
            activeReturnType_ = Type::Error;
            activeAsync_ = false;
            const auto initializers = analyze_field_initializers(id, contract);
            const auto receiver = self_type(id);
            const auto native = result_.module.nominalTypes[id].nativeFields.has_value();
            if (!native) {
                result_.module.expressions.resize(expressions);
                lambdaFunctions_.resize(lambdas);
                result_.nativeDiagnostics.resize(nativeDiagnostics);
            } else {
                emit_field_initializer(fieldInitializers_.at(id), id, initializers,
                                       contract.declaration->span);
            }
            if (const auto constructor = defaultConstructors_.find(id);
                constructor != defaultConstructors_.end()) {
                emit_constructor(constructor->second, id, {}, contract.declaration->span);
            }
            const auto analyze = [&](const MethodSignature &method) {
                const auto expressionCount = result_.module.expressions.size();
                const auto lambdaCount = lambdaFunctions_.size();
                const auto diagnosticCount = result_.nativeDiagnostics.size();
                auto saved = activeTypeParameters_;
                enter_parameters(method.source->generics, method.generics, false, true);
                Function function{.name = contract.declaration->name.text + "." +
                                          method.source->name.text,
                                  .result = method.result,
                                  .span = method.source->span,
                                  .params = method.params,
                                  .source = currentUnit_,
                                  .asynchronous = method.asynchronous,
                                  .genericParameters = method.generics,
                                  .requiredParameters = method.requiredParameters,
                                  .defaultArgumentsOnly = !method.source->hasBody};
                const auto emitted = nativeMethods_.find(method.source);
                const auto object = method.staticMethod ? std::nullopt : std::optional(receiver);
                const auto wrapper = nativeConstructors_.find(method.source);
                analyze_function_body(*method.source, function, object,
                                      wrapper != nativeConstructors_.end());
                if (emitted != nativeMethods_.end()) {
                    if (const auto slot = interfaceSlots_.find(method.source);
                        slot != interfaceSlots_.end()) {
                        function.interfaceSlot = slot->second;
                    }
                    const auto &outer = nominalGenericParameters_[id];
                    function.genericParameters.insert(function.genericParameters.begin(),
                                                      outer.begin(), outer.end());
                    if (object) {
                        function.params.insert(function.params.begin(), receiver);
                        if (function.requiredParameters) {
                            ++*function.requiredParameters;
                        }
                    }
                    result_.module.functions[emitted->second] = std::move(function);
                    if (wrapper != nativeConstructors_.end()) {
                        emit_constructor(wrapper->second, id, method.params, method.source->span,
                                         emitted->second);
                    }
                } else {
                    result_.module.expressions.resize(expressionCount);
                    lambdaFunctions_.resize(lambdaCount);
                    result_.nativeDiagnostics.resize(diagnosticCount);
                }
                activeTypeParameters_ = std::move(saved);
            };
            std::ranges::for_each(contract.methods, analyze);
            std::ranges::for_each(contract.constructors, analyze);
            activeMemberTypes_ = nullptr;
            activeNominal_.reset();
            activeTypeParameters_.clear();
        }
    }

    Stmt analyze_member_assignment(const ast::Stmt &source) {
        const auto &member = input().expressions[*source.target];
        auto field = static_field(member);
        std::vector<Id> operands;
        if (!field) {
            const auto receiver = analyze_expr(member.operands.front());
            const auto type = result_.module.expressions[receiver].type;
            operands.push_back(receiver);
            field = nominal_field(type, member.token);
            if (!field && type != Type::Error) {
                report(member.span, "assignment target must be a class field");
            }
        }
        if (field && field->source && field->source->constant) {
            report(member.span, "cannot assign to const field '" + member.token.text + "'");
        }
        const auto target = append({.kind = ExprKind::Field,
                                    .type = field ? field->type : Type::Error,
                                    .span = member.span,
                                    .operands = std::move(operands),
                                    .text = member.token.text,
                                    .target = field ? field->nativeSlot.value_or(0) : 0});
        if (field && field->nativeSlot &&
            (!source.assignmentOperator || source.assignmentOperator->text == "=")) {
            const auto receiver = result_.module.expressions[target].operands.front();
            const auto value = analyze_expr(*source.value, field->type);
            const auto &assigned = result_.module.expressions[value];
            require_type(assigned.type, field->type, assigned.span, "member assignment type");
            if (assigned.type == Type::Never) {
                require_native_support(assigned.span, "a non-returning field assignment");
            }
            const auto store = append({.kind = ExprKind::AssignField,
                                       .type = Type::Unit,
                                       .span = source.span,
                                       .operands = {receiver, value},
                                       .target = *field->nativeSlot});
            return {.kind = StmtKind::Expression, .span = source.span, .value = store};
        }
        return analyze_target_assignment(source, target, "member assignment");
    }

    Id bind(Function &function, const ast::Name &name, Type type, bool constant) {
        const auto id = function.locals.size();
        function.locals.push_back(type);
        if (!scopes_.back().try_emplace(name.text, Local{id, type, constant}).second) {
            report(name.span, "duplicate local '" + name.text + "'");
        }
        return id;
    }

    struct LambdaFrame {
        Id scope;
        Function &function;
        std::unordered_map<std::string, Local> captures;
        std::vector<Id> values;
    };

    std::optional<Local> lookup_local(const ast::Name &name) {
        for (Id scope = scopes_.size(); scope-- > 0;) {
            const auto entry = scopes_[scope].find(name.text);
            if (entry == scopes_[scope].end()) {
                continue;
            }
            auto local = entry->second;
            for (auto &frame : lambdaFrames_) {
                if (frame.scope <= scope) {
                    continue;
                }
                if (const auto capture = frame.captures.find(name.text);
                    capture != frame.captures.end()) {
                    local = capture->second;
                    continue;
                }
                frame.values.push_back(append({.kind = ExprKind::Load,
                                               .type = local.type,
                                               .span = name.span,
                                               .target = local.id}));
                local = {frame.function.locals.size(), local.type, true, local.referenceView};
                frame.function.params.push_back(local.type);
                frame.function.locals.push_back(local.type);
                frame.captures.emplace(name.text, local);
            }
            return local;
        }
        return std::nullopt;
    }

    std::optional<Local> find_local(const ast::Name &name) {
        if (const auto local = lookup_local(name)) {
            return local;
        }
        report(name.span, "unknown name '" + name.text + "'");
        return std::nullopt;
    }

    Body nested_block(Function &function, const std::vector<ast::Stmt> &statements) {
        scopes_.emplace_back();
        auto body = analyze_block(function, statements);
        scopes_.pop_back();
        return body;
    }

    Body analyze_block(Function &function, std::span<const ast::Stmt> statements) {
        Body body;
        for (const auto &source : statements) {
            if (source.kind == StmtKind::Defer) {
                auto previous = std::exchange(deferBoundary_, loopBreaks_.size());
                Stmt action{.kind = StmtKind::Defer, .span = source.span};
                if (source.value) {
                    action.value = analyze_expr(*source.value);
                } else {
                    action.body = nested_block(function, source.body).statements;
                }
                deferBoundary_ = previous;
                body.statements.push_back(std::move(action));
                continue;
            }
            if (deferBoundary_) {
                if (source.kind == StmtKind::Return) {
                    report(source.span, "cannot return from a defer action");
                    continue;
                }
                if (loopBreaks_.size() <= *deferBoundary_ &&
                    (source.kind == StmtKind::Break || source.kind == StmtKind::Continue)) {
                    report(source.span, "cannot leave a loop outside a defer action");
                    continue;
                }
            }
            if (const auto unsupported = unsupported_statement(source.kind); !unsupported.empty()) {
                report(source.span,
                       std::string(unsupported) + " is not supported by the native checker");
                continue;
            }
            if (source.kind == StmtKind::Assign && source.target &&
                input().expressions[*source.target].kind == ast::ExprKind::Index) {
                const auto target = analyze_expr(*source.target);
                body.statements.push_back(analyze_index_assignment(function, source, target));
                continue;
            }
            if (source.kind == StmtKind::Assign && source.target &&
                input().expressions[*source.target].kind == ast::ExprKind::Member) {
                body.statements.push_back(analyze_member_assignment(source));
                continue;
            }
            Stmt statement{.kind = source.kind, .span = source.span};
            auto type = Type::Unit;
            auto expected = Type::Error;
            std::optional<Local> assigned;
            if (source.type) {
                expected = value_type(*source.type);
            } else if (source.kind == StmtKind::Return) {
                expected = function.result;
            } else if (source.kind == StmtKind::Assign && !source.target) {
                assigned = find_local(source.name);
                if (assigned) {
                    expected = assigned->type;
                }
            }
            if (source.value && source.kind != StmtKind::For) {
                statement.value =
                    assigned && source.assignmentOperator && source.assignmentOperator->text != "="
                        ? analyze_compound_assignment(source, *assigned)
                        : analyze_expr(*source.value, expected);
                type = result_.module.expressions[*statement.value].type;
            }
            switch (source.kind) {
            case StmtKind::Bind: {
                auto declared = source.type ? expected : type;
                if (declared == Type::Unit || declared == Type::Never) {
                    report(source.span,
                           std::string(type_name(declared)) + " cannot be stored as a value");
                    declared = Type::Error;
                }
                require_type(type, declared, source.span, "initializer type");
                statement.local = bind(function, source.name, declared, source.constant);
                break;
            }
            case StmtKind::Assign:
                if (source.target) {
                    const auto &target = input().expressions[*source.target];
                    report(target.span,
                           target.kind == ast::ExprKind::Unary
                               ? "raw pointer assignment is not supported by the native checker"
                               : "member assignment is not supported");
                } else if (assigned) {
                    statement.local = assigned->id;
                    if (assigned->constant) {
                        report(source.name.span,
                               "cannot assign to const '" + source.name.text + "'");
                    }
                    require_type(type, assigned->type, source.span, "assignment type");
                }
                break;
            case StmtKind::Return:
                if (type != Type::Never) {
                    require_type(type, function.result, source.span, "return type");
                }
                body.returns = true;
                break;
            case StmtKind::If: {
                require_type(type, Type::Bool, source.span, "condition type");
                auto branch = nested_block(function, source.body);
                auto alternative = nested_block(function, source.alternative);
                if (branch.returns && alternative.returns) {
                    body.returns = true;
                }
                statement.body = std::move(branch.statements);
                statement.alternative = std::move(alternative.statements);
                break;
            }
            case StmtKind::While:
                require_type(type, Type::Bool, source.span, "condition type");
                [[fallthrough]];
            case StmtKind::Loop:
                loopBreaks_.push_back(false);
                statement.body = nested_block(function, source.body).statements;
                statement.loopHasNoExit = source.kind == StmtKind::Loop && !loopBreaks_.back();
                loopBreaks_.pop_back();
                body.returns = body.returns || statement.loopHasNoExit;
                break;
            case StmtKind::For: {
                const auto &iterable = input().expressions[*source.value];
                if (is_range(iterable)) {
                    statement = lower_range(function, source, iterable);
                } else {
                    const auto id = analyze_expr(*source.value);
                    const auto array = result_.module.expressions[id].type;
                    if (const auto element = type_argument(array, StructuralKind::Array)) {
                        statement = lower_for(function, source, id, array, *element);
                    } else if (array != Type::Error) {
                        report(iterable.span,
                               "for iterable type must be an Array or integer range");
                    }
                }
                break;
            }
            case StmtKind::Match: {
                auto lowered = analyze_match(function, source, *statement.value, type);
                statement.kind = StmtKind::Block;
                statement.value.reset();
                statement.body = std::move(lowered.statements);
                body.returns = body.returns || lowered.returns;
                break;
            }
            case StmtKind::Break:
            case StmtKind::Continue:
                if (loopBreaks_.empty()) {
                    report(source.span, source.kind == StmtKind::Break
                                            ? "break is only valid inside a loop"
                                            : "continue is only valid inside a loop");
                } else if (source.kind == StmtKind::Break) {
                    loopBreaks_.back() = true;
                }
                break;
            case StmtKind::Unsafe:
            case StmtKind::Block: {
                const auto parentUnsafe =
                    std::exchange(activeUnsafe_, activeUnsafe_ || source.kind == StmtKind::Unsafe);
                auto nested = nested_block(function, source.body);
                activeUnsafe_ = parentUnsafe;
                body.returns = body.returns || nested.returns;
                statement.kind = StmtKind::Block;
                statement.body = std::move(nested.statements);
                break;
            }
            case StmtKind::Expression:
                body.returns = body.returns || type == Type::Never;
                break;
            case StmtKind::Try:
            case StmtKind::Throw:
            case StmtKind::Defer:
                break;
            }
            body.statements.push_back(std::move(statement));
        }
        return body;
    }

    Id analyze_compound_assignment(const ast::Stmt &source, Local target) {
        const auto left = append({.kind = ExprKind::Load,
                                  .type = target.type,
                                  .span = source.name.span,
                                  .target = target.id});
        return analyze_compound_assignment(source, left, target.type);
    }

    Id analyze_compound_assignment(const ast::Stmt &source, Id left, Type type) {
        auto op = *source.assignmentOperator;
        op.text.pop_back();
        if (op.text == "??") {
            return append_with_context(analyze_coalesce(left, *source.value, source.span), type);
        }
        const auto right = analyze_expr(*source.value, type);
        Expr expression{.kind = ExprKind::Binary,
                        .type = Type::Error,
                        .span = source.span,
                        .operands = {left, right}};
        analyze_operator(op, false, expression);
        return append(std::move(expression));
    }

    Stmt analyze_target_assignment(const ast::Stmt &source, Id target, std::string context) {
        const auto expected = result_.module.expressions[target].type;
        const auto value = source.assignmentOperator && source.assignmentOperator->text != "="
                               ? analyze_compound_assignment(source, target, expected)
                               : analyze_expr(*source.value, expected);
        const auto &assigned = result_.module.expressions[value];
        require_type(assigned.type, expected, assigned.span, context + " type");
        require_native_support(input().expressions[*source.target].span, std::move(context));
        return {.kind = StmtKind::Assign,
                .span = source.span,
                .value = value,
                .assignmentTarget = target};
    }

    Stmt analyze_index_assignment(Function &function, const ast::Stmt &source, Id target) {
        auto location = result_.module.expressions[target];
        const auto expected = location.type;
        const bool compound = source.assignmentOperator && source.assignmentOperator->text != "=";
        Stmt block{.kind = StmtKind::Block, .span = source.span};
        if (compound) {
            // Save the receiver and index before reading the old value or evaluating the RHS.
            for (auto &operand : location.operands) {
                const auto slot = function.locals.size();
                const auto &original = result_.module.expressions[operand];
                const auto type = original.type;
                const auto span = original.span;
                function.locals.push_back(type);
                block.body.push_back(
                    {.kind = StmtKind::Bind, .span = span, .value = operand, .local = slot});
                operand =
                    append({.kind = ExprKind::Load, .type = type, .span = span, .target = slot});
            }
        }
        const auto value = compound
                               ? analyze_compound_assignment(source, append(location), expected)
                               : analyze_expr(*source.value, expected);
        const auto &assigned = result_.module.expressions[value];
        require_type(assigned.type, expected, assigned.span, "indexed assignment type");
        if (assigned.type == Type::Never) {
            require_native_support(assigned.span, "a non-returning indexed assignment");
        }
        location.kind = ExprKind::AssignIndex;
        location.type = Type::Unit;
        location.span = source.span;
        location.operands.push_back(value);
        const auto store = append(std::move(location));
        block.body.push_back({.kind = StmtKind::Expression, .span = source.span, .value = store});
        return block;
    }

    static std::string_view unsupported_statement(StmtKind kind) {
        switch (kind) {
        case StmtKind::Try:
            return "try";
        case StmtKind::Throw:
            return "throw";
        default:
            return {};
        }
    }

    std::vector<EnumCase> match_cases(Type type) {
        if (type_argument(type, StructuralKind::Option)) {
            return {{"None", 0}, {"Some", 1, {*type_argument(type, StructuralKind::Option)}}};
        }
        if (type_argument(type, StructuralKind::Result)) {
            return {{"Err", 0, {*type_argument(type, StructuralKind::Result, 1)}},
                    {"Ok", 1, {*type_argument(type, StructuralKind::Result)}}};
        }
        switch (type) {
        case Type::Bool:
            return {{"false", 0}, {"true", 1}};
        default:
            if (const auto id = declaration_id(type);
                id && !result_.module.nominalTypes[*id].underlying &&
                result_.module.nominalTypes[*id].kind == ast::NominalKind::Enum) {
                auto cases = result_.module.nominalTypes[*id].cases;
                const auto bindings =
                    substitutions(nominalGenericParameters_[*id], instance_arguments(type));
                for (auto &item : cases) {
                    for (auto &payload : item.payload) {
                        payload = substitute(payload, bindings);
                    }
                }
                return cases;
            }
            return {};
        }
    }

    struct CheckedPattern {
        std::optional<std::int64_t> tag;
        std::optional<Id> literal;
        std::vector<CheckedPattern> payload;
    };

    bool same_pattern_head(const CheckedPattern &left, const CheckedPattern &right) const {
        if (left.tag || right.tag) {
            return left.tag == right.tag;
        }
        if (!left.literal || !right.literal) {
            return false;
        }
        const auto &a = result_.module.expressions[*left.literal];
        const auto &b = result_.module.expressions[*right.literal];
        return a.kind == b.kind && a.integer == b.integer && a.floating == b.floating &&
               a.text == b.text;
    }

    static bool wildcard_pattern(const CheckedPattern *pattern) {
        return !pattern || (!pattern->tag && !pattern->literal);
    }

    using PatternRow = std::vector<const CheckedPattern *>;
    using PatternMatrix = std::vector<PatternRow>;

    static PatternRow specialize_row(const PatternRow &row, Id arity) {
        PatternRow result;
        if (wildcard_pattern(row.front())) {
            result.resize(arity, nullptr);
        } else {
            for (const auto &argument : row.front()->payload) {
                result.push_back(&argument);
            }
        }
        result.insert(result.end(), row.begin() + 1, row.end());
        return result;
    }

    // A candidate is useful if some value matches it without matching an earlier row.
    // Constructor specialization replaces a subject with its payload columns.
    bool pattern_useful(const PatternMatrix &previous, const PatternRow &candidate,
                        std::span<const Type> types) {
        if (previous.empty()) {
            return true;
        }
        if (candidate.empty()) {
            return false;
        }
        const auto cases = match_cases(types.front());
        const auto *head = candidate.front();
        const auto has_head = [&](const CheckedPattern &pattern) {
            return std::ranges::any_of(previous, [&](const PatternRow &row) {
                return !wildcard_pattern(row.front()) && same_pattern_head(*row.front(), pattern);
            });
        };
        const auto with_head = [&](const CheckedPattern &pattern, std::span<const Type> payload) {
            PatternMatrix specialized;
            for (const auto &row : previous) {
                if (wildcard_pattern(row.front()) || same_pattern_head(*row.front(), pattern)) {
                    specialized.push_back(specialize_row(row, payload.size()));
                }
            }
            std::vector<Type> remaining(payload.begin(), payload.end());
            remaining.insert(remaining.end(), types.begin() + 1, types.end());
            return pattern_useful(specialized, specialize_row(candidate, payload.size()),
                                  remaining);
        };
        if (!wildcard_pattern(head)) {
            if (head->tag) {
                const auto item = std::ranges::find(cases, *head->tag, &EnumCase::tag);
                return with_head(*head, item->payload);
            }
            return with_head(*head, {});
        }
        if (!cases.empty() && std::ranges::all_of(cases, [&](const EnumCase &item) {
                return has_head({.tag = item.tag});
            })) {
            return std::ranges::any_of(cases, [&](const EnumCase &item) {
                return with_head({.tag = item.tag}, item.payload);
            });
        }
        // An unmentioned constructor (or literal of an open type) can match only defaults.
        PatternMatrix defaults;
        for (const auto &row : previous) {
            if (wildcard_pattern(row.front())) {
                defaults.emplace_back(row.begin() + 1, row.end());
            }
        }
        return pattern_useful(defaults, PatternRow(candidate.begin() + 1, candidate.end()),
                              types.subspan(1));
    }

    void match_test(hir::MatchArm &arm, Id test) {
        if (arm.condition) {
            const auto span = result_.module.expressions[test].span;
            test = append({.kind = ExprKind::Binary,
                           .type = Type::Bool,
                           .span = span,
                           .operands = {*arm.condition, test},
                           .text = "&&"});
        }
        arm.condition = test;
    }

    Id match_equal(Id left, Id right, SourceSpan span) {
        return append({.kind = ExprKind::Binary,
                       .type = Type::Bool,
                       .span = span,
                       .operands = {left, right},
                       .text = "=="});
    }

    const EnumCase *match_constructor(const ast::Expr &pattern, Type type,
                                      std::span<const EnumCase> cases,
                                      std::span<const ast::ExprId> &arguments) {
        using Kind = ast::ExprKind;
        auto item = cases.end();
        arguments = pattern.operands;
        if (pattern.kind == Kind::Name || pattern.kind == Kind::Call ||
            pattern.kind == Kind::Boolean || pattern.kind == Kind::Null) {
            item = std::ranges::find(cases, pattern.token.text, &EnumCase::name);
        } else if (pattern.kind == Kind::Member || pattern.kind == Kind::Invoke) {
            const bool invoked = pattern.kind == Kind::Invoke;
            const auto &member = invoked ? input().expressions[arguments.front()] : pattern;
            arguments = invoked ? arguments.subspan(1) : std::span<const ast::ExprId>{};
            const auto &qualifier = input().expressions[member.operands.front()];
            const bool builtin =
                qualifier.kind == Kind::Name &&
                ((qualifier.token.text == "Option" &&
                  type_argument(type, StructuralKind::Option)) ||
                 (qualifier.token.text == "Result" && type_argument(type, StructuralKind::Result)));
            if (builtin) {
                item = std::ranges::find(cases, member.token.text, &EnumCase::name);
            } else if (declaration_id(type)) {
                const auto selected = enum_case(member, true);
                if (selected && declaration_id(selected->type) == declaration_id(type)) {
                    item = std::ranges::find(cases, selected->integer, &EnumCase::tag);
                }
            }
        }
        return item == cases.end() ? nullptr : &*item;
    }

    std::optional<CheckedPattern> analyze_pattern(Function &function, ast::ExprId id, Id value,
                                                  Type type, hir::MatchArm &arm, bool nested) {
        using Kind = ast::ExprKind;
        const auto &pattern = input().expressions[id];
        const auto cases = match_cases(type);
        const auto span = pattern.span;
        const auto kind = pattern.kind;
        if (kind == Kind::Name && pattern.token.text == "_") {
            return CheckedPattern{};
        }
        std::span<const ast::ExprId> arguments;
        const auto *item = match_constructor(pattern, type, cases, arguments);
        if (item) {
            const auto option = type_argument(type, StructuralKind::Option);
            const auto result = type_argument(type, StructuralKind::Result);
            const bool variant = option || result;
            const bool bareConstructor = kind == Kind::Call || kind == Kind::Invoke;
            if (arguments.size() != item->payload.size() ||
                (type == Type::Bool && kind != Kind::Boolean) ||
                (option && item->tag == 0 && bareConstructor)) {
                if (variant) {
                    report(
                        span,
                        "expected an Option or Result case with a payload pattern where required");
                } else {
                    report(span, "enum pattern expects " + std::to_string(item->payload.size()) +
                                     " payload bindings");
                }
                return std::nullopt;
            }
            const bool payloadEnum = !variant && type != Type::Bool &&
                                     (!instance_arguments(type).empty() ||
                                      std::ranges::any_of(cases, [](const EnumCase &other) {
                                          return !other.payload.empty();
                                      }));
            auto tag = value;
            if (variant || payloadEnum) {
                tag = append({.kind = variant ? ExprKind::VariantTag : ExprKind::EnumTag,
                              .type = variant ? Type::Bool : Type::Int,
                              .span = span,
                              .operands = {value}});
            }
            const auto literal =
                append({.kind = payloadEnum                     ? ExprKind::Integer
                                : variant || type == Type::Bool ? ExprKind::Boolean
                                                                : ExprKind::EnumCase,
                        .type = result_.module.expressions[tag].type,
                        .span = span,
                        .integer = item->tag});
            match_test(arm, match_equal(tag, literal, span));

            CheckedPattern checked{.tag = item->tag};
            for (Id index = 0; index < arguments.size(); ++index) {
                const auto child = arguments[index];
                const auto part = append({.kind = !variant    ? ExprKind::EnumPayload
                                                  : item->tag ? ExprKind::VariantValue
                                                              : ExprKind::VariantError,
                                          .type = item->payload[index],
                                          .span = input().expressions[child].span,
                                          .operands = {value},
                                          .integer = item->tag,
                                          .target = index});
                auto typed =
                    analyze_pattern(function, child, part, item->payload[index], arm, true);
                if (!typed) {
                    return std::nullopt;
                }
                checked.payload.push_back(std::move(*typed));
            }
            return checked;
        }
        if (nested && kind == Kind::Name && pattern.token.text != "this" &&
            pattern.token.text != "super") {
            const auto local = bind(function, pattern.token, type, false);
            arm.bindings.push_back(
                {.kind = StmtKind::Bind, .span = span, .value = value, .local = local});
            return CheckedPattern{};
        }
        if (nested && (kind == Kind::Integer || kind == Kind::Float || kind == Kind::String ||
                       kind == Kind::Character || kind == Kind::Boolean || kind == Kind::Unary ||
                       (kind == Kind::Null && pattern.token.text == "null"))) {
            const auto literal = pattern_literal(id, type);
            const auto actual = result_.module.expressions[literal].type;
            require_type(actual, type, span, "pattern literal type");
            if (actual != type || actual == Type::Error) {
                return std::nullopt;
            }
            match_test(arm, match_equal(value, literal, span));
            return CheckedPattern{.literal = literal};
        }
        if (type == Type::Bool) {
            report(span, "expected a Boolean literal or '_' in match pattern");
        } else if (type_argument(type, StructuralKind::Option) ||
                   type_argument(type, StructuralKind::Result)) {
            report(span, "expected an Option or Result case with a payload pattern where required");
        } else if (!cases.empty()) {
            report(span,
                   "pattern must name a case of enum '" + std::string(describe_type(type)) + "'");
        } else {
            report(span, "expected a payload pattern");
        }
        return std::nullopt;
    }

    Id pattern_literal(ast::ExprId id, Type type) {
        const auto &pattern = input().expressions[id];
        if (pattern.kind == ast::ExprKind::Unary) {
            const auto &operand = input().expressions[pattern.operands.front()];
            if (operand.kind == ast::ExprKind::Float) {
                auto text = operand.token.text;
                if (pattern.token.text == "-") {
                    text.insert(text.begin(), '-');
                }
                Expr literal{.kind = ExprKind::Float, .type = Type::Error, .span = pattern.span};
                set_float(literal, std::move(text), type);
                return append(std::move(literal));
            }
        }
        return analyze_expr(id, type);
    }

    Body analyze_match(Function &function, const ast::Stmt &source, Id subject, Type type) {
        const auto cases = match_cases(type);
        if (cases.empty()) {
            if (type != Type::Error) {
                report(input().expressions[*source.value].span,
                       "match requires a Bool, nonempty enum, Option, or Result");
            }
            return {};
        }
        const auto slot = function.locals.size();
        function.locals.push_back(type);
        const auto subjectSpan = input().expressions[*source.value].span;
        const auto load =
            append({.kind = ExprKind::Load, .type = type, .span = subjectSpan, .target = slot});
        Stmt dispatch{.kind = StmtKind::Match, .span = source.span};
        std::vector<CheckedPattern> patterns;
        patterns.reserve(source.arms.size());
        PatternMatrix previous;
        const auto types = std::span(&type, 1);
        bool complete = false;
        bool allReturn = true;
        for (const auto &arm : source.arms) {
            const auto span = input().expressions[arm.pattern].span;
            if (complete) {
                report(span, "unreachable match arm");
                continue;
            }
            hir::MatchArm branch{.span = arm.span};
            scopes_.emplace_back();
            auto pattern = analyze_pattern(function, arm.pattern, load, type, branch, false);
            if (!pattern || !pattern_useful(previous, {&*pattern}, types)) {
                if (pattern) {
                    report(span, "duplicate match pattern or unreachable match arm");
                }
                scopes_.pop_back();
                continue;
            }
            if (arm.guard) {
                branch.guard = analyze_expr(*arm.guard, Type::Bool);
                const auto &guard = result_.module.expressions[*branch.guard];
                if (guard.type != Type::Never) {
                    require_type(guard.type, Type::Bool, guard.span, "match guard type");
                }
            } else {
                patterns.push_back(std::move(*pattern));
                previous.push_back({&patterns.back()});
                complete = !pattern_useful(previous, {nullptr}, types);
                if (complete) {
                    branch.condition.reset();
                }
            }
            auto nested = analyze_block(function, arm.body);
            scopes_.pop_back();
            allReturn =
                allReturn &&
                (nested.returns ||
                 (branch.guard && result_.module.expressions[*branch.guard].type == Type::Never));
            branch.body = std::move(nested.statements);
            dispatch.arms.push_back(std::move(branch));
        }
        if (!complete) {
            std::string missing;
            for (const auto &item : cases) {
                CheckedPattern pattern{.tag = item.tag,
                                       .payload = std::vector<CheckedPattern>(item.payload.size())};
                if (pattern_useful(previous, {&pattern}, types)) {
                    if (!missing.empty()) {
                        missing += ", ";
                    }
                    missing += item.name;
                }
            }
            report(source.span, "non-exhaustive match, missing: " + missing);
        }
        Body body{.returns = complete && allReturn};
        body.statements.push_back(
            {.kind = StmtKind::Bind, .span = subjectSpan, .value = subject, .local = slot});
        body.statements.push_back(std::move(dispatch));
        return body;
    }

    Stmt lower_for(Function &function, const ast::Stmt &source, Id iterable, Type arrayType,
                   Type elementType) {
        const auto span = source.span;
        const auto arraySlot = function.locals.size();
        function.locals.push_back(arrayType);
        const auto indexSlot = function.locals.size();
        function.locals.push_back(Type::Int);

        const auto array =
            append({.kind = ExprKind::Load, .type = arrayType, .span = span, .target = arraySlot});
        const auto counter =
            append({.kind = ExprKind::Load, .type = Type::Int, .span = span, .target = indexSlot});
        const auto zero = append({.kind = ExprKind::Integer, .type = Type::Int, .span = span});
        const auto one =
            append({.kind = ExprKind::Integer, .type = Type::Int, .span = span, .integer = 1});
        const auto length = append(
            {.kind = ExprKind::ArrayLength, .type = Type::Int, .span = span, .operands = {array}});
        const auto condition = append({.kind = ExprKind::Binary,
                                       .type = Type::Bool,
                                       .span = span,
                                       .operands = {counter, length},
                                       .text = "<"});
        const auto selected = append({.kind = ExprKind::Index,
                                      .type = elementType,
                                      .span = span,
                                      .operands = {array, counter}});
        const auto increment = append({.kind = ExprKind::Binary,
                                       .type = Type::Int,
                                       .span = span,
                                       .operands = {counter, one},
                                       .text = "+"});

        Stmt loop{.kind = StmtKind::While, .span = span, .value = condition};
        // Advance the hidden counter before user statements so continue reaches the next item.
        loop.body = for_body(
            function, source, selected, elementType,
            {.kind = StmtKind::Assign, .span = span, .value = increment, .local = indexSlot});

        Stmt block{.kind = StmtKind::Block, .span = span};
        block.body.push_back(
            {.kind = StmtKind::Bind, .span = span, .value = iterable, .local = arraySlot});
        block.body.push_back(
            {.kind = StmtKind::Bind, .span = span, .value = zero, .local = indexSlot});
        block.body.push_back(std::move(loop));
        return block;
    }

    std::vector<Stmt> for_body(Function &function, const ast::Stmt &source, Id selected,
                               Type elementType, Stmt advance) {
        scopes_.emplace_back();
        const auto item = bind(function, source.name, elementType, false);
        loopBreaks_.push_back(false);
        auto userBody = analyze_block(function, source.body);
        loopBreaks_.pop_back();
        scopes_.pop_back();

        std::vector<Stmt> body;
        body.push_back(
            {.kind = StmtKind::Bind, .span = source.name.span, .value = selected, .local = item});
        body.push_back(std::move(advance));
        body.insert(body.end(), std::make_move_iterator(userBody.statements.begin()),
                    std::make_move_iterator(userBody.statements.end()));
        return body;
    }

    Stmt lower_range(Function &function, const ast::Stmt &source, const ast::Expr &range) {
        const auto span = range.span;
        const auto first = analyze_expr(range.operands[0], Type::Int);
        const auto last = analyze_expr(range.operands[1], Type::Int);
        require_type(result_.module.expressions[first].type, Type::Int,
                     input().expressions[range.operands[0]].span, "range lower bound type");
        require_type(result_.module.expressions[last].type, Type::Int,
                     input().expressions[range.operands[1]].span, "range upper bound type");

        Stmt block{.kind = StmtKind::Block, .span = source.span};
        const auto local = [&](Type type, Id value) {
            const auto slot = function.locals.size();
            function.locals.push_back(type);
            block.body.push_back(
                {.kind = StmtKind::Bind, .span = span, .value = value, .local = slot});
            return slot;
        };
        const auto load = [&](Type type, Id slot) {
            return append({.kind = ExprKind::Load, .type = type, .span = span, .target = slot});
        };
        const auto binary = [&](Type type, std::string op, Id left, Id right) {
            return append({.kind = ExprKind::Binary,
                           .type = type,
                           .span = span,
                           .operands = {left, right},
                           .text = std::move(op)});
        };
        const auto index = local(Type::Int, first);
        const auto end = local(Type::Int, last);
        const auto current = load(Type::Int, index);
        const auto limit = load(Type::Int, end);
        const bool inclusive = range.token.text == "..=";
        auto condition = binary(Type::Bool, inclusive ? "<=" : "<", current, limit);
        const auto one =
            append({.kind = ExprKind::Integer, .type = Type::Int, .span = span, .integer = 1});
        const auto increment = binary(Type::Int, "+", current, one);
        Stmt advance{.kind = StmtKind::Assign, .span = span, .value = increment, .local = index};
        if (inclusive) {
            // The last iteration must leave the counter untouched, even at Int.max.
            const auto yes =
                append({.kind = ExprKind::Boolean, .type = Type::Bool, .span = span, .integer = 1});
            const auto no = append({.kind = ExprKind::Boolean, .type = Type::Bool, .span = span});
            const auto active = local(Type::Bool, yes);
            condition = binary(Type::Bool, "&&", load(Type::Bool, active), condition);
            const auto finalItem = binary(Type::Bool, "==", current, limit);
            Stmt step{.kind = StmtKind::If, .span = span, .value = finalItem};
            step.body.push_back(
                {.kind = StmtKind::Assign, .span = span, .value = no, .local = active});
            step.alternative.push_back(std::move(advance));
            advance = std::move(step);
        }
        block.body.push_back(
            {.kind = StmtKind::While,
             .span = source.span,
             .value = condition,
             .body = for_body(function, source, current, Type::Int, std::move(advance))});
        return block;
    }

    Id analyze_expr(ast::ExprId sourceId, Type expected = Type::Error) {
        const auto &source = input().expressions[sourceId];
        if (source.kind == ast::ExprKind::Call && source.token.text == "super") {
            report(source.span, "super(...) must be the first statement of a derived constructor");
            return append({.kind = ExprKind::MethodCall, .type = Type::Error, .span = source.span});
        }
        if (source.kind == ast::ExprKind::Call && is_variant_constructor(source.token.text)) {
            return analyze_variant(source, expected);
        }
        if (source.kind == ast::ExprKind::Array || source.kind == ast::ExprKind::Map ||
            source.kind == ast::ExprKind::Set) {
            return append_with_context(analyze_collection_literal(source, expected), expected);
        }
        if (source.kind == ast::ExprKind::Index) {
            return append_with_context(analyze_index(source), expected);
        }
        Expr expression{.kind = ExprKind::Integer, .type = Type::Error, .span = source.span};
        if (is_range(source)) {
            report(source.span, "range is only supported directly as a for iterable");
            return append(std::move(expression));
        }
        if (source.kind == ast::ExprKind::Binary && source.token.text == "??") {
            return append_with_context(analyze_coalesce(source), expected);
        }
        if (source.kind == ast::ExprKind::Conditional) {
            return analyze_conditional(source, expected);
        }
        if (source.kind == ast::ExprKind::Lambda) {
            return analyze_lambda(source, expected);
        }
        if (auto call = analyze_indirect_call(source)) {
            return append_with_context(std::move(*call), expected);
        }
        if (source.kind == ast::ExprKind::Call) {
            if (const auto operation = concurrency_operation(source.token.text)) {
                return append_with_context(analyze_concurrency(source, *operation), expected);
            }
        }
        if (auto variant = enum_case(source)) {
            if (const auto id = nominal_id(variant->type);
                id && !nominalGenericParameters_[*id].empty()) {
                if (declaration_id(expected) == id && !instance_arguments(expected).empty()) {
                    variant->type = expected;
                } else {
                    report(source.span, "generic enum case requires a type context");
                    variant->type = Type::Error;
                }
            }
            return append(std::move(*variant));
        }
        if (auto variant = enum_constructor(source, expected)) {
            return append(std::move(*variant));
        }
        if (auto reference = function_reference(sourceId, expected)) {
            return append_with_context(std::move(*reference), expected);
        }
        if (const auto field = static_field(source)) {
            return append_with_context({.kind = ExprKind::Field,
                                        .type = field->type,
                                        .span = source.span,
                                        .text = source.token.text},
                                       expected);
        }
        if (auto nominal = analyze_nominal_call(source, expected)) {
            return append_with_context(std::move(*nominal), expected);
        }
        if (const auto message = unimplemented_expression(source); !message.empty()) {
            report(source.span, std::string(message));
            return append(std::move(expression));
        }
        if (source.kind == ast::ExprKind::Unary &&
            (source.token.text == "-" || source.token.text == "+")) {
            const auto &operand = input().expressions[source.operands.front()];
            if (operand.kind == ast::ExprKind::Integer) {
                set_integer(expression, operand.token.text, source.token.text == "-", expected);
                return append(std::move(expression));
            }
        }
        const bool print = source.kind == ast::ExprKind::Call && source.token.text == "println";
        if ((source.kind == ast::ExprKind::Call && !print) ||
            source.kind == ast::ExprKind::Invoke) {
            const auto first = source.kind == ast::ExprKind::Invoke ? 1U : 0U;
            const auto args = std::span(source.operands).subspan(first);
            const auto candidates = resolve_callees(source);
            const auto callee = bind_call_arguments(
                source, args, candidates, expression.operands, expected,
                [this](Id id) -> const Function & { return result_.module.functions[id]; });
            analyze_call(source, expression, callee, false);
            return append_with_context(std::move(expression), expected);
        }
        if (source.kind == ast::ExprKind::Unary || source.kind == ast::ExprKind::Binary) {
            const auto first = analyze_expr(source.operands.front(), expected);
            expression.operands.push_back(first);
            if (source.kind == ast::ExprKind::Binary) {
                const auto leftType = result_.module.expressions[first].type;
                expression.operands.push_back(analyze_expr(source.operands.back(), leftType));
            }
        } else {
            for (const auto operand : source.operands) {
                expression.operands.push_back(analyze_expr(operand));
            }
        }
        switch (source.kind) {
        case ast::ExprKind::Integer:
            set_integer(expression, source.token.text, false, expected);
            break;
        case ast::ExprKind::Float:
            set_float(expression, source.token.text, expected);
            break;
        case ast::ExprKind::String:
            if (const auto *value = std::get_if<std::string>(&source.quoted)) {
                expression.kind = ExprKind::String;
                expression.type = Type::String;
                expression.text = *value;
            } else {
                report(source.span, "string literal has no decoded value");
            }
            break;
        case ast::ExprKind::Character:
            if (const auto *value = std::get_if<char32_t>(&source.quoted)) {
                expression.kind = ExprKind::Character;
                expression.type = Type::Char;
                expression.integer = *value;
            } else {
                report(source.span, "character literal has no decoded value");
            }
            break;
        case ast::ExprKind::Boolean:
            expression.kind = ExprKind::Boolean;
            expression.type = Type::Bool;
            expression.integer = source.token.text == "true" ? 1 : 0;
            break;
        case ast::ExprKind::Name:
            if (const auto local = find_local(source.token)) {
                expression.kind = ExprKind::Load;
                expression.type = local->type;
                expression.target = local->id;
                if (local->referenceView) {
                    return coerce_reference(
                        coerce_reference(append(std::move(expression)), *local->referenceView),
                        expected);
                }
            }
            break;
        case ast::ExprKind::Unary:
            if (source.token.text == "await") {
                if (!activeAsync_) {
                    report(source.span, "await is only supported inside an async function");
                }
                const auto &operand = result_.module.expressions[expression.operands.front()];
                const auto payload = type_argument(operand.type, StructuralKind::Task);
                if (!payload && operand.type != Type::Error) {
                    report(operand.span, "await operand type must be Task");
                }
                expression.kind = ExprKind::Await;
                expression.type = payload.value_or(Type::Error);
                break;
            }
            [[fallthrough]];
        case ast::ExprKind::Binary:
            analyze_operator(source.token, source.kind == ast::ExprKind::Unary, expression);
            break;
        case ast::ExprKind::Call:
            analyze_call(source, expression, std::nullopt, true);
            break;
        case ast::ExprKind::Invoke:
            break;
        case ast::ExprKind::Member:
        case ast::ExprKind::SafeMember:
            analyze_member(source, expression);
            break;
        case ast::ExprKind::Conversion: {
            const auto target = type_of(source.conversionType.value(), currentUnit_);
            const auto operand = result_.module.expressions[expression.operands.front()].type;
            if (operand == Type::Error || target == Type::Error) {
                break;
            }
            const auto underlying = [this](Type type) -> std::optional<Type> {
                if (const auto id = nominal_id(type)) {
                    return result_.module.nominalTypes.at(*id).underlying;
                }
                return std::nullopt;
            };
            if (underlying(target) == operand || underlying(operand) == target) {
                expression.kind = ExprKind::ConvertDistinct;
                expression.type = target;
            } else {
                report(source.span, "cannot convert " + std::string(describe_type(operand)) +
                                        " to " + std::string(describe_type(target)));
            }
            break;
        }
        case ast::ExprKind::TypeTest: {
            const auto operandId = expression.operands.front();
            const auto operand = result_.module.expressions[operandId].type;
            const auto target = value_type(*source.conversionType);
            if (operand != Type::Error && target != Type::Error) {
                expression.kind = ExprKind::TypeTest;
                expression.typeOperand = target;
                expression.type = Type::Bool;
                expression.integer = operand == target ? 1 : 0;
                const auto origin =
                    declaration_id(semantic_nullable_payload(operand).value_or(operand));
                const auto wanted = declaration_id(target);
                const auto reference = [&](Id id) {
                    const auto &nominal = result_.module.nominalTypes[id];
                    return !nominal.underlying && nominal.kind != ast::NominalKind::Enum;
                };
                if (wanted && reference(*wanted) &&
                    ((origin && reference(*origin)) || genericBounds_.contains(operand))) {
                    expression.text = "runtime-type";
                } else if (semantic_nullable_payload(operand) == target) {
                    expression.text = "present";
                }
            }
            break;
        }
        case ast::ExprKind::Propagate: {
            const auto &operand = result_.module.expressions[expression.operands.front()];
            const auto payload = type_argument(operand.type, StructuralKind::Result);
            const auto returnError = type_argument(activeReturnType_, StructuralKind::Result, 1);
            if (!payload && operand.type != Type::Error) {
                report(operand.span, "propagation operand type must be Result");
            }
            if (!returnError && activeReturnType_ != Type::Error) {
                report(source.span, "Result propagation requires a Result return type");
            } else if (returnError && payload &&
                       returnError != type_argument(operand.type, StructuralKind::Result, 1)) {
                report(source.span, "Result propagation requires the same error type");
            }
            expression.kind = ExprKind::PropagateResult;
            expression.type = payload.value_or(Type::Error);
            break;
        }
        case ast::ExprKind::Array:
        case ast::ExprKind::Map:
        case ast::ExprKind::Set:
        case ast::ExprKind::Index:
            break;
        case ast::ExprKind::Null:
            if (source.token.text == "None") {
                if (type_argument(expected, StructuralKind::Option)) {
                    expression.kind = ExprKind::MakeNone;
                    expression.type = expected;
                } else {
                    report(source.span, "None requires an Option context");
                }
            } else if (semantic_nullable_payload(expected)) {
                expression.kind = ExprKind::Null;
                expression.type = expected;
            } else {
                report(source.span, "null requires a nullable type");
            }
            break;
        case ast::ExprKind::Conditional:
        case ast::ExprKind::Lambda:
            break;
        }
        return append_with_context(std::move(expression), expected);
    }

    Expr analyze_concurrency(const ast::Expr &source, ConcurrencyOp operation) {
        const auto target = static_cast<Id>(operation);
        const auto &signature = *concurrency_signature(target);
        Expr result{.kind = ExprKind::Concurrency,
                    .type = Type::Error,
                    .span = source.span,
                    .text = std::string(signature.name),
                    .target = target};
        if (source.operands.size() != signature.arity) {
            report(source.span, "incorrect argument count for '" + result.text + "'");
            return result;
        }
        if (operation == ConcurrencyOp::BlockOn && activeAsync_) {
            report(source.span, "use await instead of blockOn inside an async function");
        }
        for (Id index = 0; index < signature.arity; ++index) {
            const bool callback = signature.callback == index;
            const auto expected =
                callback ? structural_type({.kind = StructuralKind::Function,
                                            .arguments = {signature.callbackArgument, Type::Int}})
                         : signature.parameters[index];
            const auto value = analyze_expr(source.operands[index], expected);
            const auto &operand = result_.module.expressions[value];
            require_type(operand.type, expected, operand.span, "concurrency argument type");
            if (callback && operation != ConcurrencyOp::WithGroup && operand.type != Type::Error &&
                !((operand.kind == ExprKind::Lambda ||
                   operand.kind == ExprKind::FunctionReference) &&
                  operand.operands.empty())) {
                report(operand.span,
                       "worker entry must be a directly supplied capture-free function");
            }
            result.operands.push_back(value);
        }
        result.type = signature.result;
        return result;
    }

    Id analyze_lambda(const ast::Expr &source, Type expected) {
        const auto *context = result_.module.types.find(expected);
        const auto expectedResult = context && context->shape.kind == StructuralKind::Function
                                        ? context->shape.arguments.back()
                                        : Type::Error;
        TypeShape shape{.kind = StructuralKind::Function};
        Function frame{.name = "<lambda>", .span = source.span, .source = currentUnit_};
        scopes_.emplace_back();
        for (const auto &parameter : source.lambdaParameters) {
            const auto type = value_type(parameter.type);
            shape.arguments.push_back(type);
            frame.params.push_back(type);
            bind(frame, parameter.name, type, false);
        }
        lambdaFrames_.push_back({scopes_.size() - 1, frame});
        const auto parentResult = std::exchange(
            activeReturnType_, expectedResult == Type::Error ? Type::Unit : expectedResult);
        const auto parentAsync = std::exchange(activeAsync_, false);
        const auto parentUnsafe = std::exchange(activeUnsafe_, false);
        const auto body = analyze_expr(source.operands.front(), expectedResult);
        auto captures = std::move(lambdaFrames_.back().values);
        lambdaFrames_.pop_back();
        activeReturnType_ = parentResult;
        activeAsync_ = parentAsync;
        activeUnsafe_ = parentUnsafe;
        scopes_.pop_back();
        const auto &bodyValue = result_.module.expressions[body];
        require_type(bodyValue.type, expectedResult, bodyValue.span, "lambda result type");
        shape.arguments.push_back(bodyValue.type);
        const auto type = std::ranges::find(shape.arguments, Type::Error) != shape.arguments.end()
                              ? Type::Error
                              : structural_type(std::move(shape));
        if (type == Type::Error) {
            return append({.kind = ExprKind::Lambda, .type = type, .span = source.span});
        }
        for (const auto &entry : activeTypeParameters_) {
            frame.genericParameters.push_back(entry.second);
        }
        std::ranges::sort(frame.genericParameters);
        frame.result = bodyValue.type;
        frame.body.push_back(
            {.kind = frame.result == Type::Unit ? StmtKind::Expression : StmtKind::Return,
             .span = bodyValue.span,
             .value = body});
        const auto target = lambdaFunctions_.size();
        auto arguments = frame.genericParameters;
        lambdaFunctions_.push_back(std::move(frame));
        return append_with_context({.kind = ExprKind::Lambda,
                                    .type = type,
                                    .span = source.span,
                                    .operands = std::move(captures),
                                    .target = target,
                                    .typeArguments = std::move(arguments)},
                                   expected);
    }

    std::optional<Expr> analyze_indirect_call(const ast::Expr &source) {
        const bool named = source.kind == ast::ExprKind::Call;
        const bool invoke =
            source.kind == ast::ExprKind::Invoke &&
            input().expressions[source.operands.front()].kind != ast::ExprKind::Member;
        if (!named && !invoke) {
            return std::nullopt;
        }
        Expr result{.kind = ExprKind::IndirectCall, .type = Type::Error, .span = source.span};
        if (named) {
            if (const auto binding = lookup_local(source.token)) {
                result.operands.push_back(append({.kind = ExprKind::Load,
                                                  .type = binding->type,
                                                  .span = source.token.span,
                                                  .target = binding->id}));
            }
            if (result.operands.empty()) {
                return std::nullopt;
            }
        } else {
            result.operands.push_back(analyze_expr(source.operands.front()));
        }
        return finish_indirect_call(source, std::move(result),
                                    std::span(source.operands).subspan(named ? 0 : 1));
    }

    Expr finish_indirect_call(const ast::Expr &source, Expr result,
                              std::span<const ast::ExprId> arguments) {
        const auto callable = result_.module.expressions[result.operands.front()].type;
        const auto *type = result_.module.types.find(callable);
        if (!type || type->shape.kind != StructuralKind::Function) {
            if (callable != Type::Error) {
                report(source.span, "called value must have a function type");
            }
            return result;
        }
        const auto &signature = type->shape.arguments;
        if (arguments.size() + 1 != signature.size()) {
            report(source.span, "incorrect argument count for function value");
            return result;
        }
        for (Id index = 0; index < arguments.size(); ++index) {
            const auto value = analyze_expr(arguments[index], signature[index]);
            const auto &actual = result_.module.expressions[value];
            require_type(actual.type, signature[index], actual.span, "argument type");
            result.operands.push_back(value);
        }
        result.type =
            type->shape.asynchronous
                ? structural_type({.kind = StructuralKind::Task, .arguments = {signature.back()}},
                                  "Task")
                : signature.back();
        return result;
    }

    std::optional<Expr> function_reference(ast::ExprId id, Type expected) {
        const auto &source = input().expressions[id];
        if (source.kind != ast::ExprKind::Name && source.kind != ast::ExprKind::Member) {
            return std::nullopt;
        }
        const auto name = qualified_name(id);
        if (name.empty()) {
            return std::nullopt;
        }
        const auto location = locate(currentUnit_, name);
        const auto &functions = moduleScopes_[location.unit].functions;
        const auto entry = functions.find(location.name);
        if (entry == functions.end()) {
            return std::nullopt;
        }
        const auto *context = result_.module.types.find(expected);
        const bool contextual = context && context->shape.kind == StructuralKind::Function;
        Expr result{.kind = ExprKind::FunctionReference, .type = Type::Error, .span = source.span};
        const Function *selected = nullptr;
        std::vector<Type> chosenArguments;
        std::optional<TypeShape> chosenShape;
        bool visible = false;
        bool ambiguous = false;
        for (const auto &symbol : entry->second) {
            if (location.external && !is_public(symbol.declaration->modifiers)) {
                continue;
            }
            visible = true;
            const auto &function = result_.module.functions[symbol.id];
            TypeShape shape{.kind = StructuralKind::Function,
                            .arguments = function.params,
                            .asynchronous = function.asynchronous};
            shape.arguments.push_back(function.result);
            Substitution bindings;
            if (!function.genericParameters.empty()) {
                if (!contextual || shape.arguments.size() != context->shape.arguments.size()) {
                    continue;
                }
                for (const auto parameter : function.genericParameters) {
                    bindings.try_emplace(parameter, Type::Error);
                }
                bool fits = true;
                for (Id index = 0; index < shape.arguments.size() && fits; ++index) {
                    fits = infer(shape.arguments[index], context->shape.arguments[index], bindings);
                }
                if (!fits || std::ranges::any_of(bindings, [](const auto &item) {
                        return item.second == Type::Error;
                    })) {
                    continue;
                }
                for (auto &argument : shape.arguments) {
                    argument = substitute(argument, bindings);
                }
            }
            if (contextual && shape != context->shape &&
                !assignable(structural_type(shape), expected)) {
                continue;
            }
            if (selected &&
                selected->genericParameters.empty() != function.genericParameters.empty()) {
                if (!function.genericParameters.empty()) {
                    continue;
                }
            } else if (selected) {
                ambiguous = true;
                continue;
            }
            ambiguous = false;
            selected = &function;
            result.target = symbol.id;
            chosenArguments.clear();
            for (const auto parameter : function.genericParameters) {
                chosenArguments.push_back(bindings.at(parameter));
            }
            chosenShape = std::move(shape);
        }
        if (ambiguous) {
            report(source.span, "ambiguous function reference '" + name + "'");
            return result;
        }
        if (!selected) {
            report(source.span, visible ? "no function reference matches the expected type"
                                        : "function '" + name + "' is not public");
            return result;
        }
        if (selected->foreignC) {
            report(source.span, "C ABI functions require a direct call");
            return result;
        }
        result.typeArguments = chosenArguments;
        if (!chosenArguments.empty()) {
            pendingBounds_.push_back({selected->genericParameters, std::move(chosenArguments),
                                      source.span, currentUnit_});
        }
        result.type = structural_type(std::move(*chosenShape));
        return result;
    }

    Id analyze_conditional(const ast::Expr &source, Type expected) {
        const auto condition = analyze_expr(source.operands[0], Type::Bool);
        const auto &test = result_.module.expressions[condition];
        require_type(test.type, Type::Bool, test.span, "conditional condition type");

        const auto whenTrue = analyze_expr(source.operands[1], expected);
        const auto trueType = result_.module.expressions[whenTrue].type;
        const auto fallback =
            expected == Type::Error && trueType != Type::Never ? trueType : expected;
        const auto whenFalse = analyze_expr(source.operands[2], fallback);
        const auto &other = result_.module.expressions[whenFalse];
        if (other.type != Type::Never && trueType != Type::Never) {
            require_type(other.type, trueType, other.span, "conditional branch type");
        }
        return append({.kind = ExprKind::Conditional,
                       .type = trueType == Type::Never ? other.type : trueType,
                       .span = source.span,
                       .operands = {condition, whenTrue, whenFalse}});
    }

    static std::string_view unimplemented_expression(const ast::Expr &source) {
        switch (source.kind) {
        case ast::ExprKind::Unary:
            if (source.token.text == "move") {
                return "move is not supported by the native checker";
            }
            if (source.token.text == "*") {
                return "raw pointer dereference is not supported by the native checker";
            }
            break;
        default:
            break;
        }
        return {};
    }

    std::vector<Id> resolve_callees(const ast::Expr &source) {
        std::string name = source.token.text;
        auto span = source.token.span;
        if (source.kind == ast::ExprKind::Invoke) {
            const auto &callee = input().expressions[source.operands.front()];
            if (callee.kind != ast::ExprKind::Member) {
                report(callee.span, "indirect calls are not supported by the native checker");
                return {};
            }
            const auto &base = input().expressions[callee.operands.front()];
            if (base.kind != ast::ExprKind::Name ||
                std::ranges::any_of(scopes_, [&base](const auto &scope) {
                    return scope.contains(base.token.text);
                })) {
                report(callee.span, "indirect calls are not supported by the native checker");
                return {};
            }
            name = base.token.text + "." + callee.token.text;
            span = callee.span;
        }

        const auto location = locate(currentUnit_, name);
        const auto &functions = moduleScopes_[location.unit].functions;
        const auto entry = functions.find(location.name);
        if (entry == functions.end()) {
            report(span, "unknown function '" + name + "'");
            return {};
        }
        std::vector<Id> candidates;
        for (const auto &function : entry->second) {
            if (!location.external || is_public(function.declaration->modifiers)) {
                candidates.push_back(function.id);
            }
        }
        if (candidates.empty()) {
            report(span, "function '" + name + "' is not public");
        }
        return candidates;
    }

    bool requires_argument_context(ast::ExprId id) const {
        const auto &argument = input().expressions[id];
        return argument.kind == ast::ExprKind::Null ||
               (argument.operands.empty() &&
                (argument.kind == ast::ExprKind::Array || argument.kind == ast::ExprKind::Map ||
                 argument.kind == ast::ExprKind::Set));
    }

    std::optional<unsigned> conversion_rank(ast::ExprId argument, std::optional<Id> analyzed,
                                            Type expected) {
        if (analyzed) {
            const auto actual = result_.module.expressions[*analyzed].type;
            if (actual == expected) {
                return 0;
            }
            const auto payload = semantic_nullable_payload(expected);
            return (payload && assignable(actual, *payload)) || assignable(actual, expected)
                       ? std::optional(1U)
                       : std::nullopt;
        }
        const auto &source = input().expressions[argument];
        switch (source.kind) {
        case ast::ExprKind::Null:
            return (source.token.text == "None"
                        ? type_argument(expected, StructuralKind::Option).has_value()
                        : semantic_nullable_payload(expected).has_value())
                       ? std::optional(0U)
                       : std::nullopt;
        case ast::ExprKind::Array:
            if (type_argument(expected, StructuralKind::Array)) {
                return 0;
            }
            if (const auto payload = semantic_nullable_payload(expected);
                payload && type_argument(*payload, StructuralKind::Array)) {
                return 1;
            }
            return std::nullopt;
        case ast::ExprKind::Map:
            return type_argument(expected, StructuralKind::Map) ? std::optional(0U) : std::nullopt;
        case ast::ExprKind::Set:
            return type_argument(expected, StructuralKind::Set) ? std::optional(0U) : std::nullopt;
        default:
            return std::nullopt;
        }
    }

    struct Overload {
        Id id;
        std::vector<unsigned> ranks;
        std::vector<Type> parameters;
        Type result{Type::Error};
        std::vector<Type> genericArguments;
        Id defaultsUsed{};
    };

    bool infer(Type formal, Type actual, Substitution &bindings) {
        if (const auto parameter = bindings.find(formal); parameter != bindings.end()) {
            if (parameter->second == Type::Error) {
                parameter->second = actual;
            }
            return parameter->second == actual;
        }
        const auto *pattern = result_.module.types.find(formal);
        if (!pattern || pattern->shape.arguments.empty()) {
            return true;
        }
        if (const auto *instance = result_.module.types.find(actual)) {
            const auto &left = pattern->shape;
            const auto &right = instance->shape;
            if (left.kind != right.kind || left.declaration != right.declaration ||
                left.asynchronous != right.asynchronous ||
                left.arguments.size() != right.arguments.size()) {
                if (left.kind == StructuralKind::NominalInstance &&
                    right.kind == StructuralKind::NominalInstance &&
                    left.declaration != right.declaration) {
                    if (const auto base = nominal_view(actual, left.declaration)) {
                        return infer(formal, *base, bindings);
                    }
                }
                return true;
            }
            for (Id index = 0; index < left.arguments.size(); ++index) {
                if (!infer(left.arguments[index], right.arguments[index], bindings)) {
                    return false;
                }
            }
        } else {
            for (Id index = 0; index < pattern->shape.arguments.size(); ++index) {
                const auto argument = type_argument(actual, pattern->shape.kind, index);
                if (argument && !infer(pattern->shape.arguments[index], *argument, bindings)) {
                    return false;
                }
            }
        }
        return true;
    }

    static bool better(const Overload &left, const Overload &right) {
        bool improves = false;
        for (Id index = 0; index < left.ranks.size(); ++index) {
            if (left.ranks[index] > right.ranks[index]) {
                return false;
            }
            improves = improves || left.ranks[index] < right.ranks[index];
        }
        return improves || (left.ranks == right.ranks && left.defaultsUsed < right.defaultsUsed);
    }

    template <typename SignatureFor>
    std::optional<Overload>
    bind_call_arguments(const ast::Expr &source, std::span<const ast::ExprId> args,
                        std::span<const Id> candidates, std::vector<Id> &operands, Type expected,
                        SignatureFor signatureFor) {
        if (candidates.empty() || (candidates.size() == 1 &&
                                   signatureFor(candidates.front()).genericParameters.empty())) {
            const auto params =
                candidates.empty() ? std::span<const Type>{}
                                   : std::span<const Type>(signatureFor(candidates.front()).params);
            for (Id index = 0; index < args.size(); ++index) {
                operands.push_back(
                    analyze_expr(args[index], index < params.size() ? params[index] : Type::Error));
            }
            if (candidates.empty()) {
                return std::nullopt;
            }
            const auto &function = signatureFor(candidates.front());
            return Overload{
                .id = candidates.front(), .parameters = function.params, .result = function.result};
        }

        std::vector<std::optional<Id>> specified;
        for (const auto arg : args) {
            if (requires_argument_context(arg)) {
                specified.push_back(std::nullopt);
            } else {
                const auto expression = analyze_expr(arg);
                if (result_.module.expressions[expression].type == Type::Error) {
                    return std::nullopt;
                }
                specified.push_back(expression);
            }
        }
        std::vector<Overload> viable;
        std::optional<BoundUse> rejectedBound;
        for (const auto candidate : candidates) {
            const auto &function = signatureFor(candidate);
            if (args.size() > function.params.size() ||
                args.size() < function.requiredParameters.value_or(function.params.size())) {
                continue;
            }
            Substitution bindings;
            for (const auto parameter : function.genericParameters) {
                bindings.try_emplace(parameter, Type::Error);
            }
            bool valid = true;
            for (Id index = 0; index < args.size(); ++index) {
                if (specified[index] &&
                    !infer(function.params[index],
                           result_.module.expressions[*specified[index]].type, bindings)) {
                    valid = false;
                    break;
                }
            }
            if (expected != Type::Error && function.result != Type::Never &&
                std::ranges::any_of(
                    bindings, [](const auto &entry) { return entry.second == Type::Error; })) {
                valid = valid && infer(function.result, expected, bindings);
            }
            if (!valid || std::ranges::any_of(bindings, [](const auto &entry) {
                    return entry.second == Type::Error;
                })) {
                continue;
            }
            Overload scored{.id = candidate,
                            .result = substitute(function.result, bindings),
                            .defaultsUsed = function.params.size() - args.size()};
            for (const auto parameter : function.genericParameters) {
                scored.genericArguments.push_back(bindings.at(parameter));
            }
            for (Id index = 0; index < args.size(); ++index) {
                const auto parameter = substitute(function.params[index], bindings);
                const auto rank = conversion_rank(args[index], specified[index], parameter);
                if (!rank) {
                    break;
                }
                scored.parameters.push_back(parameter);
                scored.ranks.push_back(*rank * 2U + static_cast<unsigned>(!bindings.empty()));
            }
            if (scored.ranks.size() == args.size()) {
                BoundUse use{function.genericParameters, scored.genericArguments, source.span,
                             currentUnit_};
                if (unsatisfied_bound(use)) {
                    if (!rejectedBound) {
                        rejectedBound = std::move(use);
                    }
                    continue;
                }
                viable.push_back(std::move(scored));
            }
        }
        const Overload *best = nullptr;
        for (const auto &candidate : viable) {
            if (std::ranges::none_of(
                    viable, [&](const Overload &other) { return better(other, candidate); })) {
                if (best) {
                    report(source.span, "ambiguous overload");
                    return std::nullopt;
                }
                best = &candidate;
            }
        }
        if (!best) {
            if (rejectedBound) {
                validate_bounds(*rejectedBound);
            } else {
                report(source.span, "no overload matches the argument types");
            }
            return std::nullopt;
        }

        const auto &parameters = best->parameters;
        for (Id index = 0; index < args.size(); ++index) {
            if (specified[index]) {
                const auto id = *specified[index];
                operands.push_back(contextualize(id, parameters[index]));
            } else {
                operands.push_back(analyze_expr(args[index], parameters[index]));
            }
        }
        return *best;
    }

    std::string qualified_name(ast::ExprId id) const {
        const auto &source = input().expressions[id];
        if (source.kind == ast::ExprKind::Name) {
            if (std::ranges::none_of(scopes_, [&source](const auto &scope) {
                    return scope.contains(source.token.text);
                })) {
                return source.token.text;
            }
        } else if (source.kind == ast::ExprKind::Member) {
            auto base = qualified_name(source.operands.front());
            if (!base.empty()) {
                return std::move(base) + "." + source.token.text;
            }
        }
        return {};
    }

    const NominalSymbol *call_type(const std::string &name, SourceSpan span,
                                   bool preferFunction = false) {
        if (name.empty()) {
            return nullptr;
        }
        const auto location = locate(currentUnit_, name);
        const auto &scope = moduleScopes_[location.unit];
        const auto found = scope.nominals.find(location.name);
        if (found == scope.nominals.end() ||
            found->second.declaration->kind == ast::NominalKind::Enum ||
            (preferFunction && scope.functions.contains(location.name))) {
            return nullptr;
        }
        if (location.external && !is_public(found->second.declaration->modifiers)) {
            report(span, "type '" + name + "' is not public");
        }
        return &found->second;
    }

    void collect_nominal_methods(Type receiver, const ast::Name &name, bool staticCall,
                                 std::vector<MethodSignature> &methods,
                                 std::unordered_set<Type> &visited) {
        if (!visited.insert(receiver).second) {
            return;
        }
        if (const auto bounds = genericBounds_.find(receiver); bounds != genericBounds_.end()) {
            for (const auto bound : bounds->second) {
                collect_nominal_methods(bound, name, staticCall, methods, visited);
            }
        }
        auto id = declaration_id(receiver);
        if (!id || !nominalContracts_[*id].declaration) {
            return;
        }
        const auto add = [&](MethodSignature method, const Substitution &bindings) {
            if (method.source->name.text != name.text || method.staticMethod != staticCall ||
                !can_access_member(method.source->modifiers, method.owner)) {
                return;
            }
            method = specialize_method(std::move(method), bindings);
            if (std::ranges::none_of(methods, [&](const auto &existing) {
                    return same_method(existing, method) && compatible_method(existing, method);
                })) {
                methods.push_back(std::move(method));
            }
        };
        const auto &contract = nominalContracts_[*id];
        const auto bindings =
            substitutions(nominalGenericParameters_[*id], instance_arguments(receiver));
        for (const auto &method : contract.effective) {
            add(method.signature, bindings);
        }
        do {
            const auto bindings =
                substitutions(nominalGenericParameters_[*id], instance_arguments(receiver));
            for (const auto &method : nominalContracts_[*id].methods) {
                if (has_modifier(method.source->modifiers, "private")) {
                    add(method, bindings);
                }
            }
            receiver = class_base(receiver).value_or(Type::Error);
            id = declaration_id(receiver);
        } while (id);
    }

    std::optional<Type> nominal_view(Type receiver, Id owner, unsigned depth = 0) {
        if (depth >= 64) {
            return std::nullopt;
        }
        if (const auto id = declaration_id(receiver)) {
            if (*id == owner) {
                return receiver;
            }
            const auto bindings =
                substitutions(nominalGenericParameters_[*id], instance_arguments(receiver));
            for (const auto base : nominalContracts_[*id].baseTypes) {
                if (const auto found = nominal_view(substitute(base, bindings), owner, depth + 1)) {
                    return found;
                }
            }
        } else if (const auto bounds = genericBounds_.find(receiver);
                   bounds != genericBounds_.end()) {
            for (const auto bound : bounds->second) {
                if (const auto found = nominal_view(bound, owner, depth + 1)) {
                    return found;
                }
            }
        }
        return std::nullopt;
    }

    MethodSignature effective_implementation(const EffectiveMethod &method) {
        auto signature = method.signature;
        if (!method.classImplementation && method.defaults.size() == 1) {
            const auto &provider = nominalContracts_[method.defaults.front()];
            const auto candidate = std::ranges::find_if(provider.methods, [&](const auto &item) {
                return item.source->hasBody && same_method(signature, item);
            });
            if (candidate != provider.methods.end()) {
                signature = *candidate;
            }
        }
        return signature;
    }

    void prepare_method_implementations() {
        for (Id id = 0; id < nominalContracts_.size(); ++id) {
            auto &type = result_.module.nominalTypes[id];
            if (!type.nativeFields) {
                continue;
            }
            const auto candidate = self_type(id);
            for (const auto &effective : nominalContracts_[id].effective) {
                const auto &signature = effective.signature;
                if (signature.staticMethod) {
                    continue;
                }
                const auto selected = effective_implementation(effective);
                const auto implementation = nativeMethods_.find(selected.source);
                const auto owner = nominal_view(candidate, selected.owner);
                if (implementation == nativeMethods_.end() || !owner) {
                    continue;
                }
                const auto ownerArguments = instance_arguments(*owner);
                type.implementations.push_back(
                    {.name = signature.source->name.text,
                     .function = implementation->second,
                     .parameters = signature.params,
                     .methodParameters = signature.generics,
                     .ownerArguments = {ownerArguments.begin(), ownerArguments.end()},
                     .result = signature.result,
                     .asynchronous = signature.asynchronous,
                     .interfaceSlots = effective.interfaceSlots});
            }
        }
    }

    Expr check_member_call(const ast::Expr &source, Expr result, std::span<const ast::ExprId> args,
                           const std::vector<Function> &signatures, Type expected,
                           std::span<const std::optional<Id>> nativeTargets,
                           std::string_view unsupported, bool allowDefaults = false,
                           std::span<const Type> ownerArguments = {},
                           std::optional<Overload> *selected = nullptr) {
        std::vector<Id> ids;
        for (Id id = 0; id < signatures.size(); ++id) {
            ids.push_back(id);
        }
        const auto first = result.operands.size();
        const auto selection = bind_call_arguments(
            source, args, ids, result.operands, expected,
            [&signatures](Id id) -> const Function & { return signatures[id]; });
        if (!selection) {
            return result;
        }
        const auto &callee = signatures[selection->id];
        if (const auto target = nativeTargets[selection->id];
            target && (args.size() == callee.params.size() || allowDefaults)) {
            result.kind = ExprKind::Call;
            result.target = *target;
            result.typeArguments.assign(ownerArguments.begin(), ownerArguments.end());
            result.typeArguments.insert(result.typeArguments.end(),
                                        selection->genericArguments.begin(),
                                        selection->genericArguments.end());
        } else if (!selected) {
            require_native_support(source.span, std::string(unsupported));
        }
        if (selected) {
            *selected = selection;
        }
        result.type = selection->result;
        if (callee.asynchronous) {
            result.type =
                structural_type({.kind = StructuralKind::Task, .arguments = {result.type}}, "Task");
        }
        if (args.size() > callee.params.size() ||
            args.size() < callee.requiredParameters.value_or(callee.params.size())) {
            report(source.span, "incorrect argument count for '" + callee.name + "'");
        } else {
            for (Id index = 0; index < args.size(); ++index) {
                const auto &argument = result_.module.expressions[result.operands[first + index]];
                require_type(argument.type, selection->parameters[index], argument.span,
                             "argument type");
            }
        }
        return result;
    }

    Expr construct_class(const ast::Expr &source, const NominalSymbol &symbol,
                         std::span<const ast::ExprId> args, Type expected) {
        const auto &nominal = *symbol.declaration;
        Expr result{.kind = ExprKind::ConstructClass,
                    .type = Type::Error,
                    .span = source.span,
                    .text = nominal.name.text};
        if (nominal.kind != ast::NominalKind::Class) {
            report(source.span, "only classes can be constructed");
            return result;
        }
        const auto &contract = nominalContracts_[symbol.id];
        if (contract.state != InheritanceState::Complete) {
            return result;
        }
        const auto type = self_type(symbol.id);
        const auto &generics = nominalGenericParameters_[symbol.id];
        std::vector<Function> constructors;
        std::vector<std::optional<Id>> nativeTargets;
        for (const auto &constructor : contract.constructors) {
            if (can_access_member(constructor.source->modifiers, symbol.id)) {
                const auto native = nativeConstructors_.find(constructor.source);
                nativeTargets.push_back(native == nativeConstructors_.end()
                                            ? std::nullopt
                                            : std::optional(native->second));
                constructors.push_back({.name = nominal.name.text,
                                        .result = type,
                                        .params = constructor.params,
                                        .genericParameters = generics,
                                        .requiredParameters = constructor.requiredParameters});
            }
        }
        if (contract.constructors.empty()) {
            const auto native = defaultConstructors_.find(symbol.id);
            nativeTargets.push_back(native == defaultConstructors_.end()
                                        ? std::nullopt
                                        : std::optional(native->second));
            constructors.push_back(
                {.name = nominal.name.text, .result = type, .genericParameters = generics});
        } else if (constructors.empty()) {
            report(source.span, "no accessible constructor for '" + nominal.name.text + "'");
            return result;
        }
        return check_member_call(source, std::move(result), args, constructors,
                                 semantic_nullable_payload(expected).value_or(expected),
                                 nativeTargets, "class construction");
    }

    std::optional<Expr> analyze_nominal_call(const ast::Expr &source, Type expected) {
        if (source.kind == ast::ExprKind::Call) {
            if (const auto *type = call_type(source.token.text, source.token.span, true)) {
                return construct_class(source, *type, source.operands, expected);
            }
            return std::nullopt;
        }
        if (source.kind != ast::ExprKind::Invoke) {
            return std::nullopt;
        }
        const auto calleeId = source.operands.front();
        const auto &callee = input().expressions[calleeId];
        if (callee.kind != ast::ExprKind::Member) {
            return std::nullopt;
        }
        const auto args = std::span(source.operands).subspan(1);
        if (const auto *type = call_type(qualified_name(calleeId), callee.span, true)) {
            return construct_class(source, *type, args, expected);
        }
        const auto base = callee.operands.front();
        const auto *staticType = call_type(qualified_name(base), callee.span);
        if (!staticType && is_module_receiver(input().expressions[base])) {
            return std::nullopt;
        }
        Expr result{.kind = ExprKind::MethodCall,
                    .type = Type::Error,
                    .span = source.span,
                    .text = callee.token.text};
        Type receiver;
        if (staticType) {
            receiver = self_type(staticType->id);
        } else {
            const auto value = analyze_expr(base);
            receiver = result_.module.expressions[value].type;
            if (receiver == Type::Error) {
                return result;
            }
            if (callee.token.text == "contains" && !declaration_id(receiver) &&
                !genericBounds_.contains(receiver)) {
                return collection_contains(source, value);
            }
            result.operands.push_back(value);
        }
        std::vector<MethodSignature> methods;
        std::unordered_set<Type> visited;
        collect_nominal_methods(receiver, callee.token, staticType != nullptr, methods, visited);
        if (methods.empty()) {
            for (auto candidate = receiver; declaration_id(candidate);
                 candidate = class_base(candidate).value_or(Type::Error)) {
                if (!nominalContracts_[*declaration_id(candidate)].fields.contains(
                        callee.token.text)) {
                    continue;
                }
                Expr field{.kind = ExprKind::Field,
                           .type = Type::Error,
                           .span = callee.span,
                           .operands = result.operands};
                if (staticType) {
                    const auto signature = static_field(callee);
                    field.type = signature ? signature->type : Type::Error;
                } else {
                    analyze_member(callee, field);
                }
                return finish_indirect_call(source,
                                            {.kind = ExprKind::IndirectCall,
                                             .type = Type::Error,
                                             .span = source.span,
                                             .operands = {append(std::move(field))}},
                                            args);
            }
            report(callee.token.span, "no accessible method '" + callee.token.text + "'");
            return result;
        }
        std::vector<Function> signatures;
        std::vector<std::optional<Id>> nativeTargets;
        for (auto method : methods) {
            nativeTargets.push_back(std::nullopt);
            if (staticType) {
                const auto &outer = nominalGenericParameters_[staticType->id];
                method.generics.insert(method.generics.begin(), outer.begin(), outer.end());
            }
            signatures.push_back({.name = method.source->name.text,
                                  .result = method.result,
                                  .params = std::move(method.params),
                                  .asynchronous = method.asynchronous,
                                  .genericParameters = std::move(method.generics),
                                  .requiredParameters = method.requiredParameters});
        }
        std::optional<Overload> selection;
        auto call = check_member_call(source, std::move(result), args, signatures, expected,
                                      nativeTargets, "nominal method calls", true, {}, &selection);
        if (!selection) {
            return call;
        }
        const auto &method = methods[selection->id];
        const auto owner = nominal_view(receiver, method.owner);
        const auto implementation = nativeMethods_.find(method.source);
        const auto &baseSyntax = input().expressions[base];
        const bool direct =
            staticType ||
            (baseSyntax.kind == ast::ExprKind::Name && baseSyntax.token.text == "super") ||
            has_modifier(method.source->modifiers, "private");
        const auto dispatchReceiver = declaration_id(receiver) ? std::optional(receiver) : owner;
        if (!direct && dispatchReceiver) {
            const auto &nominal = result_.module.nominalTypes[*declaration_id(*dispatchReceiver)];
            if (nominal.nativeFields || nominal.kind == ast::NominalKind::Interface) {
                if (args.size() < method.params.size() && owner &&
                    implementation != nativeMethods_.end()) {
                    // Defaults belong to the selected declaration. Dispatch only once all
                    // arguments have been bound, even if the override defines other defaults.
                    call.kind = ExprKind::Call;
                    call.target = implementation->second;
                    call.dispatchDefault = true;
                    call.operands.front() = coerce_reference(call.operands.front(), *owner);
                    const auto outer = instance_arguments(*owner);
                    call.typeArguments.assign(outer.begin(), outer.end());
                    call.typeArguments.insert(call.typeArguments.end(),
                                              selection->genericArguments.begin(),
                                              selection->genericArguments.end());
                    return call;
                }
                if (receiver != *dispatchReceiver) {
                    call.operands.front() =
                        coerce_reference(call.operands.front(), *dispatchReceiver);
                }
                const auto bindings = substitutions(method.generics, selection->genericArguments);
                for (const auto parameter : method.params) {
                    call.dispatchParameters.push_back(substitute(parameter, bindings));
                }
                call.typeArguments = selection->genericArguments;
                if (nominal.kind == ast::NominalKind::Interface) {
                    call.interfaceSlot = interfaceSlots_.at(method.source);
                }
                call.integer = 1;
                return call;
            }
        }
        if (!owner || implementation == nativeMethods_.end()) {
            require_native_support(source.span, "nominal method calls");
            return call;
        }
        call.kind = ExprKind::Call;
        call.target = implementation->second;
        if (!staticType) {
            call.operands.front() = coerce_reference(call.operands.front(), *owner);
            const auto outer = instance_arguments(*owner);
            call.typeArguments = {outer.begin(), outer.end()};
        }
        call.typeArguments.insert(call.typeArguments.end(), selection->genericArguments.begin(),
                                  selection->genericArguments.end());
        return call;
    }

    std::optional<Expr> enum_case(const ast::Expr &source, bool allowPayload = false) {
        if (source.kind != ast::ExprKind::Member) {
            return std::nullopt;
        }
        const auto name = qualified_name(source.operands.front());
        if (name.empty()) {
            return std::nullopt;
        }
        const auto location = locate(currentUnit_, name);
        const auto &scope = moduleScopes_[location.unit];
        const auto symbol = scope.nominals.find(location.name);
        if (symbol == scope.nominals.end() ||
            symbol->second.declaration->kind != ast::NominalKind::Enum) {
            return std::nullopt;
        }
        Expr result{.kind = ExprKind::EnumCase, .type = Type::Error, .span = source.span};
        if (location.external && !is_public(symbol->second.declaration->modifiers)) {
            report(source.span, "enum '" + name + "' is not public");
            return result;
        }
        const auto &cases = result_.module.nominalTypes[symbol->second.id].cases;
        const auto item = std::ranges::find(cases, source.token.text, &EnumCase::name);
        if (item == cases.end()) {
            report(source.token.span,
                   "unknown case '" + source.token.text + "' in enum '" + name + "'");
            return result;
        }
        if (!allowPayload && !item->payload.empty()) {
            report(source.span, "enum case '" + source.token.text + "' requires a payload");
            return result;
        }
        result.type = nominal_type(symbol->second.id);
        result.integer = item->tag;
        return result;
    }

    std::optional<Expr> enum_constructor(const ast::Expr &source, Type expected) {
        if (source.kind != ast::ExprKind::Invoke) {
            return std::nullopt;
        }
        auto result = enum_case(input().expressions[source.operands.front()], true);
        if (!result || result->type == Type::Error) {
            return result;
        }
        const auto declaration = *nominal_id(result->type);
        const auto &nominal = result_.module.nominalTypes[declaration];
        const auto &cases = nominal.cases;
        const auto item = std::ranges::find(cases, result->integer, &EnumCase::tag);
        const auto arguments = std::span(source.operands).subspan(1);
        result->span = source.span;
        if (arguments.size() != item->payload.size()) {
            report(source.span, "enum case expects " + std::to_string(item->payload.size()) +
                                    " payload arguments");
            return result;
        }
        const auto &parameters = nominalGenericParameters_[declaration];
        const bool contextual =
            declaration_id(expected) == declaration && !instance_arguments(expected).empty();
        Substitution bindings;
        if (contextual) {
            bindings = substitutions(parameters, instance_arguments(expected));
        } else {
            for (const auto parameter : parameters) {
                bindings.try_emplace(parameter, Type::Error);
            }
        }
        for (Id index = 0; index < arguments.size(); ++index) {
            const auto formal = item->payload[index];
            const auto wanted = contextual ? substitute(formal, bindings) : formal;
            const auto id = analyze_expr(arguments[index],
                                         parameters.empty() || contextual ? wanted : Type::Error);
            const auto &argument = result_.module.expressions[id];
            if (!contextual && !infer(formal, argument.type, bindings)) {
                report(argument.span, "conflicting generic enum payload types");
            }
            require_type(argument.type, substitute(formal, bindings), argument.span,
                         "enum payload type");
            result->operands.push_back(id);
        }
        if (!parameters.empty()) {
            TypeShape shape{.kind = StructuralKind::NominalInstance, .declaration = declaration};
            for (const auto parameter : parameters) {
                if (bindings.at(parameter) == Type::Error) {
                    report(source.span, "cannot infer all generic enum arguments");
                    result->type = Type::Error;
                    return result;
                }
                shape.arguments.push_back(bindings.at(parameter));
            }
            pendingBounds_.push_back({parameters, shape.arguments, source.span, currentUnit_});
            result->type = structural_type(std::move(shape), nominal.name);
        }
        return result;
    }

    std::optional<Type> type_argument(Type type, StructuralKind kind, Id index = 0) const {
        if (const auto *entry = result_.module.types.find(type)) {
            if (entry->shape.kind == kind && index < entry->shape.arguments.size()) {
                return entry->shape.arguments[index];
            }
            return std::nullopt;
        }
        if (kind == StructuralKind::Array && type == Type::IntArray) {
            return Type::Int;
        }
        if (kind == StructuralKind::Map && type == Type::StringIntMap) {
            return index == 0 ? Type::String : Type::Int;
        }
        if (kind == StructuralKind::Set && type == Type::StringSet) {
            return Type::String;
        }
        if (kind == StructuralKind::Option && type == Type::IntOption) {
            return Type::Int;
        }
        if (kind == StructuralKind::Result && type == Type::IntStringResult) {
            return index == 0 ? Type::Int : Type::String;
        }
        if (kind == StructuralKind::Task && type == Type::IntTask) {
            return Type::Int;
        }
        if (kind == StructuralKind::Nullable) {
            return hir::nullable_payload(type);
        }
        return std::nullopt;
    }

    std::optional<Type> semantic_nullable_payload(Type type) const {
        return type_argument(type, StructuralKind::Nullable);
    }

    void analyze_member(const ast::Expr &source, Expr &expression) {
        auto receiver = result_.module.expressions[expression.operands.front()].type;
        if (receiver == Type::Error) {
            return;
        }
        const bool safe = source.kind == ast::ExprKind::SafeMember;
        if (safe) {
            const auto payload = semantic_nullable_payload(receiver);
            if (!payload) {
                report(source.span, "safe member access requires a nullable receiver");
                return;
            }
            receiver = *payload;
        }
        const auto &name = source.token.text;
        const bool array = type_argument(receiver, StructuralKind::Array).has_value();
        if (name == "length" && (array || is_collection(receiver))) {
            expression.kind = array ? ExprKind::ArrayLength : ExprKind::CollectionLength;
            expression.type = Type::Int;
        } else if (const auto field = nominal_field(receiver, source.token)) {
            expression.kind = ExprKind::Field;
            expression.type = field->type;
            expression.text = name;
            expression.target = field->nativeSlot.value_or(0);
        } else if (!analyze_variant_member(receiver, name, expression)) {
            report(source.token.span, "unsupported member '" + name + "'");
        }
        if (safe && expression.type != Type::Error) {
            expression.kind = ExprKind::SafeMember;
            expression.text = name;
            if (semantic_nullable_payload(expression.type)) {
                return;
            }
            if (can_be_nullable(expression.type)) {
                expression.type = structural_type(
                    {.kind = StructuralKind::Nullable, .arguments = {expression.type}});
            } else {
                expression.type = structural_type(
                    {.kind = StructuralKind::Option, .arguments = {expression.type}}, "Option");
            }
        }
    }

    bool analyze_variant_member(Type receiver, std::string_view name, Expr &expression) const {
        const auto option = type_argument(receiver, StructuralKind::Option);
        const auto result = type_argument(receiver, StructuralKind::Result);
        if ((option && name == "isSome") || (result && name == "isOk")) {
            expression.kind = ExprKind::VariantTag;
            expression.type = Type::Bool;
        } else if ((option || result) && name == "value") {
            expression.kind = ExprKind::VariantValue;
            expression.type = option ? *option : *result;
        } else if (result && name == "error") {
            expression.kind = ExprKind::VariantError;
            expression.type = *type_argument(receiver, StructuralKind::Result, 1);
        } else {
            return false;
        }
        return true;
    }

    Id analyze_variant(const ast::Expr &source, Type expected) {
        const auto &name = source.token.text;
        const bool option = name == "Some";
        const bool error = name == "Err";
        const auto kind = option ? StructuralKind::Option : StructuralKind::Result;
        const auto constructor = option  ? ExprKind::MakeSome
                                 : error ? ExprKind::MakeErr
                                         : ExprKind::MakeOk;
        Expr result{.kind = constructor, .type = Type::Error, .span = source.span};
        if (source.operands.size() != 1) {
            report(source.span, "constructor '" + name + "' expects one argument");
            return append(std::move(result));
        }
        const auto payload = type_argument(expected, kind, error ? 1 : 0);
        const auto argument = analyze_expr(source.operands.front(), payload.value_or(Type::Error));
        const auto actual = result_.module.expressions[argument].type;
        if (payload) {
            require_type(actual, *payload, result_.module.expressions[argument].span,
                         "constructor argument type");
            result.type = expected;
        } else if (actual != Type::Error && actual != Type::Unit) {
            if (option) {
                result.type = structural_type({.kind = kind, .arguments = {actual}}, "Option");
            } else {
                result.type = structural_type(
                    {.kind = kind,
                     .arguments = {error ? Type::Int : actual, error ? actual : Type::String}},
                    "Result");
            }
        } else if (actual == Type::Unit) {
            report(source.span, "Unit cannot be used as a variant payload");
        }
        result.operands.push_back(argument);
        return append(std::move(result));
    }

    bool is_collection(Type type) const {
        return type_argument(type, StructuralKind::Map) || type_argument(type, StructuralKind::Set);
    }

    Expr analyze_index(const ast::Expr &source) {
        const auto base = analyze_expr(source.operands[0]);
        const auto baseType = result_.module.expressions[base].type;
        const auto mapKey = type_argument(baseType, StructuralKind::Map);
        const auto arrayElement = type_argument(baseType, StructuralKind::Array);
        const auto expected = mapKey.value_or(arrayElement ? Type::Int : Type::Error);
        const auto key = analyze_expr(source.operands[1], expected);
        const auto &keyExpr = result_.module.expressions[key];
        require_type(keyExpr.type, expected, keyExpr.span,
                     mapKey ? "map index type" : "array index type");
        if (expected == Type::Error && baseType != Type::Error) {
            report(source.span, "indexed value type must be an Array or Map");
        }
        return {.kind = mapKey ? ExprKind::MapLookup : ExprKind::Index,
                .type = mapKey ? *type_argument(baseType, StructuralKind::Map, 1)
                               : arrayElement.value_or(Type::Error),
                .span = source.span,
                .operands = {base, key}};
    }

    Expr analyze_collection_literal(const ast::Expr &source, Type expected) {
        const bool array = source.kind == ast::ExprKind::Array;
        const bool map = source.kind == ast::ExprKind::Map;
        const auto kind = array ? StructuralKind::Array
                          : map ? StructuralKind::Map
                                : StructuralKind::Set;
        const std::string name = array ? "Array" : map ? "Map" : "Set";
        const auto contextual = semantic_nullable_payload(expected).value_or(expected);
        const auto first = type_argument(contextual, kind);
        const auto second = map ? type_argument(contextual, kind, 1) : std::nullopt;
        std::vector<Type> elements{first.value_or(Type::Error)};
        if (map) {
            elements.push_back(second.value_or(Type::Error));
        }
        Expr result{.kind = array ? ExprKind::ArrayLiteral
                            : map ? ExprKind::MapLiteral
                                  : ExprKind::SetLiteral,
                    .type = Type::Error,
                    .span = source.span};
        if (source.operands.empty() && !first) {
            report(source.span, "empty " +
                                    std::string(array ? "array"
                                                : map ? "map"
                                                      : "set") +
                                    " literal requires a " + name + " type context");
            return result;
        }
        for (Id index = 0; index < source.operands.size(); ++index) {
            const auto position = map ? index % 2 : 0;
            const auto value = analyze_expr(source.operands[index], elements[position]);
            const auto &item = result_.module.expressions[value];
            if (item.type == Type::Unit) {
                report(item.span, "Unit cannot be stored in a collection");
            } else if (elements[position] == Type::Error) {
                elements[position] = item.type;
            } else {
                require_type(item.type, elements[position], item.span,
                             array           ? "array element type"
                             : !map          ? "set element type"
                             : position == 0 ? "map key type"
                                             : "map value type");
            }
            result.operands.push_back(value);
        }
        if (std::ranges::find(elements, Type::Error) == elements.end()) {
            result.type = structural_type({.kind = kind, .arguments = std::move(elements)}, name);
        }
        return result;
    }

    bool is_module_receiver(const ast::Expr &base) const {
        if (base.kind != ast::ExprKind::Name ||
            std::ranges::any_of(
                scopes_, [&base](const auto &scope) { return scope.contains(base.token.text); })) {
            return false;
        }
        const auto &bindings = moduleScopes_[currentUnit_].imports;
        const auto entry = bindings.find(base.token.text);
        return entry != bindings.end() && !entry->second.member;
    }

    Expr collection_contains(const ast::Expr &source, Id collection) {
        const auto &callee = input().expressions[source.operands.front()];
        Expr result{.kind = ExprKind::Contains, .type = Type::Error, .span = source.span};
        if (source.operands.size() != 2) {
            report(source.span, "contains expects one argument");
            return result;
        }
        const auto collectionType = result_.module.expressions[collection].type;
        if (!is_collection(collectionType) && collectionType != Type::Error) {
            report(callee.span, "contains requires a Map or Set receiver");
        }
        const auto mapKey = type_argument(collectionType, StructuralKind::Map);
        const auto keyType =
            mapKey ? *mapKey
                   : type_argument(collectionType, StructuralKind::Set).value_or(Type::Error);
        const auto key = analyze_expr(source.operands[1], keyType);
        const auto &keyExpr = result_.module.expressions[key];
        require_type(keyExpr.type, keyType, keyExpr.span, "contains argument type");
        result.operands = {collection, key};
        result.type = Type::Bool;
        return result;
    }

    Expr analyze_coalesce(const ast::Expr &source) {
        const auto left = analyze_expr(source.operands[0]);
        return analyze_coalesce(left, source.operands[1], source.span);
    }

    Expr analyze_coalesce(Id left, ast::ExprId right, SourceSpan span) {
        const auto leftType = result_.module.expressions[left].type;
        const auto payload = semantic_nullable_payload(leftType);
        if (!payload && leftType != Type::Error) {
            report(result_.module.expressions[left].span, "left operand of ?? must be nullable");
        }
        const auto result = payload.value_or(Type::Error);
        const auto fallback = analyze_expr(right, result);
        const auto &fallbackExpr = result_.module.expressions[fallback];
        require_type(fallbackExpr.type, result, fallbackExpr.span, "coalescing fallback type");
        return {
            .kind = ExprKind::Coalesce, .type = result, .span = span, .operands = {left, fallback}};
    }

    Id append_with_context(Expr expression, Type expected) {
        return contextualize(append(std::move(expression)), expected);
    }

    Id contextualize(Id id, Type expected) {
        const auto span = result_.module.expressions[id].span;
        const auto payload = semantic_nullable_payload(expected);
        if (payload) {
            const auto value = coerce_reference(id, *payload);
            if (result_.module.expressions[value].type == *payload) {
                return append({.kind = ExprKind::LiftNullable,
                               .type = expected,
                               .span = span,
                               .operands = {value}});
            }
        }
        return coerce_reference(id, expected);
    }

    Id coerce_reference(Id id, Type expected) {
        const auto actual = result_.module.expressions[id].type;
        if (actual == expected) {
            return id;
        }
        if (const auto *shape = result_.module.types.find(expected);
            shape && shape->shape.kind == StructuralKind::Function &&
            assignable(actual, expected)) {
            return append({.kind = ExprKind::ConvertFunction,
                           .type = expected,
                           .span = result_.module.expressions[id].span,
                           .operands = {id}});
        }
        const auto origin = declaration_id(actual);
        const auto target = declaration_id(expected);
        const auto reference = [&](Id id) {
            const auto &type = result_.module.nominalTypes[id];
            return !type.underlying && type.kind != ast::NominalKind::Enum;
        };
        if ((!origin && !genericBounds_.contains(actual)) || (origin && !reference(*origin)) ||
            !target || !reference(*target) || !assignable(actual, expected)) {
            return id;
        }
        return append({.kind = ExprKind::UpcastReference,
                       .type = expected,
                       .span = result_.module.expressions[id].span,
                       .operands = {id}});
    }

    Id append(Expr expression) {
        expression.source = currentUnit_;
        const auto id = result_.module.expressions.size();
        result_.module.expressions.push_back(std::move(expression));
        return id;
    }

    void set_integer(Expr &expression, std::string digits, bool negative,
                     Type expected = Type::Int) {
        std::erase(digits, '_');
        std::string_view input = digits;
        int base = 10;
        if (input.starts_with("0x")) {
            base = 16;
        } else if (input.starts_with("0o")) {
            base = 8;
        } else if (input.starts_with("0b")) {
            base = 2;
        }
        if (base != 10) {
            input.remove_prefix(2);
        }
        std::uint64_t magnitude{};
        const auto end = input.data() + input.size();
        const auto parsed = std::from_chars(input.data(), end, magnitude, base);
        const auto type = integer_width(expected) == 0 ? Type::Int : expected;
        const auto width = integer_width(type);
        const bool isUnsigned = is_unsigned_integer(type);
        const auto signedMagnitudeLimit = (std::uint64_t{1} << (width - 1)) - !negative;
        const auto unsignedLimit = std::numeric_limits<std::uint64_t>::max() >> (64 - width);
        if (parsed.ec != std::errc{} || parsed.ptr != end ||
            (isUnsigned ? negative || magnitude > unsignedLimit
                        : magnitude > signedMagnitudeLimit)) {
            report(expression.span,
                   std::string(type_name(type)) + " integer literal is out of range");
            return;
        }
        expression.type = type;
        expression.integer =
            std::bit_cast<std::int64_t>(negative ? std::uint64_t{} - magnitude : magnitude);
    }

    void set_float(Expr &expression, std::string digits, Type expected) {
        std::erase(digits, '_');
        const auto end = digits.data() + digits.size();
        const auto type = expected == Type::Float32 ? Type::Float32 : Type::Float64;
        const auto parsed = [&] {
            if (type == Type::Float32) {
                float value{};
                const auto result = std::from_chars(digits.data(), end, value);
                expression.floating = value;
                return result;
            }
            return std::from_chars(digits.data(), end, expression.floating);
        }();
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            report(expression.span,
                   std::string(type_name(type)) + " floating-point literal is out of range");
            return;
        }
        expression.kind = ExprKind::Float;
        expression.type = type;
    }

    bool equatable(Type type, std::map<Type, bool> &layouts, unsigned depth = 0) {
        const auto storage = storage_type(type, result_.module.nominalTypes);
        if (integer_width(storage) != 0 || storage == Type::Float32 || storage == Type::Float64 ||
            storage == Type::Bool || storage == Type::Char || storage == Type::String ||
            (depth != 0 && storage == Type::NullableString)) {
            return true;
        }
        if (depth >= 64) {
            return false;
        }
        const auto [entry, inserted] = layouts.try_emplace(storage, false);
        if (!inserted) {
            return entry->second;
        }
        const auto supported = [&](Type payload) { return equatable(payload, layouts, depth + 1); };
        if (const auto option = hir::option_payload(storage, result_.module.types)) {
            entry->second = supported(*option);
        } else if (const auto value = hir::result_value(storage, result_.module.types)) {
            const auto error = hir::result_error(storage, result_.module.types).value();
            entry->second = supported(*value) && supported(error);
        } else if (const auto cases = match_cases(storage); !cases.empty()) {
            entry->second = std::ranges::all_of(cases, [&](const EnumCase &item) {
                return std::ranges::all_of(item.payload, supported);
            });
        }
        return entry->second;
    }

    void analyze_operator(const ast::Name &token, bool unary, Expr &expression) {
        const auto &op = token.text;
        const bool logical = op == "!" || op == "&&" || op == "||";
        const bool integerOnly = op == "<<" || op == ">>" || op == "&" || op == "|" || op == "^" ||
                                 op == "~" || op == "**";
        const bool equality = op == "==" || op == "!=";
        const bool comparison = equality || op == "<" || op == "<=" || op == ">" || op == ">=";
        expression.kind = unary ? ExprKind::Unary : ExprKind::Binary;
        expression.text = op;

        const auto &left = result_.module.expressions[expression.operands.front()];
        if (left.type == Type::Error) {
            return;
        }
        std::map<Type, bool> equalityLayouts;
        const bool validLeft = logical ? left.type == Type::Bool
                                       : integer_width(left.type) != 0 ||
                                             (!integerOnly && (left.type == Type::Float32 ||
                                                               left.type == Type::Float64)) ||
                                             (comparison && left.type == Type::Char) ||
                                             (equality && equatable(left.type, equalityLayouts));
        if (!validLeft) {
            report(left.span, "operator '" + op + "' does not accept " +
                                  std::string(describe_type(left.type)));
            return;
        }
        if (!unary) {
            const auto &right = result_.module.expressions[expression.operands.back()];
            require_type(right.type, left.type, right.span, "operand type");
        }
        expression.type = logical || comparison ? Type::Bool : left.type;
    }

    void analyze_call(const ast::Expr &source, Expr &expression,
                      const std::optional<Overload> &resolved, bool print) {
        expression.kind = ExprKind::Call;
        if (print) {
            expression.kind = ExprKind::Print;
            expression.type = Type::Unit;
            if (expression.operands.size() != 1) {
                report(source.span, "println expects one argument");
            } else {
                const auto &argument = result_.module.expressions[expression.operands.front()];
                const auto type = argument.type;
                if (type != Type::Error && integer_width(type) == 0 && type != Type::Float32 &&
                    type != Type::Float64 && type != Type::Bool && type != Type::Char &&
                    type != Type::String) {
                    report(argument.span, "println expects a numeric type, Bool, Char or String");
                }
            }
            return;
        }
        if (!resolved) {
            return;
        }
        expression.target = resolved->id;
        expression.typeArguments = resolved->genericArguments;
        const auto &callee = result_.module.functions[expression.target];
        if (callee.foreignC) {
            if (!activeUnsafe_) {
                report(source.span, "C ABI call requires an unsafe block");
            }
            expression.kind = ExprKind::ForeignCall;
        }
        expression.type =
            callee.asynchronous
                ? structural_type({.kind = StructuralKind::Task, .arguments = {resolved->result}},
                                  "Task")
                : resolved->result;
        const auto given = expression.operands.size();
        if (given > callee.params.size() ||
            given < callee.requiredParameters.value_or(callee.params.size())) {
            report(source.span, "incorrect argument count for '" + callee.name + "'");
            return;
        }
        for (Id index = 0; index < given; ++index) {
            const auto &argument = result_.module.expressions[expression.operands[index]];
            require_type(argument.type, resolved->parameters[index], argument.span,
                         "argument type");
        }
    }

    std::span<const Unit> units_;
    std::vector<UnitScope> moduleScopes_;
    std::vector<NominalContract> nominalContracts_;
    NominalContract *activeMemberTypes_{};
    std::optional<Id> activeNominal_;
    bool nominalBasesReady_{};
    Id currentUnit_{};
    Id functionCount_{};
    Result result_;
    std::vector<bool> loopBreaks_;
    std::optional<Id> deferBoundary_;
    Type activeReturnType_{Type::Error};
    bool activeAsync_{};
    bool activeUnsafe_{};
    std::unordered_map<std::string, Id> foreignSymbols_;
    Id nextTypeParameter_{};
    std::unordered_map<const ast::Function *, Id> nativeMethods_;
    std::unordered_map<const ast::Function *, Id> interfaceSlots_;
    std::unordered_map<const ast::Function *, Id> nativeConstructors_;
    std::unordered_map<Id, Id> defaultConstructors_;
    std::unordered_map<Id, Id> fieldInitializers_;
    std::unordered_map<std::string, Type> activeTypeParameters_;
    std::unordered_map<Type, std::vector<Type>> genericBounds_;
    std::vector<const ast::Nominal *> nominalDeclarations_;
    std::vector<std::vector<Type>> nominalGenericParameters_;
    std::vector<std::vector<Type>> nominalBaseTypes_;
    std::vector<BoundUse> pendingBounds_;
    std::vector<std::unordered_map<std::string, Local>> scopes_;
    std::vector<LambdaFrame> lambdaFrames_;
    std::vector<Function> lambdaFunctions_;
};

} // namespace

Result analyze(const ast::Module &module) {
    const Unit unit{module, {}};
    return analyze(std::span(&unit, 1));
}

Result analyze(std::span<const Unit> units) {
    return Analyzer(units).run();
}

} // namespace stalium::semantic
