#include "dump.hpp"
#include "modules.hpp"
#include "native.hpp"

#include "stalium/diagnostics/diagnostic.hpp"
#include "stalium/hir/specialize.hpp"
#include "stalium/lexer/lexer.hpp"
#include "stalium/lexer/token.hpp"
#include "stalium/parser/parser.hpp"
#include "stalium/semantic/analyzer.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr int inputError = 2;
constexpr int compilationError = 1;

void print_lexeme(std::ostream &out, std::string_view lexeme) {
    constexpr std::string_view hex = "0123456789abcdef";
    out << '"';
    for (const auto character : lexeme) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out << '\\' << character;
        } else if (byte < ' ' || byte == 127) {
            out << "\\x" << hex[byte >> 4] << hex[byte & 15];
        } else {
            out << character;
        }
    }
    out << '"';
}

int compile_file(std::string_view command, std::string_view path,
                 const std::optional<std::filesystem::path> &output) {
    const std::filesystem::path inputPath{path};
    std::error_code statusError;
    std::string readError;
    auto sourceFile = stalium::driver::read_source(inputPath, readError);
    if (!sourceFile) {
        std::cerr << "staliumc: " << readError << '\n';
        return inputError;
    }
    const auto &source = *sourceFile;
    const auto result = stalium::lexer::Lexer(source).scan();
    if (command == "tokens") {
        for (const auto &token : result.tokens) {
            const auto position = source.position_at(token.span.start);
            std::cout << position.line << ':' << position.column << " [" << token.span.start << ','
                      << token.span.end << ") " << stalium::lexer::token_kind_name(token.kind)
                      << ' ';
            print_lexeme(std::cout, token.lexeme);
            std::cout << '\n';
        }
    }
    const auto report = [&source](const auto &diagnostics) {
        for (const auto &diagnostic : diagnostics) {
            stalium::diagnostics::DiagnosticRenderer::render(std::cerr, source, diagnostic);
        }
    };
    report(result.diagnostics);
    if (!result.diagnostics.empty() || command == "tokens") {
        return result.diagnostics.empty() ? 0 : compilationError;
    }

    auto parsed = stalium::parser::parse(source, result.tokens);
    if (!parsed.diagnostics.empty() || command == "parse") {
        report(parsed.diagnostics);
        return parsed.diagnostics.empty() ? 0 : compilationError;
    }
    auto program =
        stalium::driver::load_program(inputPath, std::move(*sourceFile), std::move(parsed.module));
    const auto report_program = [&program](const auto &diagnostics) {
        for (const auto &diagnostic : diagnostics) {
            stalium::diagnostics::DiagnosticRenderer::render(
                std::cerr, program.modules.at(diagnostic.source).source, diagnostic);
        }
    };
    if (!program.diagnostics.empty()) {
        report_program(program.diagnostics);
        return compilationError;
    }
    std::vector<stalium::semantic::Unit> units;
    for (const auto &module : program.modules) {
        units.push_back({module.syntax, module.imports});
    }
    auto checked = stalium::semantic::analyze(units);
    if (!checked.diagnostics.empty() || command == "check") {
        report_program(checked.diagnostics);
        return checked.diagnostics.empty() ? 0 : compilationError;
    }
    if (command == "hir") {
        stalium::driver::dump_hir(std::cout, checked.module);
        return 0;
    }
    if (!checked.nativeDiagnostics.empty()) {
        report_program(checked.nativeDiagnostics);
        return compilationError;
    }

    if (const auto diagnostic = stalium::hir::specialize(checked.module)) {
        report_program(std::span{&*diagnostic, 1});
        return compilationError;
    }

    const auto &functions = checked.module.functions;
    const auto &typeTable = checked.module.types;
    std::set<stalium::hir::Type> activeTypes;
    const auto unsupported_type = [&](const auto &self,
                                      stalium::hir::Type type) -> std::string_view {
        const auto storage = stalium::hir::storage_type(type, checked.module.nominalTypes);
        using stalium::hir::StructuralKind;
        if (!activeTypes.insert(storage).second) {
            return {};
        }
        const auto inspect = [&]() -> std::string_view {
            const auto argument = [&](StructuralKind kind, stalium::hir::Id index = 0) {
                return stalium::hir::collection_argument(storage, typeTable, kind, index);
            };
            if (const auto item = argument(StructuralKind::Array)) {
                return *item == stalium::hir::Type::Never ? "Never" : self(self, *item);
            }
            auto key = argument(StructuralKind::Map);
            if (!key) {
                key = argument(StructuralKind::Set);
            }
            if (key) {
                if (!stalium::hir::is_native_collection_key(*key, typeTable,
                                                            checked.module.nominalTypes)) {
                    return typeTable.find(storage)->name;
                }
                const auto value = argument(StructuralKind::Map, 1);
                if (value && *value == stalium::hir::Type::Never) {
                    return "Never";
                }
                return value ? self(self, *value) : std::string_view{};
            }
            if (stalium::hir::is_native_algebraic(storage, typeTable,
                                                  checked.module.nominalTypes)) {
                if (const auto option = stalium::hir::option_payload(storage, typeTable)) {
                    return self(self, *option);
                }
                if (const auto result = stalium::hir::result_value(storage, typeTable)) {
                    if (const auto problem = self(self, *result); !problem.empty()) {
                        return problem;
                    }
                    return self(self, *stalium::hir::result_error(storage, typeTable));
                }
                for (const auto &item :
                     stalium::hir::enum_cases(storage, typeTable, checked.module.nominalTypes)) {
                    for (const auto payload : item.payload) {
                        if (const auto problem = self(self, payload); !problem.empty()) {
                            return problem;
                        }
                    }
                }
                return {};
            }
            if (const auto payload = stalium::hir::native_nullable_payload(
                    storage, typeTable, checked.module.nominalTypes)) {
                return self(self, *payload);
            }
            if (stalium::hir::is_managed_reference(storage, typeTable,
                                                   checked.module.nominalTypes)) {
                return {};
            }
            if (const auto *structural = typeTable.find(storage)) {
                const auto &shape = structural->shape;
                if (shape.kind == stalium::hir::StructuralKind::Task &&
                    self(self, shape.arguments.front()).empty()) {
                    return {};
                }
                if (shape.kind == stalium::hir::StructuralKind::Function &&
                    std::ranges::all_of(shape.arguments, [&](auto argument) {
                        return self(self, argument).empty();
                    })) {
                    return {};
                }
                return structural->name;
            }
            if (const auto nominal = stalium::hir::nominal_id(storage)) {
                return checked.module.nominalTypes.at(*nominal).name;
            }
            return {};
        };
        const auto problem = inspect();
        activeTypes.erase(storage);
        return problem;
    };
    const auto report_unsupported = [&](stalium::hir::Type type, stalium::hir::Id source,
                                        stalium::ast::SourceSpan span) {
        const auto name = unsupported_type(unsupported_type, type);
        if (name.empty()) {
            return false;
        }
        stalium::diagnostics::DiagnosticRenderer::render(
            std::cerr, program.modules.at(source).source,
            {stalium::diagnostics::Severity::Error,
             "native code generation does not support type '" + std::string(name) + "'", span});
        return true;
    };
    for (const auto &expression : checked.module.expressions) {
        if (report_unsupported(expression.type, expression.source, expression.span)) {
            return compilationError;
        }
    }
    for (const auto &nominal : checked.module.nominalTypes) {
        if (!nominal.nativeFields || !nominal.genericParameters.empty()) {
            continue;
        }
        for (const auto &field : *nominal.nativeFields) {
            if (report_unsupported(field.type, nominal.source, {0, 0})) {
                return compilationError;
            }
        }
    }
    for (const auto &function : functions) {
        const auto unsupported = [&](stalium::hir::Type type) {
            return report_unsupported(type, function.source, function.span);
        };
        if (unsupported(function.result) || std::ranges::any_of(function.locals, unsupported) ||
            std::ranges::any_of(function.genericParameters, unsupported)) {
            return compilationError;
        }
    }
    const auto entry = std::ranges::find_if(functions, [](const auto &function) {
        return function.name == "main" && function.source == 0;
    });
    if (entry == functions.end() && command != "mir") {
        stalium::diagnostics::DiagnosticRenderer::render(std::cerr, program.modules.front().source,
                                                         {stalium::diagnostics::Severity::Error,
                                                          "native programs require a main function",
                                                          {0, 0}});
        return compilationError;
    }
    const auto entryId = static_cast<stalium::hir::Id>(entry - functions.begin());
    auto destination = output;
    if (command == "build" && !destination) {
        auto executable = inputPath;
#ifdef _WIN32
        executable.replace_extension(".exe");
#else
        if (executable.has_extension()) {
            executable.replace_extension();
        } else {
            executable += ".out";
        }
#endif
        destination = std::move(executable);
    }
    if (destination && std::ranges::any_of(program.modules, [&](const auto &module) {
            return std::filesystem::equivalent(module.source.path(), *destination, statusError);
        })) {
        std::cerr << "staliumc: output must not overwrite the input source\n";
        return inputError;
    }
    const auto lowered = stalium::mir::lower(std::move(checked.module));
    if (!stalium::mir::verify(lowered)) {
        std::cerr << "staliumc: invalid MIR\n";
        return compilationError;
    }
    if (command == "mir") {
        stalium::driver::dump_mir(std::cout, lowered);
        return 0;
    }
    std::vector<std::reference_wrapper<const stalium::diagnostics::SourceFile>> sources;
    for (const auto &module : program.modules) {
        sources.emplace_back(module.source);
    }
    if (command == "llvm") {
        stalium::codegen::emit_llvm(std::cout, lowered, entryId, sources);
        return 0;
    }
    return stalium::driver::native_compile(lowered, entryId, destination, sources);
}

int run_tests(const std::filesystem::path &path) {
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    std::vector<std::filesystem::path> tests;
    const bool isDirectory = std::filesystem::is_directory(status);
    if (isDirectory) {
        const std::filesystem::recursive_directory_iterator end;
        for (std::filesystem::recursive_directory_iterator entry(path, error);
             !error && entry != end; entry.increment(error)) {
            if (entry->path().filename().string().ends_with(".test.stl") &&
                std::filesystem::is_regular_file(entry->symlink_status(error))) {
                tests.push_back(entry->path());
            }
        }
    } else if (std::filesystem::is_regular_file(status)) {
        tests.push_back(path);
    } else if (!error) {
        error = std::make_error_code(std::errc::invalid_argument);
    }
    if (error) {
        std::cerr << "staliumc: cannot access test path " << path << ": " << error.message()
                  << '\n';
        return inputError;
    }
    if (tests.empty()) {
        std::cerr << "staliumc: no *.test.stl files in " << path << '\n';
        return inputError;
    }

    std::ranges::sort(tests);
    std::size_t passed = 0;
    for (const auto &test : tests) {
        const auto label = isDirectory ? test.lexically_relative(path) : test.filename();
        auto result = compilationError;
        try {
            result = compile_file("run", test.string(), std::nullopt);
        } catch (const std::exception &exception) {
            std::cerr << "staliumc: " << exception.what() << '\n';
        }
        if (result == 0) {
            ++passed;
            std::cout << "PASS " << label.generic_string() << '\n';
        } else {
            std::cout << "FAIL " << label.generic_string() << " (exit " << result << ")\n";
        }
        std::cout << std::flush;
    }
    std::cout << passed << '/' << tests.size() << " tests passed\n";
    return passed == tests.size() ? 0 : compilationError;
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--version") {
            std::cout << "staliumc " STALIUM_VERSION "\n"
                         "language " STALIUM_LANGUAGE_VERSION "\n"
                         "package compatibility " STALIUM_PACKAGE_COMPATIBILITY "\n";
            return 0;
        }
        if (argc >= 3) {
            const std::string_view command{argv[1]};
            if (argc == 3 && command == "test") {
                return run_tests(argv[2]);
            }
            if (argc == 3 && (command == "tokens" || command == "parse" || command == "check" ||
                              command == "build" || command == "run" || command == "hir" ||
                              command == "mir" || command == "llvm")) {
                return compile_file(command, argv[2], std::nullopt);
            }
            if (argc == 5 && command == "build" && std::string_view(argv[3]) == "-o" &&
                std::string_view(argv[4]).size() != 0) {
                return compile_file(command, argv[2], std::filesystem::path(argv[4]));
            }
        }
        std::cerr
            << "usage: staliumc <check|tokens|parse|hir|mir|llvm|build|run> <file.stl> [build: -o "
               "<path>]\n"
               "       staliumc test <file.stl|directory>\n"
               "       staliumc --version\n";
        return inputError;
    } catch (const std::exception &exception) {
        std::cerr << "staliumc: " << exception.what() << '\n';
        return compilationError;
    }
}
