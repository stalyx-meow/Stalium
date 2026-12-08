#include "native.hpp"

#include "stalium/codegen/codegen.hpp"

#ifdef STALIUM_USE_LLVM_SDK
#include "stalium/codegen/llvm_backend.hpp"
#include <sstream>
#endif

#include <fstream>
#include <iostream>

#ifdef STALIUM_NATIVE_CLANG
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <bit>
#include <memory>
#include <random>
#include <windows.h>
#else
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#endif

namespace stalium::driver {
namespace {

#ifdef STALIUM_NATIVE_CLANG
class ScratchDirectory {
  public:
    explicit ScratchDirectory(const std::filesystem::path &parent) {
#ifdef _WIN32
        std::random_device random;
        for (int attempt = 0; attempt < 32; ++attempt) {
            auto candidate = parent / (".stalium-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate)) {
                path_ = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("cannot create a unique build directory");
#else
        auto pattern = (std::filesystem::absolute(parent) / ".stalium-XXXXXX").string();
        if (::mkdtemp(pattern.data()) == nullptr) {
            throw std::system_error(errno, std::generic_category(),
                                    "cannot create build directory");
        }
        path_ = pattern;
#endif
    }

    ScratchDirectory(const ScratchDirectory &) = delete;
    ScratchDirectory &operator=(const ScratchDirectory &) = delete;

    ~ScratchDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    const std::filesystem::path &path() const {
        return path_;
    }

  private:
    std::filesystem::path path_;
};

#ifdef _WIN32
[[noreturn]] void windows_error(const char *message) {
    throw std::system_error(static_cast<int>(::GetLastError()), std::system_category(), message);
}

std::filesystem::path compiler_directory() {
    std::wstring path(260, L'\0');
    for (;;) {
        const auto size =
            ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0) {
            windows_error("cannot locate the compiler executable");
        }
        if (size < path.size()) {
            path.resize(size);
            return std::filesystem::path(path).parent_path();
        }
        path.resize(path.size() * 2);
    }
}
#else
std::filesystem::path compiler_directory() {
#ifdef __APPLE__
    std::uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    std::vector<char> path(size);
    if (_NSGetExecutablePath(path.data(), &size) != 0) {
        throw std::runtime_error("cannot locate the compiler executable");
    }
    return std::filesystem::canonical(path.data()).parent_path();
#else
    return std::filesystem::canonical("/proc/self/exe").parent_path();
#endif
}
#endif

std::filesystem::path runtime_archive() {
    const auto directory = compiler_directory();
    const auto root = directory.parent_path();
    for (const auto sibling : {"lib", "runtime"}) {
        const auto archive = root / sibling / STALIUM_NATIVE_RUNTIME;
        if (std::filesystem::is_regular_file(archive)) {
            return archive;
        }
    }
#ifdef _WIN32
    if (root.filename() == "compiler") {
        const auto archive =
            root.parent_path() / "runtime" / directory.filename() / STALIUM_NATIVE_RUNTIME;
        if (std::filesystem::is_regular_file(archive)) {
            return archive;
        }
    }
#endif
    throw std::runtime_error("cannot locate the matching Stalium runtime archive");
}

#ifdef _WIN32
// CreateProcessW takes a command line. Apply the CRT's quote and backslash rules.
void append_argument(std::wstring &line, std::wstring_view argument) {
    if (!line.empty()) {
        line += L' ';
    }
    line += L'"';
    std::size_t backslashes = 0;
    for (const auto character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        line.append(character == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        line += character;
        backslashes = 0;
    }
    line.append(2 * backslashes, L'\\');
    line += L'"';
}

std::filesystem::path executable_path(const std::filesystem::path &command) {
    if (command.has_parent_path()) {
        return command;
    }
    const auto size = ::GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (size != 0) {
        std::wstring searchPath(size, L'\0');
        const auto length = ::GetEnvironmentVariableW(L"PATH", searchPath.data(), size);
        if (length != 0 && length < size) {
            std::wstring result(32768, L'\0');
            const auto found =
                ::SearchPathW(searchPath.c_str(), command.c_str(), nullptr,
                              static_cast<DWORD>(result.size()), result.data(), nullptr);
            if (found != 0 && found < result.size()) {
                result.resize(found);
                return std::filesystem::path(result);
            }
        }
    }
    throw std::runtime_error(
        "cannot find " + command.string() +
        " on PATH; use an MSVC x64 developer prompt with LLVM Clang installed");
}

int launch(const std::vector<std::filesystem::path> &arguments) {
    const auto executable = executable_path(arguments.front());
    std::wstring line;
    for (const auto &argument : arguments) {
        append_argument(line, argument.native());
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION child{};
    if (!::CreateProcessW(executable.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr,
                          nullptr, &startup, &child)) {
        const auto error = ::GetLastError();
        throw std::system_error(static_cast<int>(error), std::system_category(),
                                "cannot launch " + arguments.front().string());
    }
    const std::unique_ptr<void, decltype(&::CloseHandle)> process(child.hProcess, ::CloseHandle);
    const std::unique_ptr<void, decltype(&::CloseHandle)> thread(child.hThread, ::CloseHandle);
    if (::WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0) {
        windows_error("cannot wait for child");
    }
    DWORD status{};
    if (!::GetExitCodeProcess(process.get(), &status)) {
        windows_error("cannot read child exit status");
    }
    return std::bit_cast<int>(status);
}
#else
int launch(std::vector<std::string> arguments, char **environment = environ) {
    std::vector<char *> argv;
    for (auto &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t child{};
    const auto error =
        ::posix_spawnp(&child, argv.front(), nullptr, nullptr, argv.data(), environment);
    if (error != 0) {
        throw std::system_error(error, std::generic_category(),
                                "cannot launch " + arguments.front());
    }

    int status{};
    while (::waitpid(child, &status, 0) == -1) {
        if (errno != EINTR) {
            throw std::system_error(errno, std::generic_category(), "cannot wait for child");
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1;
}
#endif
#endif

} // namespace

int native_compile([[maybe_unused]] const mir::Module &module, [[maybe_unused]] hir::Id entry,
                   [[maybe_unused]] const std::optional<std::filesystem::path> &destination,
                   [[maybe_unused]] codegen::Sources sources) {
#ifdef STALIUM_NATIVE_CLANG
    const auto parent = destination ? std::filesystem::absolute(*destination).parent_path()
                                    : std::filesystem::temp_directory_path();
    const ScratchDirectory scratch(parent);
#ifdef _WIN32
    const auto binary = scratch.path() / "program.exe";
    const auto object = scratch.path() / "module.obj";
#else
    const auto binary = scratch.path() / "program";
    const auto object = scratch.path() / "module.o";
#endif
#ifdef STALIUM_USE_LLVM_SDK
    std::ostringstream ir;
    codegen::emit_llvm(ir, module, entry, sources);
    std::string error;
    if (!codegen::emit_native_object(ir.str(), object, error)) {
        std::cerr << "staliumc: LLVM SDK object emission failed: " << error << '\n';
        return 1;
    }
#else
    const auto ir = scratch.path() / "module.ll";
    std::ofstream stream(ir);
    codegen::emit_llvm(stream, module, entry, sources);
    stream.close();
    if (!stream) {
        std::cerr << "staliumc: cannot write LLVM IR\n";
        return 1;
    }
#ifdef _WIN32
    const auto emitted = launch({STALIUM_NATIVE_CLANG, "--target=x86_64-pc-windows-msvc",
                                 "-Wno-override-module", "-x", "ir", "-c", ir, "-o", object});
#else
    const auto emitted = launch({STALIUM_NATIVE_CLANG, "-Wno-override-module", "-x", "ir", "-c",
                                 ir.string(), "-o", object.string()});
#endif
    if (emitted != 0) {
        std::cerr << "staliumc: native object emission failed\n";
        return 1;
    }
#endif
#ifdef _WIN32
    // Textual IR calls printf directly. The UCRT headers normally inline this entry point.
    const auto status = launch({STALIUM_NATIVE_LINKER, "/nologo", "/machine:x64",
                                "/subsystem:console", L"/out:" + binary.native(), object,
                                runtime_archive(), "legacy_stdio_definitions.lib"});
#else
    std::vector<std::string> link{STALIUM_NATIVE_CLANG,
                                  "--driver-mode=g++",
                                  object.string(),
                                  runtime_archive().string(),
                                  "-o",
                                  binary.string()};
#ifdef __APPLE__
    // Keep object names useful in the debug map while removing scratch paths and timestamps.
    link.insert(link.end(), {"-Xlinker", "-oso_prefix", "-Xlinker", scratch.path().string() + '/'});
    char zeroArchiveDate[] = "ZERO_AR_DATE=1";
    std::vector<char *> linkEnvironment{zeroArchiveDate};
    for (auto entry = environ; *entry; ++entry) {
        if (!std::string_view(*entry).starts_with("ZERO_AR_DATE=")) {
            linkEnvironment.push_back(*entry);
        }
    }
    linkEnvironment.push_back(nullptr);
    const auto status = launch(std::move(link), linkEnvironment.data());
#else
#ifdef __linux__
    // LLVM stack maps use absolute code addresses. Avoid text relocations in ELF PIEs.
    link.emplace_back("-no-pie");
#endif
    const auto status = launch(std::move(link));
#endif
#endif
    if (status != 0) {
        std::cerr << "staliumc: native compilation failed\n";
        return 1;
    }
    if (!destination) {
#ifdef _WIN32
        return launch({binary});
#else
        return launch({binary.string()});
#endif
    }
    std::filesystem::rename(binary, *destination);
    return 0;
#else
    std::cerr << "staliumc: native build and run require a supported host toolchain; "
                 "configure with STALIUM_REQUIRE_NATIVE=ON for details\n";
    return 1;
#endif
}

} // namespace stalium::driver
