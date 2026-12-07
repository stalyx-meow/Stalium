# Stalium Roadmap

## M0 — C++ repository and compiler bootstrap
- Verify C++20 compiler, CMake, Ninja, LLVM environment.
- Build the CMake target graph.
- Implement source files, spans, and diagnostics.
- Implement `staliumc tokens` and `staliumc check` incrementally.
Exit: clean CMake configure/build/test on the development host.

## M1 — Lexer
- Identifiers, keywords, punctuation, operators.
- Numeric, string, character, boolean, `None`, and `null` tokens.
- UTF-8 string content and byte-span tracking.
- Nested block comments and doc comments.
- Longest-match operator recognition.
Exit: golden tests cover tokens, malformed literals/comments, and source locations.

## M2 — Parser and AST
- Declarations, blocks, types, expressions, control flow.
- Pratt parser for expressions.
- Recovery at `}`, declaration starts, semicolon, EOF.
- AST snapshots and structural tests.
Exit: all supported examples parse; invalid inputs produce diagnostics without crashes.

## M3 — Name resolution and semantic analysis
- Module/import path model.
- Local scopes and symbol tables.
- Duplicate/unknown name diagnostics.
Exit: semantic positive/negative fixtures pass.

## M4 — Type checker
- Primitive/nominal types, local inference, functions/calls.
- Nullability, Option/Result boundary.
- Arrays, Map, Set.
- Class, Enum, Interface.
- `use` and `use distinct`.
- Generic constraints and variance.
Exit: type conformance suite passes.

## M5 — HIR and MIR
- Typed HIR, syntax desugaring.
- MIR CFG, locals, terminators, verifier.
Exit: deterministic IR dumps.

## M6 — LLVM backend
- Verify LLVM version and C++ API integration.
- Lower a small typed MIR subset.
- Emit object and link executable.
Exit: compile and execute arithmetic, functions, branches, loops.

## M7 — Runtime foundation
- Object header and allocation contract.
- Runtime entry point, panic/error boundary.
- Initial precise root metadata strategy.
Exit: basic managed object allocation; do not enable GC until roots are correct.

## M8 — GC
- Precise roots, stack maps, safepoints.
- Generational collector, write barriers.
- Concurrent old-generation collection only after correctness tests.
Exit: stress tests validate reachability, promotion, barriers, and pointer validity.

## M9 — Language expansion
- Class construction/dispatch.
- Enum payloads and pattern matching.
- Interface dispatch and witness representation.
- Generics and runtime metadata.
- Closures and async lowering.
Exit: each feature has conformance tests.

## M10 — Standard library and tools
- Collections, strings, files, time, math, networking.
- Formatter, LSP, debugger integration, test runner, docs.
- Package manager and incremental build.
Exit: clean-checkout sample project builds and tests.

## Platform order
1. macOS ARM64 development host.
2. Linux x86-64.
3. Windows x86-64.
4. Linux ARM64 and additional LLVM targets.
