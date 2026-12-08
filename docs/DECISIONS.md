# Stalium Decision Register

This register preserves known accepted outcomes. Historical option letters are not expanded into invented rationales when the original alternatives are unavailable.

Legend:
- **CONFIRMED**: user explicitly selected or accepted.
- **BASELINE**: recorded as an established design direction in prior design work.
- **PROPOSED**: recommended engineering choice; may be revised through implementation evidence.
- **OPEN**: not yet resolved.

## Naming and project
| Item | Status | Decision |
|---|---|---|
| Language name | CONFIRMED | Stalium |
| Brand line | BASELINE | “A modern language for systems and beyond.” |
| Creator credit | PROPOSED | “Designed by Stalyx” |
| Compiler implementation | BASELINE | Rust |
| Backend | BASELINE | LLVM |
| Source extension `.stl` | PROPOSED | Use provisionally; verify naming collision and tooling conventions |
| Compiler command `staliumc` | PROPOSED | Provisional |
| Package manager command `stpm` | PROPOSED | Provisional |

## DEC-015 — Type and object system
| Decision | Status | Recorded outcome |
|---|---|---|
| B-1-7 inheritance/composition | CONFIRMED | User selected option A |
| B-1-8 equality/copy/lifecycle | CONFIRMED | Equality A; copying A; lifecycle B |
| B-2-1 Enum model | CONFIRMED | A |
| B-2-3 Enum equality/copy | CONFIRMED | A |
| B-2-4 Enum representation/conversion | CONFIRMED | Automatic representation, recommended tag layout, safe integer conversion, explicit integer tag range A |
| B-3 terminology | CONFIRMED | Use `interface`, not `trait`, as the language concept/keyword |
| B-3-2 Interface inheritance/composition | CONFIRMED | Inheritance A; multiple-inheritance conflict A; Class implementation A |
| B-3-3 default methods | CONFIRMED | Conflict resolution A; other rules recommended |
| B-3-5 dispatch | CONFIRMED | A |
| B-3-6 Interface Object representation | CONFIRMED | A; other rules recommended |
| B-4-1 generics | CONFIRMED | Static members A; other rules recommended |
| B-4-2 variance | CONFIRMED | A; other rules recommended |
| B-4-3 generic runtime representation | CONFIRMED | C |
| B-5 aliases/distinct | CONFIRMED | `use Name = Type`; `use distinct Name = Type` |
| B-6-1 access levels | CONFIRMED | A |
| B-6-2 default visibility | CONFIRMED | A |
| B-6-3 inheritance access | CONFIRMED | A |
| B-6-4 module access | CONFIRMED | A; remaining rules recommended |
| B-7-1 attributes | CONFIRMED | A |
| B-7-2 derivation | CONFIRMED | A; derive list/remaining rules recommended |
| C-1 inference | CONFIRMED | A |
| C-2 conversions | CONFIRMED | A; conversion categories/safety recommended |
| C-3 type checking/diagnostics | CONFIRMED | A; diagnostics/recovery recommended |
| C-4 recursive types | CONFIRMED | A; type identity/boundaries recommended |
| D-1 references/mutability | CONFIRMED | A; remaining object model recommended |
| D-2 dynamic Interface Object ownership | CONFIRMED | A; consistency rules recommended |
| D-3 mutability/read-only references | CONFIRMED | B; remaining rules recommended |

## DEC-016 — Memory and resource model
| Decision | Status | Recorded outcome |
|---|---|---|
| A-1 memory management | CONFIRMED | A |
| A-2 GC basic strategy | CONFIRMED | A |
| A-3 GC trigger/pause | CONFIRMED | A |
| B-1 young generation | CONFIRMED | A |
| B-2 old generation | CONFIRMED | A |
| B-3 write barrier | CONFIRMED | A |
| C-1 resource release | CONFIRMED | A |
| C-2 defer cleanup | CONFIRMED | A |
| C-3 exception/early-return cleanup | CONFIRMED | A |
| D-1 weak reference syntax | CONFIRMED | A |
| D-2 cycle handling | CONFIRMED | A |
| D-3 finalizer | CONFIRMED | A |
| E-1 unsafe | CONFIRMED | A |
| E-2 raw pointer representation | CONFIRMED | A |
| E-3 FFI | CONFIRMED | A |
| E-4 memory safety guarantees | CONFIRMED | A |

## DEC-017 — Concurrency
| Decision | Status | Recorded outcome |
|---|---|---|
| A-1 base concurrency | CONFIRMED | A |
| A-2 structured task lifecycle | CONFIRMED | A |
| A-3 Async Task execution | CONFIRMED | A |
| A-4 native thread lifecycle | CONFIRMED | A |
| B-1 Executor | CONFIRMED | A |
| B-2 scheduler | CONFIRMED | A |
| B-3 cancellation | CONFIRMED | A |
| B-4 event loop/async I/O | CONFIRMED | A |
| B-5 blocking operations | CONFIRMED | A |
| C–F | BASELINE | User delegated recommendations for parallel execution, data sharing/synchronization, concurrency safety, and GC integration; implementation details need conformance tests. |

## DEC-018–024
- DEC-018 error/exception model: previous design baseline is Result + Exception + Panic; cleanup must occur on supported exits. Full original subdecision text is not included here.
- DEC-019 modules/imports: `import as` is supported for module aliases, member aliases, and grouped imports. Do not add a second `from ... import ...` system.
- DEC-020 standard library: core types, collections, I/O/filesystem, networking/serialization, time/math/random, and concurrency groups are the baseline. User explicitly approved `T[]` for Array, Map literal `{key: value}`, and Set literal `Set { ... }`, plus `mapOf`/`setOf` helpers.
- DEC-021 syntax: lexical rules and syntax baseline were assembled; Pratt expression parsing and recursive-descent declarations are implementation recommendations. The EBNF in `SYNTAX.md` must be validated against parser tests.
- DEC-022 compiler architecture: Rust compiler, AST/HIR/MIR pipeline, LLVM backend, modular crates; treat detailed implementation choices as baseline/proposed as described in architecture docs.
- DEC-023 ABI/build: Native ABI + C ABI, versioned custom name mangling, LLVM/system linker, declarative incremental build, target triple/sysroot, C-ABI plugin boundary. Exact ABI layouts remain open.
- DEC-024 tools: formatter, LSP, debugger, test runner, docs generator, and CLI were recommended but not separately confirmed by a user decision. Treat as planned scope, not frozen language semantics.

## Change control
Any change to a confirmed language decision requires:
1. a new DEC entry,
2. rationale and compatibility impact,
3. updated spec and grammar,
4. positive and negative tests,
5. migration notes if syntax or semantics change.


## DEC-022/023/024 engineering implementation update
| Item | Status | Decision |
|---|---|---|
| Compiler implementation language | CONFIRMED | C++20 (supersedes earlier Rust recommendation) |
| Build system | PROPOSED | CMake + Ninja |
| LLVM backend | BASELINE | LLVM, version to be selected after host/toolchain inspection |
| Runtime implementation language | PROPOSED | C++20 |
| Compiler test framework | PROPOSED | GoogleTest |
| Formatting/static analysis | PROPOSED | clang-format / clang-tidy |
| Developer tooling | PROPOSED | Formatter, LSP, debugger integration, test runner, docs generator, CLI |


## DEC-025 — Native compiler conventions

- The first host is macOS ARM64. `Int` is the canonical signed 64-bit type and
  `Int64` is an alias on that host. Signed integer add, subtract, multiply
  and negation wrap modulo 2⁶⁴. Division truncates toward zero. Division or
  remainder by zero traps. `MIN / -1` wraps to `MIN` and `MIN % -1` is zero.
- Integer literals use decimal, binary (`0b`), octal (`0o`) or hexadecimal
  (`0x`) digits. An underscore must separate two digits of the same part.
  Decimal floats use a fractional part with digits on both sides of the dot,
  an exponent with optional sign and mandatory digits, or both. Tokenization
  leaves `..` and `..=` available after numbers. Signed 64-bit range checking
  occurs when typing integer values.
- A native program has a parameterless `main` returning `Unit` or `Int`.
  `Unit` maps to exit zero. The integer's low 32 bits are passed to the host
  C entry point, and the operating system determines which bits callers see.
- LLVM IR is an internal backend format. The native driver invokes host
  clang on a textual IR file and delegates system linking to clang. Front-end
  targets require no LLVM headers. Internal function names are local to the
  executable. The in-process LLVM API and cross-module ABI remain separate
  milestones.
- `println` writes to standard output and appends one newline. Its initial
  accepted types and string representation are superseded by DEC-026.
- At the statement boundary the parser accepts a semicolon, a line break,
  or the closing brace of the surrounding block. A line break before a
  binary operator ends the current expression in this slice. A return value
  starts on the same line as `return`. An initializer is mandatory for
  local declarations.


## DEC-026 — Quoted values, floating point and native control flow

- Source is UTF-8. `Char` represents one Unicode scalar. Quoted values
  accept escaped quotes and backslash, `\0`, `\n`, `\r`, `\t`, and
  `\u{...}` with one through six hexadecimal digits and a scalar value.
  Documentation comments retain a token and full source span. The parser
  treats them as trivia.
- Native static strings are an internal length-prefixed UTF-8 byte buffer.
  Embedded zeros are preserved in output and bytewise equality. This does not
  freeze a dynamic string or FFI representation.
- Decimal floating-point literals evaluate as IEEE 754 binary64, rounded by
  the front-end's decimal parser. The literal parser rejects out-of-range
  values. Operations use ordinary LLVM floating-point instructions without
  fast-math flags. Comparisons are ordered except `!=`, which is true for
  unordered operands. There is no implicit integer-to-float promotion.
- `println` accepts `Int`, `Float64`, `Bool`, `Char`, and `String`.
  It emits UTF-8 for characters and uses up to 17 significant decimal digits
  for binary64 output via the host C runtime.
- Transparent single-file aliases resolve to the same canonical type as
  their targets and may refer forward. Alias cycles and duplicate type names
  are errors. `break` and `continue` target the innermost loop.


## DEC-027 — M2 declarations, compound types and native arrays

- Type syntax stores spans separately from value expressions. Postfix `T[]`
  normalizes to the same named type shape as `Array<T>`. Postfix `?` wraps
  a nullable type. Parentheses group one type or introduce a function-type
  parameter list. A function type has a mandatory `->` result and may start
  with `async`. The parser splits `>>` and `>=` only when consuming a closing
  type bracket. Shift expressions retain their original tokens.
- `module` takes a dotted name. Imports also take dotted names and may carry
  aliases or grouped members. Nominal declarations accept a colon and a
  comma-separated base list. The class/interface inheritance restrictions
  remain semantic checks. Function declarations may carry attributes,
  modifiers, generic bounds and default arguments. Interface and foreign
  function signatures may omit a body. `extern "C" fn` is the parsed
  foreign signature syntax.
- Braces introduce a block in statement position and a map literal where
  an expression is required. Parentheses put a standalone map expression in
  expression context. Control-flow headers now require parentheses under DEC-029.
  Collection lists allow trailing commas.
- The native `Array<Int>` implementation uses static immutable storage
  for signed integer literal elements with a length header. The reference
  may be copied, passed or returned. An empty literal requires an expected
  `Array<Int>` type. Indexing is zero-based and traps outside the valid
  range. `.length` returns the element count as `Int`. An array `for` loop
  evaluates the iterable once and visits its elements in index order. Its
  loop variable is scoped to the body. This storage scheme
  leaves dynamic collection allocation and mutation to later runtime work.
- `Int` shifts accept a count from 0 through 63. Left shift drops bits beyond
  64 bits, right shift extends the sign bit, and other counts trap.


## DEC-028 — Modules, nullable references and native runtime ABI

- A compilation begins at one entry file. Imported dotted names map to paths
  under its module root. The root is the entry directory, or the path prefix
  inferred from an explicit entry module name matching the entry path.
  Resolution prefers an existing whole-module file before trying its last
  component as a member. Grouped imports specify members of one module.
  Imported sources are cached by canonical path and must stay under the root.
  Explicit dependency module names must match the logical import path.
- Module bindings use the last path component by default and accept aliases.
  Exported functions and transparent type aliases require `public`. Modules
  can be imported cyclically in the current initialization-free subset.
  Duplicate bindings and inaccessible or missing members are checked in the
  importing source. Only entry-unit `main` is the process entry.
- `String?`, `Array<Int>?`, `Map<String, Int>?` and `Set<String>?` use
  nullable native references. Their payload may be lifted to the nullable
  type in an expected-type context. `null` requires such a context. `??`
  evaluates its non-nullable fallback only when necessary. `None` remains
  reserved for Option. Safe member access evaluates the receiver once and
  accesses the member on the present path. A reference member is lifted to
  its nullable type, a nullable member keeps its type, and a value member
  is wrapped in `Option<T>`.
- The v1 internal C ABI allocates a context before invoking the Stalium
  entry point. Generated calls pass it explicitly. Dynamic containers are
  owned by that context until normal exit; no relocation or early collection
  is performed. The native linker links the matching runtime archive.
  Allocation failure and out-of-bounds indexing trap. Static integer arrays
  retain the representation in DEC-027.
- Dynamic native arrays evaluate `Int` element expressions in lexical order.
  `Map<String, Int>` and `Set<String>` are context-owned native containers
  with bytewise UTF-8 keys and immutable public access. Map keys and values
  evaluate left to right; later duplicate keys replace earlier values. Set
  duplicates are eliminated. `.length` and `.contains(key)` are available
  on both. Map indexing traps when a key is missing. Empty literals require
  expected types. Container iteration order and mutation are outside this
  contract.


## DEC-029 — Parenthesized control-flow headers

Conditions in `if`, `else if` and `while` require parentheses, and the complete
binding clause in a `for` loop uses `for (name in expression)`. The same rule
applies to future `match` subjects and parameterized `catch` clauses. An
unconditional `loop` has no header. This supersedes the unparenthesized
examples in the earlier grammar baseline.


## DEC-030 — Native algebraic values and overload resolution

- Plain enums have module-scoped nominal identity. The native tag is a
  signed 64-bit integer. Implicit tags start at zero or one above the
  preceding tag. Duplicate names and tags and overflow are rejected.
  A case is read as `EnumName.Case`, and equality requires matching enum
  identity. User-defined payloads and generic enums remain separate.
- Canonical `Option<T>` and `Result<T, E>` instances are tagged values.
  `Some`, `None`, `Ok` and `Err` are distinct from nullable references.
  The native layouts are `Option<Int>` and `Result<Int, String>`. Checked
  variant projections trap when reading an inactive arm. Postfix `?`
  extracts the successful payload from a `Result<T, E>` or returns its
  error from the function as an `Err` of the enclosing `Result<U, E>`.
  The error types must have the same canonical identity.
- Function overload identity consists of name and canonical parameter
  types. Return type does not distinguish declarations. Selection uses
  argument count and applicability, then prefers a candidate that is no
  worse on every argument and better on at least one. Exact matches beat
  nullable lifts. Context-dependent literals receive the winning parameter
  type. Imports expose only public candidates. Declaration order does not
  break ties.


## DEC-031 — Native distinct types and casts

A distinct declaration has module-scoped type identity, even when two
declarations share a storage representation. It can wrap a storable type,
including an alias or another distinct type. Explicit `as` crosses one
distinct declaration at a time and accepts named type targets. Distinct
values preserve canonical nominal identities during overload resolution.
Same-type equality is available when the underlying value supports
equality. Arithmetic, formatting and other underlying operations require a
conversion. Native emission shares the underlying representation, including
root slots for wrapped managed arrays and nullable arrays.


## DEC-032 — Initial native managed-array and task ABI slice

- Dynamic integer arrays use a separate managed v1 allocation entry.
  Verified MIR determines typed shadow-stack slots for array locals and
  temporaries. Collection occurs before a managed allocation after 32
  successful allocations. Sweeping is nonmoving and single-threaded.
  Compiler-generated normal returns and Result error propagation both
  unregister their frame. Static arrays retain their current layout.
- The first native task form accepts only integer parameters and results.
  Construction captures the already evaluated arguments by value. The
  awaiting thread runs a pending body to completion, with nested await
  permitted, and retains the result for future awaits. This is an
  implementation subset of the structured concurrency design.

## DEC-033 — Finite match statements

The subject is parenthesized and evaluated once. Native matches support
Bool, nonempty enums, Option and Result with supported native layouts.
Constructor patterns recursively test payloads. Payload names are local
to the arm. Nested literals compare with the payload's ordinary equality.
Enum cases may be bare or qualified. An optional `if (condition)` guard
runs after the structural match and all bindings. A false guard advances
to the next arm, and guarded arms contribute no exhaustiveness coverage.

The coverage check specializes prior unguarded rows by constructor and
payload position. It rejects gaps in coverage and arms fully covered by
earlier unguarded arms. Open literal domains require a catch-all payload
pattern wherever the other rows leave a gap. HIR stores short-circuit
structural tests, arm bindings and guards. MIR branches from successful
structural matches to bindings and then guards, in source order.

## DEC-034 — Native integer bitwise operators and exponentiation

The native bitwise operators and exponentiation require Int operands.
Exponentiation associates right to left, below unary operators and above
casts. The result wraps modulo 2^64, exponent zero yields one, and a
negative exponent traps.

## DEC-035 — Native integer range iteration

A direct `for (item in start..end)` or `for (item in start..=end)`
accepts Int bounds, evaluates them once in source order, and iterates in
ascending order. A reversed range is empty. The inclusive form visits
the final value even when it is the maximum Int. Range operators are
non-associative. First-class range values remain open.

## DEC-036 — Checking concrete nominal declarations

Concrete Classes, Interfaces, and payload Enums have module-scoped nominal
identity. A Class may inherit one Class and implement multiple Interfaces.
Interface bases must be Interfaces. The checker diagnoses repeated bases
and inheritance cycles.

Method contracts use the method name and canonical parameter types.
Overrides preserve the return type, async status and static status. Class
methods that satisfy an Interface contract must be visible through it.
Inherited default methods from a shared ancestor count as one provider.
A more specific provider replaces its ancestor. Otherwise a conflicting
default requires an explicit declaration.

The first slice checked declarations and inherited signature contracts.
DEC-039 extends checking to nominal members and calls.

## DEC-037 — Parser boundaries for M2

Assignment is a statement, including the compound forms. A conditional
question mark is separated from its condition. Postfix Result propagation
and a nullable suffix on an expression's type operand are attached.
The operands to `as` and `is` accept compound types. An adjacent, balanced
angle list in a type operand is parsed as generic arguments. Other angle
tokens continue through expression precedence.

Match arms parse patterns directly, including positional and nested
constructor patterns. Pattern validation and destructuring remain part of
semantic analysis. The parser accepts unary `*` as raw pointer dereference.
The unsafe-context and pointer-layout requirements apply at later stages.

## DEC-038 — Generic type checking and callable values

Canonical identity combines a nominal declaration and the canonical identities
of its arguments. Type parameters belong to their declaration, and signatures
are equivalent when they differ only in bound parameter names. Generic calls
infer arguments from supplied values and may use the result context to resolve
remaining arguments. Interface bounds must hold on the selected type arguments.
Overload selection checks bounds before ranking viable candidates. Exact matches
beat implicit conversions. A concrete signature wins an equal conversion
rank over a generic signature. With otherwise equal ranks, a call that uses
fewer defaults wins.

Inheritance substitutes each applied base's arguments into its signatures.
Declarations are invariant by default. An out parameter permits covariant
conversion, and an in parameter permits contravariant conversion. For typed
function values, the result is covariant and inputs are contravariant.
Generic enum constructors infer from payloads or use an expected nominal
application. A nullary variant needs that expected application.

Default expressions are checked in the declaration scope with preceding
parameters in scope. Function values carry a full parameter list. Lambda
expressions and named function references can produce function values. The
native backend currently diagnoses generic functions, function values, and
calls that require default evaluation. Async calls and awaits check the
canonical Task payload, with the native task ABI retaining its Int layout.

## DEC-039 — Associated types and nominal member checking

An Interface declares an associated type with `use Item` and can constrain
it with Interface bounds. A Class provides a definition with
`use Item = Type`, or inherits one from its base Class or Interface.
Associated names are available unqualified in member declarations. A concrete
definition can also be written as `Owner.Item`, including across modules.
The checker substitutes inherited associated types in method parameter and
return types and verifies bounds against the Class's definition.
Conflicting inherited definitions, missing Class definitions, and cyclic
transparent member aliases receive source diagnostics.

The checker validates field initializers, method and constructor bodies,
instance and static field reads and assignments, Class construction, and
instance and static method calls. Explicit private and protected members are
checked against the accessing declaration. Generic methods match
inherited contracts by type parameter position and bounds, and calls
infer type arguments using the ordinary overload rules. Methods on a
generic parameter resolve through its Interface bounds.

Native lowering supports concrete Classes and eligible generic Class
instantiations with explicitly typed instance fields. Field initializers cannot use `this` and run in
declaration order before the constructor body. Each constructor must begin
by assigning every field that lacks an initializer, with one unconditional
assignment per field and no use of `this` on the right-hand sides. Safe access through a nullable
Class reference lifts reference fields to nullable values and wraps scalar
fields in `Option`. General constructor flow analysis and dependent associated
type projections remain open.

Derived constructors may begin with `super(arguments)`. In its absence the
compiler initializes the base through an accessible zero-argument constructor
or the base's implicit constructor. Base initialization finishes before
derived field initializers and the remaining constructor body. While running a
base initializer, `this` dispatches within the base being initialized. A `super`
method call uses the selected base implementation directly. Public and protected
instance calls dispatch using the concrete object's class ID. Omitted arguments
take their defaults from the statically selected declaration before dispatch.
Interface references hold the same managed pointer as the class reference.
Specialization preserves interface method identity across independent interfaces
with matching names. Exact signatures take priority over variance adaptations
for a method inherited through multiple views. Generic class
applications keep their substituted base layouts and participate in dispatch
after specialization.
Unsupported operations receive a source diagnostic before native lowering.

## DEC-040 — Windows x64 native toolchain

On Windows x64, the external Clang backend targets
`x86_64-pc-windows-msvc`. The driver uses the MSVC-compatible linker selected
by CMake and links the COFF object with the runtime library from the same
Stalium build. The linker resolves the Windows SDK and CRT libraries from
the x64 developer environment. The compatibility stdio library provides
the callable `printf` symbol used by generated IR.

`build` defaults to the source path with its extension replaced by `.exe`.
An explicit `-o` path is used as given. The driver stages the executable
before publishing it. `run` executes the staged program and removes the
staging directory afterward. The generated object retains the existing
compiler stack maps and runtime root registration protocol.

## Native closure representation

An expression lambda captures referenced lexical locals by value when the
lambda is evaluated. Assigning a captured local in the enclosing function
later does not change the snapshot. Objects and collections retain their
normal reference semantics, so mutations through aliases remain visible.
Parameters shadow captured names. An inner lambda can capture a value from
any enclosing function or lambda.

A function value carries a code pointer and an optional managed environment.
Free-function references use the same calling convention with an empty
environment. The compiler supplies precise capture offsets for the collector,
including managed leaves of algebraic values and other closure environments.
Sharing a closure copies its code and environment reference. Explicit move
and by-reference capture modes remain open.

## Native collection storage and mutation

Array literals allocate a fresh fixed-length array. An array starts with a
length word and stores contiguous values at the LLVM-computed element stride.
Map and Set entries own copies of typed key and value bytes. Native keys use
value equality on supported scalars, strings, and algebraic payloads. The
runtime invokes compiler-generated equality functions and currently uses a
linear lookup. Repeated keys update the value and repeated Set elements
coalesce. Array and table storage participate in managed collection.
Compiler-generated offset lists identify the managed fields of each element
or map value. Writes register the parent for young-generation tracing.

Indexed Array stores require an in-range index. Indexed Map stores insert or
replace the entry. Compound assignments read before evaluating the right-hand
side and reuse the evaluated receiver and index. An absent entry traps on
that read. `??=` evaluates the fallback only if the indexed value is null.
A constant binding still permits writes through its collection reference.

## DEC-041 — Moving collection and isolated concurrency

Generated programs use mutable root slots and reload relocated references at
safepoints. Young survivors are copied and promoted. Old marking operates on
an immutable graph and root snapshot, and a later safepoint detaches dead
storage for background reclamation. Each runtime context has one mutator.

Task groups run their scope body in the parent context and drain child jobs
on return. Child jobs and native threads run with isolated heaps and only
exchange `Int` arguments and results. Worker entries must be directly supplied
capture-free synchronous callables. Workers steal ready jobs and may help a
joining group. Cancellation is inherited and cooperative. The first async I/O
surface is a blocking-pool regular-file byte read and a timer queue. See
`CONCURRENCY.md`, `MEMORY_MODEL.md`, and `ABI.md` for precise contracts.
