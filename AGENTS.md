# AGENTS.md — Stalium

## Mission

Build Stalium as a real, testable programming language and toolchain. Read the relevant specification before changing behavior. Deliver small vertical slices, not broad placeholder scaffolding.

## Mandatory startup procedure

1. Inspect repository status and existing files.
2. Inspect `clang++ --version`, `cmake --version`, `ninja --version`, and available LLVM installations/configurations.
3. Read:
   - `docs/LANGUAGE_SPEC.md`
   - `docs/DECISIONS.md`
   - `docs/OPEN_ISSUES.md`
   - `docs/COMPILER_ARCHITECTURE.md`
   - `docs/ACCEPTANCE_CRITERIA.md`
   - `TASKS.md`, `ROADMAP.md`, `PROGRESS.md`
4. Identify the earliest incomplete task unless the user explicitly requests another task.
5. Write a short implementation plan with affected targets, tests, and acceptance criteria.
6. Implement the smallest complete slice.
7. Run relevant build, test, formatting, and static-analysis commands.
8. Update `PROGRESS.md` and `TASKS.md` with actual evidence.
9. Report exact commands and outcomes. Never claim a test passed if it was not run.

## Technology constraints

- Compiler and Runtime implementation language: C++20.
- Build system: CMake; Ninja is the recommended generator.
- Backend: LLVM, behind a narrow backend abstraction.
- Tests: GoogleTest.
- Formatting: clang-format.
- Static analysis: clang-tidy where available.
- Use standard C++20; do not require compiler extensions without documenting them.
- Use RAII, value types, `std::unique_ptr`, `std::shared_ptr` only where semantically appropriate, `std::variant`, `std::optional`, `std::span`, and `std::expected` only if the selected standard/library actually supports it. Do not assume C++23 APIs under C++20.
- Prefer explicit ownership and avoid raw owning pointers.
- Keep LLVM headers out of front-end public interfaces.

## Architecture constraints

- Pipeline: source -> tokens -> AST -> name resolution/type checking -> HIR -> MIR -> LLVM IR -> object/link.
- Front-end targets must build without LLVM installed.
- Keep lexer, parser, diagnostics, semantic analysis, IR, backend, driver, and runtime boundaries explicit.
- Runtime/GC integration must use compiler-generated root metadata and safepoints. Never improvise moving-GC pointer handling.
- Do not couple the front end to LLVM APIs.
- Standard library APIs must be backed by explicit language/runtime contracts.

## Language design constraints

- Public abstraction keyword: `interface`, not `trait`.
- Type aliases: `use Name = Type`.
- Distinct types: `use distinct Name = Type`.
- Array syntax sugar: `T[]` is exactly `Array<T>`.
- Map type: `Map<K, V>`; map literal: `{ key: value }` in expression context.
- Set type: `Set<T>`; set literal: `Set { value1, value2 }`.
- Imports support aliases: `import path as alias`, member aliases, and grouped imports.
- Class supports single class inheritance; Interface supports multiple inheritance; Class may implement multiple Interfaces.
- Class objects use reference semantics and are GC-managed.
- Enum uses value semantics.
- Default local binding is mutable; `const` prevents rebinding. `let` is not a keyword.
- `async fn`, `await`, structured concurrency, tasks, and native threads are part of the design.
- Ordinary safe code must not permit data races or unsafe raw-pointer dereferencing.
- External resources require deterministic cleanup (RAII/defer); GC is not a resource-management substitute.
- `unsafe` and C ABI FFI are explicit boundaries.

## C++ engineering rules

- No exceptions across C ABI boundaries.
- Do not use `std::shared_ptr` as a substitute for the language GC.
- Runtime managed references must use explicit runtime handle/reference types.
- Avoid undefined behavior, unchecked casts, and hidden global state.
- Keep public headers self-contained and compile each header in isolation in tests where practical.
- Use `target_compile_features(... cxx_std_20)` rather than relying only on compiler defaults.
- Prefer target-scoped CMake configuration; avoid global include/link flags.
- Pin dependencies only after checking installed versions and platform compatibility.
- Do not force LLVM dependency on lexer/parser/type-checker targets.
- No TODO-only success paths in code claimed as implemented.
- Preserve source spans through AST/HIR/MIR.
- Add positive and negative tests for every semantic feature.

## Required validation

Run when applicable:
- `cmake --preset dev`
- `cmake --build --preset dev`
- `ctest --preset dev --output-on-failure`
- `cmake --build --preset dev --target format-check`
- `cmake --build --preset dev --target lint`

If a tool is unavailable, report the exact blocker. For LLVM milestones, record LLVM version, target triple, LLVM config path, build commands, and a compiled-and-executed sample.

## Definition of done

A task is done only when implementation exists, tests cover normal and failure paths, docs are updated, acceptance criteria pass, and actual validation results are recorded in `PROGRESS.md`.
