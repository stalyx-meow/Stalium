#include "defer.hpp"

#include <utility>

namespace stalium::hir {
namespace {

class CleanupLowerer {
  public:
    CleanupLowerer(Function &function, std::vector<Expr> &expressions)
        : function_(function), expressions_(expressions) {}

    std::optional<diagnostics::Diagnostic> run() {
        function_.body = lower_block(std::move(function_.body), 0);
        return diagnostic_;
    }

  private:
    std::optional<Id> propagation(Id id) {
        if (const auto entry = propagations_.find(id); entry != propagations_.end()) {
            return entry->second;
        }
        const auto &expr = expressions_[id];
        std::optional<Id> found;
        if (expr.kind == ExprKind::PropagateResult) {
            found = id;
        } else {
            for (const auto operand : expr.operands) {
                if ((found = propagation(operand))) {
                    break;
                }
            }
        }
        propagations_.emplace(id, found);
        return found;
    }

    void check_propagation(std::optional<Id> value) {
        if ((!insideDefer_ && actions_.empty()) || !value) {
            return;
        }
        if (const auto found = propagation(*value)) {
            const auto &expr = expressions_[*found];
            diagnostic_ = {
                diagnostics::Severity::Error,
                "native code generation does not support Result propagation across an active defer",
                expr.span, expr.source};
        }
    }

    void append_actions(std::vector<Stmt> &body, Id floor) const {
        for (auto index = actions_.size(); index > floor; --index) {
            body.push_back(actions_[index - 1]);
        }
    }

    void save_return(Stmt &stmt, std::vector<Stmt> &body) {
        if (!stmt.value || actions_.empty()) {
            return;
        }
        const auto type = expressions_[*stmt.value].type;
        if (type == Type::Unit) {
            body.push_back(
                {.kind = ast::StmtKind::Expression, .span = stmt.span, .value = stmt.value});
            stmt.value.reset();
            return;
        }
        const auto slot = function_.locals.size();
        function_.locals.push_back(type);
        body.push_back(
            {.kind = ast::StmtKind::Bind, .span = stmt.span, .value = stmt.value, .local = slot});
        stmt.value = expressions_.size();
        expressions_.push_back({.kind = ExprKind::Load,
                                .type = type,
                                .span = stmt.span,
                                .target = slot,
                                .source = function_.source});
    }

    std::vector<Stmt> lower_block(std::vector<Stmt> input, Id loopFloor) {
        const auto scopeFloor = actions_.size();
        std::vector<Stmt> body;
        for (auto &stmt : input) {
            if (stmt.kind == ast::StmtKind::Defer) {
                const auto inside = std::exchange(insideDefer_, true);
                if (stmt.value) {
                    check_propagation(stmt.value);
                    stmt.kind = ast::StmtKind::Expression;
                } else {
                    stmt.kind = ast::StmtKind::Block;
                    stmt.body = lower_block(std::move(stmt.body), actions_.size());
                }
                insideDefer_ = inside;
                actions_.push_back(std::move(stmt));
                continue;
            }

            check_propagation(stmt.value);
            check_propagation(stmt.assignmentTarget);
            if (stmt.kind == ast::StmtKind::Return &&
                (!stmt.value || expressions_[*stmt.value].type != Type::Never)) {
                save_return(stmt, body);
                append_actions(body, 0);
            } else if (stmt.kind == ast::StmtKind::Break || stmt.kind == ast::StmtKind::Continue) {
                append_actions(body, loopFloor);
            }

            const bool loop = stmt.kind == ast::StmtKind::While || stmt.kind == ast::StmtKind::Loop;
            if (!stmt.body.empty()) {
                stmt.body = lower_block(std::move(stmt.body), loop ? actions_.size() : loopFloor);
            }
            if (!stmt.alternative.empty()) {
                stmt.alternative = lower_block(std::move(stmt.alternative), loopFloor);
            }
            for (auto &arm : stmt.arms) {
                check_propagation(arm.condition);
                check_propagation(arm.guard);
                arm.body = lower_block(std::move(arm.body), loopFloor);
            }
            body.push_back(std::move(stmt));
        }
        append_actions(body, scopeFloor);
        actions_.resize(scopeFloor);
        return body;
    }

    Function &function_;
    std::vector<Expr> &expressions_;
    std::vector<Stmt> actions_;
    std::map<Id, std::optional<Id>> propagations_;
    std::optional<diagnostics::Diagnostic> diagnostic_;
    bool insideDefer_{};
};

} // namespace

std::optional<diagnostics::Diagnostic> lower_defers(Module &module) {
    for (auto &function : module.functions) {
        if (auto error = CleanupLowerer(function, module.expressions).run()) {
            return error;
        }
    }
    return std::nullopt;
}

} // namespace stalium::hir
