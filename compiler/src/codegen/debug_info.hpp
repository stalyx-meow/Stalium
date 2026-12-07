#pragma once

#include "stalium/codegen/codegen.hpp"

#include <map>
#include <optional>
#include <string>
#include <tuple>

namespace stalium::codegen {

class DebugInfo {
  public:
    explicit DebugInfo(Sources sources) : sources_(sources) {}

    void begin_function(std::ostream &out, hir::Id id, const hir::Function &function);
    void location(std::ostream &out, ast::SourceSpan span);
    void emit(std::ostream &out) const;

  private:
    hir::Id add(std::string metadata);

    struct Source {
        hir::Id file;
        hir::Id unit;
    };
    Sources sources_;
    std::vector<std::string> nodes_;
    std::map<hir::Id, Source> units_;
    std::map<std::tuple<hir::Id, std::size_t, std::size_t>, hir::Id> locations_;
    std::optional<hir::Id> scope_;
    hir::Id source_{};
};

} // namespace stalium::codegen
