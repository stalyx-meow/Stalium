# Stalium Compiler Architecture

## Technology baseline

- Implementation: C++20.
- Build: CMake + Ninja.
- Backend: LLVM, isolated behind a backend adapter.
- Tests: GoogleTest.
- Formatting: clang-format.
- Static analysis: clang-tidy.

## Pipeline

`Source -> Lexer -> Parser -> AST -> Name Resolution -> Type Checking -> Typed HIR -> MIR -> LLVM IR -> Object -> Link`

Front-end targets must build without LLVM installed.

## CMake targets

- `stalium_diagnostics`
- `stalium_lexer`
- `stalium_ast`
- `stalium_parser`
- `stalium_semantic`
- `stalium_hir`
- `stalium_mir`
- `stalium_codegen`
- `staliumc`
- `stalium_runtime`

The HIR specialization pass runs for native compilation before MIR lowering.
It reserves one function ID per declaration and concrete argument list before
cloning bodies, so repeated and recursive calls reuse the same ID. A source
diagnostic bounds expanding polymorphic recursion. Default arguments for
synchronous free functions use a typed wrapper per supplied arity. The wrapper
evaluates missing arguments in parameter order and then invokes the full function.

`staliumc hir` exposes typed HIR before specialization. `staliumc mir` exposes
verified basic blocks and terminators. These dumps use module-local IDs and
byte spans. `staliumc llvm` renders the same LLVM IR used by native compilation.
The emitter translates source spans to DWARF line and column metadata for
control flow, stores, and function calls.

## C++ design

- C++20, no compiler extensions by default.
- Public headers under `compiler/include/stalium`.
- Prefer RAII and value semantics.
- Use `std::variant` for closed syntax/IR node alternatives where suitable.
- Use stable numeric IDs for symbols, types, locals, and basic blocks.
- Keep source spans on every user-authored AST node.
- Avoid ownership ambiguity; raw pointers are non-owning only and documented.
- Do not use `shared_ptr` as the managed heap model.

## M0 source and lexer contracts

`SourceFile` owns the path, bytes and line index. Offsets are zero-based byte
offsets, spans are half-open and may be empty at EOF, and diagnostic line and
column numbers are one-based. Columns count bytes. LF, CRLF and CR each mark
one line break. The renderer prints the start location and highlights the
first line of the span.

`Lexer::scan()` returns tokens and diagnostics together. Tokens own their
spellings. Quoted tokens also carry decoded UTF-8 bytes or a single scalar.
Malformed literals produce an invalid token before scanning resumes. A
malformed byte within a skipped comment still produces a diagnostic.
Documentation comments retain full spans in the token stream and are filtered
as trivia when parsing. The stream always ends with EOF. Both M0 CLI commands use the
same scanner. The driver links the lexer and diagnostics, and later pipeline
targets remain separately buildable.

## Native compilation

The parser builds source-spanned declaration, type, statement and expression
nodes. It preserves module, nominal and collection syntax even where native
semantic handling is pending. `staliumc parse` stops at this boundary.
Semantic analysis collects function signatures first, resolves local names
to per-function slot IDs and emits typed HIR with checked argument and
return types. MIR lowers statements to basic blocks with explicit branches,
stores and terminators. It verifies expression references, local stores and
control-flow destinations before LLVM emission. Array iteration is normalized
in HIR to an index-driven loop with an evaluate-once iterable. Native array
literals allocate length-prefixed managed buffers. Maps and Sets call the
typed table ABI with compiler-generated equality functions. Arrays and maps
carry precise reference offsets for their elements and use write barriers.
The LLVM emitter also creates expression-level branches for short-circuit
evaluation. The driver invokes
host clang using argument vectors and stages the executable before publishing
it at the output path.

## LLVM integration

The default driver passes textual IR to host clang. With
`STALIUM_ENABLE_LLVM=ON`, the separate SDK target uses LLVM 21.1 to parse and
verify the same IR, set the host target and data layout, and emit an object
with a native TargetMachine. The driver sends the object and Stalium runtime
archive to clang for linking.

On Windows x64, the external backend passes the `x86_64-pc-windows-msvc`
target to Clang and passes the resulting COFF object and runtime library
to the MSVC-compatible linker selected by CMake. The driver invokes both
with the Win32 process API and publishes the staged PE executable only
after linking succeeds.

LLVM must remain behind a `stalium_llvm_backend` target and backend interface. Front-end libraries must not include LLVM headers.

## HIR and MIR

HIR resolves names, attaches types, makes implicit conversions explicit, and desugars syntax sugar such as `T[]` into `Array<T>`.

MIR is CFG-oriented:
- functions contain basic blocks,
- blocks contain statements and one terminator,
- locals and blocks have stable IDs,
- evaluation order is explicit,
- a verifier checks invariants before code generation.

Do not implement borrow checking or moving-GC relocation as ad-hoc passes.

## Runtime and GC

Runtime is C++20 and exports a narrow ABI for allocation, metadata, panic/error handling, tasks, thread registration, roots, and safepoints.

Moving GC requires compiler-generated root metadata and pointer relocation. Do not ship a moving collector until all roots and derived pointers can be updated correctly. External resources still use deterministic RAII/defer; GC is not a resource-management substitute.


## Compilation units and native context

The driver loads a fixed-root source graph and passes source-indexed units
to semantic analysis. Module scopes are registered before import binding,
which permits cycles without execution-time initialization. Function IDs
span the graph and call lowering uses these IDs. Diagnostics retain the
source unit for per-file rendering.

Generated programs link the v1 runtime context ABI. Container allocations
carry typed tracing offsets. Code generation publishes mutable shadow-stack
roots and reloads managed leaves across safepoints. Task result layouts supply
field offsets for relocation. Worker and native-thread callbacks use scalar
arguments and results at the boundary between isolated contexts.
