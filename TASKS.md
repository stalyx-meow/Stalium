# Stalium Tasks

Statuses: TODO, IN_PROGRESS, BLOCKED, DONE.

## M0 — C++ bootstrap
- [x] ST-001 Inspect clang++/g++ version, CMake, Ninja, LLVM, and host triple.
- [x] ST-002 Verify and repair CMake target graph and presets.
- [x] ST-003 Implement SourceFile, SourcePosition, SourceSpan.
- [x] ST-004 Implement structured diagnostics and source rendering.
- [x] ST-005 Implement token model and `staliumc tokens <file>`.
- [x] ST-006 Implement `staliumc check <file>` lexical validation path.
- [x] ST-007 Establish GoogleTest dependency strategy and initial tests.
- [x] ST-008 Add clang-format configuration and format-check target.
- [x] ST-009 Add clang-tidy target when tool is available.

M0 acceptance evidence is recorded in [PROGRESS.md](PROGRESS.md#validation-evidence).

## M1 — Lexer
- [x] ST-010 Token enum and token spans.
- [x] ST-011 Identifier and keyword recognition.
- [x] ST-012 Longest-match operators.
- [x] ST-013 Numeric literals and separators.
- [x] ST-014 String/character literals and escapes.
- [x] ST-015 Line, nested block, and doc comments.
- [x] ST-016 Lexer golden and malformed-input tests.

M1 lexical conformance is complete. The native compiler implements selected
features in later phases, including transparent aliases from ST-045. See
[PROGRESS.md](PROGRESS.md).

## M2 — Parser
- [x] ST-020 AST definitions.
- [x] ST-021 Type parser including `T[]`, `T?`, generic arguments.
- [x] ST-022 Declaration parser.
- [x] ST-023 Statement/control-flow parser.
- [x] ST-024 Pratt expression parser.
- [x] ST-025 Map/Set/Array literal parsing and ambiguity tests.
- [x] ST-026 Error recovery and parser snapshots.

The M2 syntax baseline passes the parser acceptance suite. It covers
source spans, declarations, compound types, control-flow headers, match
patterns, Pratt precedence, and recovery snapshots. All checked-in
examples pass the parse command. See [PROGRESS.md](PROGRESS.md) for the
three build configurations and [SYNTAX.md](docs/SYNTAX.md) for syntax rules.

## M3 — Semantics
- [x] ST-030 Scope and symbol table.
- [x] ST-031 Module/import resolution including `as`.
- [x] ST-032 Duplicate and unresolved symbol diagnostics.
- [x] ST-033 Function signature validation.

M3 completion covers the implemented native declaration surface. Generic,
nominal and overload semantics remain in M4.

## M4 — Type system
- [x] ST-040 Canonical type representation.
- [x] ST-041 Primitive and nullable types.
- [x] ST-042 Option/Result identities.
- [x] ST-043 Array/Map/Set typing.
- [x] ST-044 Class/Enum/Interface nominal typing.
- [x] ST-045 Type aliases and distinct types.
- [x] ST-046 Generic constraints and variance.
- [x] ST-047 Overload resolution.

M4 type checking covers canonical structural and nominal instances,
fixed-width primitives, nullable references, algebraic values, collections,
nominal members, concrete associated types, aliases, and constrained
generics. User-defined generic parameters and overload resolution are
checked across declarations and calls. Source diagnostics gate operations
whose native layout or lowering is pending. Further work on dependent
associated type projections, additional native layouts, and
constructor initialization guarantees is tracked in the design register.

## M5+ — Backend and runtime
- [x] ST-050 Typed HIR.
- [x] ST-051 MIR CFG and verifier.
- [x] ST-052 LLVM C++ API version/toolchain spike.
- [x] ST-053 Basic code generation and linking.
- [x] ST-054 Runtime ABI and allocation.
- [x] ST-055 GC roots, safepoints, stack maps, write barriers.
- [x] ST-056 Async/task lowering and executor integration.

ST-050 and ST-051 expose deterministic HIR and verified MIR dumps.
Native specialization covers generic free functions, supported generic classes
and methods, synchronous function references, and synchronous function and
method defaults. ST-053 emits DWARF line tables and native layouts for
supported Option, Result, payload Enum and Class values.

ST-055 delivers precise root frames, allocation safepoints, LLVM stack-map
records, and write barriers for managed fields, including nested algebraic
fields in concrete and generic classes. The collector scans registered root
frames and traces compiler-emitted field offsets.

ST-056 delivers lazy native Task<T> layouts and expression-level await
lowering. Each context advances dependencies iteratively. The collector
retains pending arguments, suspended roots, and cached result roots.

The developer tools include HIR, MIR and LLVM IR dumps and a native test
runner that discovers `*.test.stl` files.

### Moving GC and native concurrency

- [x] Young-generation evacuation and precise root and heap reference updates.
- [x] Old-generation snapshot marking and reclamation on a background worker.
- [x] Structured task groups with cooperative cancellation and scoped joins.
- [x] Bounded work-stealing CPU scheduling and joining isolated native threads.
- [x] Lazy regular-file byte reads and timers with separate I/O services.
- [ ] General socket and descriptor readiness, resumable worker callbacks, and shared-heap concurrency.

See [verification and remaining scope](PROGRESS.md#moving-gc-and-native-concurrency).

### Native language expansion

- [x] Typed native storage and GC tracing for general Array, Map and Set layouts.
- [x] Native indexed Array and Map writes, including compound updates.
- [x] Inherited class layouts, base initialization and dynamic method dispatch.
- [x] Interface dispatch, including default bodies and compatible generic views.
- [x] Native closures with managed, by-value capture environments.
- [x] Nested and guarded patterns for finite native matches.

See [validation and remaining scope](PROGRESS.md#native-language-expansion).

## Release gates
- [x] ST-090 Language conformance suite.
- [x] ST-091 Cross-platform CI.
- [x] ST-092 Reproducible clean build.
- [x] ST-093 Versioned language/package compatibility policy.
- [x] ST-094 Windows x64 native executable generation and execution.
- [x] ST-095 Publish tested binary archives for macOS ARM64, Linux x64, and Windows x64.

ST-090 runs the source and native conformance profiles alongside the compiler,
runtime and integration regression suites. ST-092 verifies two independent
Release builds and compares the installed compiler, runtime archive, sample
IR and native executable.
ST-093 specifies language and source package compatibility in
[COMPATIBILITY.md](docs/COMPATIBILITY.md) and reports it through the compiler CLI.

ST-091 first verified native CI on macOS ARM64 and Linux x64 and front-end CI
on Windows x64. ST-094 extended Windows CI to native compilation and execution. [GitHub Actions run 47786042969, attempt 2](https://github.com/stalyx-meow/Stalium/actions/runs/47786042969/attempts/2) passed all three jobs on `c757ff0`.

ST-094 enables native Windows x64 linking, execution, and conformance.
The Windows acceptance test builds from `.stl` and runs the resulting
`.exe` directly. [Windows CI job](https://github.com/stalyx-meow/Stalium/actions/runs/47994600907/job/147234804408)

ST-095 packages the compiler, runtime and a sample program, tests each ZIP
after extraction, and provides public downloads for all three platforms.
[Preview release](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1) · [Packaging CI](https://github.com/stalyx-meow/Stalium/actions/runs/47996631371)
