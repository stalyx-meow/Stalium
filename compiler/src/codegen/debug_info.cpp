#include "debug_info.hpp"

#include <filesystem>
#include <ostream>
#include <utility>

namespace stalium::codegen {
namespace {

std::string quote(std::string_view text) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string result{"\""};
    for (const auto character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 32 || byte >= 127 || character == '\\' || character == '"') {
            result += '\\';
            result += hex[byte >> 4];
            result += hex[byte & 15];
        } else {
            result += character;
        }
    }
    return result + '"';
}

std::string ref(hir::Id id) {
    return '!' + std::to_string(id);
}

} // namespace

hir::Id DebugInfo::add(std::string metadata) {
    constexpr hir::Id firstDynamicNode = 4;
    const auto id = firstDynamicNode + nodes_.size();
    nodes_.push_back(std::move(metadata));
    return id;
}

void DebugInfo::begin_function(std::ostream &out, hir::Id id, const hir::Function &function) {
    scope_.reset();
    source_ = function.source;
    if (source_ >= sources_.size()) {
        return;
    }
    const auto &source = sources_[source_].get();
    auto entry = units_.find(source_);
    if (entry == units_.end()) {
        const std::filesystem::path path(source.path());
        const auto file = add("!DIFile(filename: " + quote(path.filename().string()) +
                              ", directory: " + quote(path.parent_path().string()) + ')');
        const auto unit =
            add("distinct !DICompileUnit(language: DW_LANG_C_plus_plus, file: " + ref(file) +
                ", producer: \"staliumc\", isOptimized: false, "
                "runtimeVersion: 0, emissionKind: LineTablesOnly)");
        entry = units_.emplace(source_, Source{file, unit}).first;
    }
    const auto line = std::to_string(source.position_at(function.span.start).line);
    const auto &metadata = entry->second;
    scope_ = add("distinct !DISubprogram(name: " + quote(function.name) + ", linkageName: \"st_fn" +
                 std::to_string(id) + "\", scope: " + ref(metadata.file) + ", file: " +
                 ref(metadata.file) + ", line: " + line + ", type: !3, scopeLine: " + line +
                 ", spFlags: DISPFlagDefinition, unit: " + ref(metadata.unit) + ')');
    out << " !dbg " << ref(*scope_);
}

void DebugInfo::location(std::ostream &out, ast::SourceSpan span) {
    if (!scope_) {
        return;
    }
    const auto position = sources_[source_].get().position_at(span.start);
    const auto key = std::tuple(*scope_, position.line, position.column);
    auto entry = locations_.find(key);
    if (entry == locations_.end()) {
        const auto location =
            add("!DILocation(line: " + std::to_string(position.line) +
                ", column: " + std::to_string(position.column) + ", scope: " + ref(*scope_) + ')');
        entry = locations_.emplace(key, location).first;
    }
    out << ", !dbg " << ref(entry->second);
}

void DebugInfo::emit(std::ostream &out) const {
    if (units_.empty()) {
        return;
    }
    out << "\n!llvm.dbg.cu = !{";
    bool first = true;
    for (const auto &[source, metadata] : units_) {
        out << (first ? "" : ", ") << ref(metadata.unit);
        first = false;
    }
    out << "}\n!llvm.module.flags = !{!0, !1}\n"
           "!0 = !{i32 2, !\"Debug Info Version\", i32 3}\n"
           "!1 = !{i32 2, !\"Dwarf Version\", i32 4}\n"
           "!2 = !{}\n"
           "!3 = !DISubroutineType(types: !2)\n";
    for (hir::Id index = 0; index < nodes_.size(); ++index) {
        out << ref(index + 4) << " = " << nodes_[index] << '\n';
    }
}

} // namespace stalium::codegen
