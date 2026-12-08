# Stalium

**A modern language for systems and beyond.**

[English](README.md) · [简体中文](README.zh-CN.md) · [English manual](docs/LANGUAGE_GUIDE.md)

Stalium is a statically and strongly typed general-purpose language for systems software and applications. Write source in `.stl` files and use `staliumc` to check, compile, and run it. The current language baseline is **0.1.0**. The compiler and runtime are written in C++20, and the native backend uses LLVM.

**Platforms**　macOS ARM64, Linux x86-64, and Windows x64 support native build and execution. Windows builds use LLVM Clang and the MSVC x64 toolchain. [Release verification](PROGRESS.md) · [Compatibility policy](docs/COMPATIBILITY.md)

### Download Stalium

Download the **0.1.0 preview** for your platform. Each ZIP contains `staliumc`, its matching runtime library, and a sample program. [Release notes and SHA-256 checksums](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1)

Build the current source to try native collections, dynamic dispatch, closures, pattern matching, moving GC, and native concurrency.

| Platform | Download | Native build tools |
| --- | --- | --- |
| macOS ARM64 (Apple Silicon) | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-macos-arm64.zip) | macOS 26 or later and Xcode Command Line Tools |
| Linux x86-64 | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-linux-x64.zip) | Clang and C++ linker libraries. Built on Ubuntu 24.04 |
| Windows x64 | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-windows-x64.zip) | LLVM Clang and the Visual Studio x64 C++ build tools with Windows SDK |

After extracting the ZIP, keep `bin` and `lib` together. Run `./bin/staliumc run examples/hello.stl` on macOS or Linux. On Windows, use `bin\staliumc.exe run examples\hello.stl` from an x64 Native Tools Command Prompt with `clang.exe` on `PATH`.

### Quick start

Build from source with a C++20 compiler, CMake 3.25 or later, and Ninja. Native execution also needs host Clang. [Build and offline dependency instructions](cmake/README.md)

Build from the repository root.

```sh
cmake --preset release
cmake --build --preset release
```

Save as `main.stl`.

```stalium
fn sum(values: Int[]) -> Int {
    total: Int = 0
    for (value in values) {
        total += value
    }
    return total
}

fn main() {
    const values = [10, 20, 12]
    println(sum(values))
}
```

On macOS or Linux, check the file and run it. The program prints `42`.

```sh
build/release/compiler/staliumc check main.stl
build/release/compiler/staliumc run main.stl
```

On Windows x64, use an **x64 Native Tools Command Prompt for VS 2022** with
the C++ build tools, Windows SDK and LLVM Clang installed. Run these commands
from the repository root to build the compiler and run the sample.

```bat
cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON
cmake --build --preset release
build\release\compiler\staliumc.exe build main.stl
main.exe
```

### Implemented

| Area | Available today |
| --- | --- |
| Types and control flow | Primitive types, local inference, `const`, `use` and `use distinct`, nullable references, overloads, default arguments, conditionals, loops, native closures, and exhaustive nested and guarded matching |
| Generics and objects | Generic functions, methods, eligible native generic classes, and payload enums. Classes support construction, inherited field layouts, and dynamic dispatch through class and interface references. The checker validates interface bounds, variance, and associated types |
| Collections and results | Native `Array<T>`, `Map<K, V>`, and `Set<T>` for supported layouts, indexed Array and Map writes, and `Option<T>`, `Result<T, E>`, and `?` propagation |
| Modules | Multi-file compilation, grouped imports, import aliases, and `public` visibility |
| Runtime | Precise generational GC with young-object copying and background old-generation marking and reclamation. Lazy tasks, structured task groups, cooperative cancellation, work-stealing workers, isolated native threads, regular-file byte reads and timers |
| Cleanup and interop | `defer` on normal scope exit, `return`, `break`, and `continue`. Direct calls to linked C ABI functions with supported scalar signatures inside `unsafe` blocks |
| Developer tools | `tokens`, `parse`, `check`, HIR/MIR/LLVM IR dumps, `build`, `run`, `test`, and native source line metadata |

### Planned

| Area | Work remaining |
| --- | --- |
| Runtime and systems | Resumable worker callbacks, transferable values beyond integers, shared-heap synchronization, and socket and descriptor readiness |
| Errors and interop | Exception unwinding, `Result` propagation across active `defer` actions, raw pointers, and broader C ABI types |
| Library and tools | Standard-library modules for files, time, and networking, plus a formatter, LSP, full debugger integration, package management, and incremental builds |
| Platforms | Validation on more targets |

[English manual](docs/LANGUAGE_GUIDE.md) · [Roadmap](ROADMAP.md) · [Open issues](docs/OPEN_ISSUES.md)

### Project links

- [Language specification](docs/LANGUAGE_SPEC.md) · [Syntax](docs/SYNTAX.md)
- [Compiler architecture](docs/COMPILER_ARCHITECTURE.md) · [Task checklist](TASKS.md)
- [Acceptance criteria](docs/ACCEPTANCE_CRITERIA.md) · [CI](https://github.com/stalyx-meow/Stalium/actions)

Designed by Stalyx. Distributed under the [MIT License](https://github.com/stalyx-meow/Stalium/blob/main/LICENSE).
