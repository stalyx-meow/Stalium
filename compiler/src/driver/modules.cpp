#include "modules.hpp"

#include "stalium/lexer/lexer.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace stalium::driver {
namespace {

using diagnostics::Severity;
namespace fs = std::filesystem;

std::string dotted_name(std::span<const ast::Name> path) {
    std::string result;
    for (const auto &part : path) {
        if (!result.empty()) {
            result += '.';
        }
        result += part.text;
    }
    return result;
}

class Loader {
  public:
    Loader(const fs::path &entryPath, diagnostics::SourceFile entry, ast::Module syntax) {
        const auto canonical = fs::canonical(entryPath);
        root_ = canonical.parent_path();
        if (syntax.moduleName) {
            const auto &names = syntax.moduleName->path;
            auto component = canonical;
            if (!names.empty() && canonical.stem() == names.back().text) {
                auto count = names.size() - 1;
                component = component.parent_path();
                while (count != 0 && component.filename() == names[count - 1].text) {
                    --count;
                    component = component.parent_path();
                }
                if (count == 0) {
                    root_ = component;
                }
            }
        }
        seen_.emplace(canonical, 0);
        program_.modules.push_back({std::move(entry), std::move(syntax), {}});
    }

    Program load() {
        for (std::size_t id = 0; id < program_.modules.size(); ++id) {
            // Loading another source can reallocate the module vector.
            const auto imports = program_.modules[id].syntax.imports;
            for (const auto &import : imports) {
                if (auto target = resolve(id, import)) {
                    program_.modules[id].imports.push_back(std::move(*target));
                }
            }
        }
        return std::move(program_);
    }

  private:
    void report(std::size_t source, ast::SourceSpan span, std::string message) {
        program_.diagnostics.push_back({Severity::Error, std::move(message), span, source});
    }

    fs::path path_for(std::span<const ast::Name> names) const {
        auto path = root_;
        for (const auto &name : names) {
            path /= name.text;
        }
        path += ".stl";
        return path;
    }

    std::optional<semantic::ImportTarget> resolve(std::size_t source, const ast::Import &import) {
        auto names = std::span(import.path);
        auto path = path_for(names);
        std::optional<ast::Name> member;
        std::error_code status;
        if (!fs::is_regular_file(path, status) && import.members.empty() && names.size() > 1) {
            member = names.back();
            names = names.first(names.size() - 1);
            path = path_for(names);
        }
        auto canonical = fs::canonical(path, status);
        if (status || !fs::is_regular_file(canonical, status)) {
            report(source, import.span, "cannot resolve import '" + dotted_name(import.path) + "'");
            return std::nullopt;
        }
        const auto relative = canonical.lexically_relative(root_);
        if (relative.empty() || *relative.begin() == "..") {
            report(source, import.span, "import escapes the module root");
            return std::nullopt;
        }

        const auto target = load_module(canonical, source, import.span);
        if (!target) {
            return std::nullopt;
        }
        const auto &syntax = program_.modules[*target].syntax;
        if (syntax.moduleName && dotted_name(syntax.moduleName->path) != dotted_name(names)) {
            report(*target, syntax.moduleName->span,
                   "module declaration does not match import path '" + dotted_name(names) + "'");
            return std::nullopt;
        }
        return semantic::ImportTarget{*target, std::move(member)};
    }

    std::optional<std::size_t> load_module(const fs::path &path, std::size_t importer,
                                           ast::SourceSpan span) {
        if (const auto previous = seen_.find(path); previous != seen_.end()) {
            return previous->second;
        }
        if (failed_.contains(path)) {
            return std::nullopt;
        }
        std::string message;
        auto source = read_source(path, message);
        if (!source) {
            report(importer, span, std::move(message));
            failed_.insert(path);
            return std::nullopt;
        }
        const auto id = program_.modules.size();
        auto lexed = lexer::Lexer(*source).scan();
        if (!lexed.diagnostics.empty()) {
            save_bad_module(path, id, std::move(*source), lexed.diagnostics);
            return std::nullopt;
        }
        auto parsed = parser::parse(*source, lexed.tokens);
        if (!parsed.diagnostics.empty()) {
            save_bad_module(path, id, std::move(*source), parsed.diagnostics);
            return std::nullopt;
        }
        seen_.emplace(path, id);
        program_.modules.push_back({std::move(*source), std::move(parsed.module), {}});
        return id;
    }

    void save_bad_module(const fs::path &path, std::size_t id, diagnostics::SourceFile source,
                         const std::vector<diagnostics::Diagnostic> &diagnostics) {
        failed_.insert(path);
        program_.modules.push_back({std::move(source), {}, {}});
        for (const auto &diagnostic : diagnostics) {
            report(id, diagnostic.span, diagnostic.message);
        }
    }

    fs::path root_;
    std::unordered_map<fs::path, std::size_t> seen_;
    std::unordered_set<fs::path> failed_;
    Program program_;
};

} // namespace

std::optional<diagnostics::SourceFile> read_source(const fs::path &path, std::string &error) {
    std::error_code status;
    if (!fs::is_regular_file(path, status)) {
        error = "cannot open " + path.string() + " as a regular source file";
        return std::nullopt;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path.string();
        return std::nullopt;
    }
    std::string text;
    std::array<char, 4096> buffer{};
    do {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        text.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
    } while (file);
    if (file.bad() || !file.eof()) {
        error = "cannot read " + path.string();
        return std::nullopt;
    }
    return diagnostics::SourceFile(path.string(), std::move(text));
}

Program load_program(const fs::path &entryPath, diagnostics::SourceFile entry, ast::Module syntax) {
    return Loader(entryPath, std::move(entry), std::move(syntax)).load();
}

} // namespace stalium::driver
