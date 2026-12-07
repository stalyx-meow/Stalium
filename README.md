# Stalium

**Stalium — A Modern Systems Programming Language**

Designed by Stalyx.

This is the Codex-ready engineering baseline for Stalium. It includes the language design baseline, C++ compiler/runtime architecture, CMake project scaffold, decision register, roadmap, tasks, acceptance criteria, and project-specific agent skills.

> Status: native compiler for a multi-file Stalium subset on macOS ARM64.

[中文语言手册](docs/LANGUAGE_GUIDE.zh-CN.md)

## Technology baseline

- Compiler implementation: **C++20**
- Build system: **CMake + Ninja**
- Backend: **LLVM**
- Runtime: custom Stalium Runtime, implemented in C++20
- Tests: GoogleTest (installed package or verified 1.17.0 source archive)
- Formatting: clang-format
- Static analysis: clang-tidy
- Initial host: macOS ARM64
- Initial portability targets: Linux x86-64, then Windows x86-64 and other LLVM-supported targets
- Source extension: `.stl` (provisional)
- Compiler command: `staliumc` (provisional)
- Package manager command: `stpm` (provisional)

## Quick start

1. Read `AGENTS.md`.
2. Read `docs/LANGUAGE_SPEC.md`, `docs/DECISIONS.md`, `docs/OPEN_ISSUES.md`, and `docs/COMPILER_ARCHITECTURE.md`.
3. Inspect installed C++ compiler, CMake, Ninja, and LLVM versions.
4. Configure with `cmake --preset dev` after checking the preset/toolchain requirements.
5. Start with the earliest incomplete task in `TASKS.md`.

### Build and run Stalium

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure

build/dev/compiler/staliumc tokens examples/hello.stl
build/dev/compiler/staliumc parse examples/collections.stl
build/dev/compiler/staliumc check examples/hello.stl
build/dev/compiler/staliumc hir examples/hello.stl
build/dev/compiler/staliumc mir examples/hello.stl
build/dev/compiler/staliumc llvm examples/hello.stl
build/dev/compiler/staliumc run examples/hello.stl
build/dev/compiler/staliumc build examples/hello.stl -o build/hello
./build/hello
```

`parse` checks syntax only. `check` also runs name resolution and type checking.
`hir` dumps typed declarations. `mir` dumps verified native control flow.
`llvm` emits LLVM IR with source line metadata. `build`
produces a native executable and defaults to the input name without its
extension (or with `.out` appended for extensionless input). `run` compiles
to a scratch directory and returns the program's exit status. The native
driver uses host clang to compile LLVM IR and link by default. The optional
LLVM 21.1 SDK backend emits the object in process. The front end can build
without the SDK or native driver tool.

Supported source includes functions and recursion, `Int`/`Int64`, `Float64`,
`Bool`, `Char`, literal-backed `String`, and `Unit`. The compiler supports
transparent type aliases, distinct scalars and strings, typed locals, inferred
`const`, assignment, branches,
loops, module imports, nullable references, integer arrays and typed Map and
Set subsets, lazy integer tasks, and `println`. Native builds also support
concrete generic free functions, synchronous free-function values, eligible
managed classes, and algebraic values with supported payload layouts. See the [language guide](docs/LANGUAGE_GUIDE.zh-CN.md)
for usage or [TASKS.md](TASKS.md) for the remaining milestones.
See [CMake notes](cmake/README.md) for dependency setup and release checks, and
[compatibility policy](docs/COMPATIBILITY.md) for language and package versions.
Run `staliumc --version` to see the active compatibility line.

## Decision status

- `CONFIRMED`: explicitly selected or accepted by the user.
- `BASELINE`: previously recorded design direction to preserve.
- `PROPOSED`: recommended engineering choice, not a frozen language guarantee.
- `OPEN`: resolve before the affected feature ships.

Do not silently invent semantics. See `docs/OPEN_ISSUES.md`.
