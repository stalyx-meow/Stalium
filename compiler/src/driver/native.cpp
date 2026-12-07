#include "native.hpp"

#include "stalium/codegen/codegen.hpp"

#ifdef STALIUM_USE_LLVM_SDK
#include "stalium/codegen/llvm_backend.hpp"
#include <sstream>
#endif

#include <fstream>
#include <iostream>

#ifdef STALIUM_NATIVE_CLANG
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <spawn.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>

extern char **environ;
#endif

namespace stalium::driver {
namespace {

#ifdef STALIUM_NATIVE_CLANG
class ScratchDirectory {
  public:
    explicit ScratchDirectory(const std::filesystem::path &parent) {
        auto pattern = (std::filesystem::absolute(parent) / ".stalium-XXXXXX").string();
        if (::mkdtemp(pattern.data()) == nullptr) {
            throw std::system_error(errno, std::generic_category(),
                                    "cannot create build directory");
        }
        path_ = pattern;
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

std::filesystem::path runtime_archive() {
    namespace fs = std::filesystem;
#ifdef __APPLE__
    std::uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    std::vector<char> path(size);
    if (_NSGetExecutablePath(path.data(), &size) != 0) {
        throw std::runtime_error("cannot locate the compiler executable");
    }
    const auto directory = fs::canonical(path.data()).parent_path();
#else
    const auto directory = fs::canonical("/proc/self/exe").parent_path();
#endif
    for (const auto sibling : {"lib", "runtime"}) {
        const auto archive = directory.parent_path() / sibling / STALIUM_NATIVE_RUNTIME;
        if (fs::is_regular_file(archive)) {
            return archive;
        }
    }
    throw std::runtime_error("cannot locate the matching Stalium runtime archive");
}

int launch(std::vector<std::string> arguments, char **environment = environ) {
    std::vector<char *> argv;
    for (auto &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t child{};
    const auto error =
        ::posix_spawn(&child, argv.front(), nullptr, nullptr, argv.data(), environment);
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

} // namespace

int native_compile([[maybe_unused]] const mir::Module &module, [[maybe_unused]] hir::Id entry,
                   [[maybe_unused]] const std::optional<std::filesystem::path> &destination,
                   [[maybe_unused]] codegen::Sources sources) {
#ifdef STALIUM_NATIVE_CLANG
    const auto parent = destination ? std::filesystem::absolute(*destination).parent_path()
                                    : std::filesystem::temp_directory_path();
    const ScratchDirectory scratch(parent);
    const auto binary = scratch.path() / "program";
#ifdef STALIUM_USE_LLVM_SDK
    const auto object = scratch.path() / "module.o";
    std::ostringstream ir;
    codegen::emit_llvm(ir, module, entry, sources);
    std::string error;
    if (!codegen::emit_native_object(ir.str(), object, error)) {
        std::cerr << "staliumc: LLVM SDK object emission failed: " << error << '\n';
        return 1;
    }
#else
    const auto ir = scratch.path() / "module.ll";
    const auto object = scratch.path() / "module.o";
    std::ofstream stream(ir);
    codegen::emit_llvm(stream, module, entry, sources);
    stream.close();
    if (!stream) {
        std::cerr << "staliumc: cannot write LLVM IR\n";
        return 1;
    }
    if (launch({STALIUM_NATIVE_CLANG, "-Wno-override-module", "-x", "ir", "-c", ir.string(), "-o",
                object.string()}) != 0) {
        std::cerr << "staliumc: native object emission failed\n";
        return 1;
    }
#endif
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
    if (status != 0) {
        std::cerr << "staliumc: native compilation failed\n";
        return 1;
    }
    if (!destination) {
        return launch({binary.string()});
    }
    std::filesystem::rename(binary, *destination);
    return 0;
#else
    std::cerr << "staliumc: native build and run require a POSIX host and clang\n";
    return 1;
#endif
}

} // namespace stalium::driver
