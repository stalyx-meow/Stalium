#include "variance.hpp"

#include <algorithm>
#include <span>
#include <string_view>

namespace stalium::semantic {
namespace {

enum class Position { Input, Output, Invariant };

Position reversed(Position position) {
    switch (position) {
    case Position::Input:
        return Position::Output;
    case Position::Output:
        return Position::Input;
    case Position::Invariant:
        return Position::Invariant;
    }
    return position;
}

std::string_view label(Position position) {
    switch (position) {
    case Position::Input:
        return "input";
    case Position::Output:
        return "output";
    case Position::Invariant:
        return "invariant";
    }
    return "invariant";
}

Position compose(Position position, ast::Variance variance) {
    switch (variance) {
    case ast::Variance::Invariant:
        return Position::Invariant;
    case ast::Variance::Covariant:
        return position;
    case ast::Variance::Contravariant:
        return reversed(position);
    }
    return Position::Invariant;
}

class PositionChecker {
  public:
    PositionChecker(const ast::Nominal &nominal, std::vector<diagnostics::Diagnostic> &diagnostics,
                    std::size_t source, const VarianceResolver &resolve)
        : nominal_(nominal), diagnostics_(diagnostics), source_(source), resolve_(resolve) {}

    void run() {
        for (const auto &field : nominal_.fields) {
            if (field.type) {
                check(*field.type, field.constant ? Position::Output : Position::Invariant);
            }
        }
        for (const auto &method : nominal_.methods) {
            for (const auto &parameter : method.params) {
                check(parameter.type, Position::Input, method.generics);
            }
            if (method.result) {
                check(*method.result, Position::Output, method.generics);
            }
            for (const auto &generic : method.generics) {
                check_types(generic.bounds, Position::Invariant, method.generics);
            }
        }
        for (const auto &generic : nominal_.generics) {
            check_types(generic.bounds, Position::Invariant);
        }
        for (const auto &associated : nominal_.associatedTypes) {
            check_types(associated.bounds, Position::Invariant);
        }
        for (const auto &alias : nominal_.aliases) {
            check(alias.target, Position::Invariant);
        }
        check_types(nominal_.bases, Position::Output);
    }

  private:
    void check_types(std::span<const ast::TypeSyntax> types, Position position,
                     std::span<const ast::GenericParameter> shadowing = {}) {
        for (const auto &type : types) {
            check(type, position, shadowing);
        }
    }

    void check(const ast::TypeSyntax &type, Position position,
               std::span<const ast::GenericParameter> shadowing = {}) {
        if (type.form == ast::TypeForm::Function) {
            const auto parts = std::span(type.parts);
            if (!parts.empty()) {
                check_types(parts.first(parts.size() - 1), reversed(position), shadowing);
                check(parts.back(), position, shadowing);
            }
            return;
        }
        if (type.form == ast::TypeForm::Nullable) {
            check_types(type.parts, position, shadowing);
            return;
        }
        if (!type.parts.empty()) {
            const auto parameters =
                resolve_ ? resolve_(type.name) : std::span<const ast::GenericParameter>{};
            if (parameters.size() == type.parts.size()) {
                for (std::size_t index = 0; index < parameters.size(); ++index) {
                    check(type.parts.at(index), compose(position, parameters[index].variance),
                          shadowing);
                }
                return;
            }
            // Standard sum types hold immutable payloads.
            const bool sum = type.name.text == "Option" || type.name.text == "Result";
            check_types(type.parts, sum ? position : Position::Invariant, shadowing);
            return;
        }
        const auto named = [&](const auto &parameter) {
            return parameter.name.text == type.name.text;
        };
        if (std::ranges::any_of(shadowing, named)) {
            return;
        }
        const auto parameter = std::ranges::find_if(nominal_.generics, named);
        if (parameter == nominal_.generics.end() ||
            parameter->variance == ast::Variance::Invariant) {
            return;
        }
        const bool covariance = parameter->variance == ast::Variance::Covariant;
        if (position != (covariance ? Position::Output : Position::Input)) {
            diagnostics_.push_back({diagnostics::Severity::Error,
                                    std::string(covariance ? "covariant" : "contravariant") +
                                        " parameter '" + type.name.text + "' cannot occur in an " +
                                        std::string(label(position)) + " position",
                                    type.span, source_});
        }
    }

    const ast::Nominal &nominal_;
    std::vector<diagnostics::Diagnostic> &diagnostics_;
    std::size_t source_;
    const VarianceResolver &resolve_;
};

} // namespace

void validate_variance(const ast::Nominal &nominal,
                       std::vector<diagnostics::Diagnostic> &diagnostics, std::size_t source,
                       const VarianceResolver &resolve) {
    if (std::ranges::any_of(nominal.generics, [](const auto &parameter) {
            return parameter.variance != ast::Variance::Invariant;
        })) {
        PositionChecker(nominal, diagnostics, source, resolve).run();
    }
}

} // namespace stalium::semantic
