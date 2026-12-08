# Stalium Language Specification

Version: 1.0 baseline

Status: core design baseline; implementation-level clarifications remain tracked in `OPEN_ISSUES.md`.

## 1. Identity and goals

Stalium is a statically typed general-purpose language targeting systems programming and application development. It combines a modern type system, GC-managed objects, deterministic resource cleanup, structured concurrency, and explicit unsafe/FFI boundaries.

Design principles:
- Static typing and useful compile-time diagnostics.
- Safe-by-default ordinary code.
- GC for managed object memory; deterministic cleanup for external resources.
- Class for reference-oriented objects; Enum for value-oriented algebraic data.
- Interface for behavior abstraction.
- Explicit unsafe operations and C ABI interoperation.
- A single coherent import system.

## 2. Lexical rules

- UTF-8 source files.
- ASCII identifiers in the initial language version; Unicode is supported in string and character content.
- Identifiers are case-sensitive.
- Naming convention: PascalCase for types, camelCase for functions/variables/modules.
- `//` line comments, nested `/* ... */` block comments, `/** ... */` documentation comments.
- Longest-match tokenization for operators.
- Numeric separators `_`; base prefixes `0x`, `0b`, `0o`.
- String literals use double quotes; character literals use single quotes.
- Keywords include `fn`, `async`, `await`, `class`, `interface`, `enum`, `use`, `distinct`, `public`, `private`, `protected`, `static`, `const`, `if`, `else`, `for`, `while`, `loop`, `match`, `return`, `break`, `continue`, `try`, `catch`, `finally`, `throw`, `unsafe`, `extern`, `move`, `defer`, `this`, `super`, `is`, `as`, `module`, `import`, `true`, `false`, `null`, and `None`.
- Semicolons may be omitted for ordinary line-terminated statements; exact newline insertion is a parser conformance rule and must be deterministic.

## 3. Bindings

Local bindings are mutable by default. `const` prevents rebinding. `let` is not a keyword.

Examples:
```stalium
count: Int = 10
count = 11

const label: String = "Stalium"
```

The exact declaration grammar and inference boundaries are specified by the parser and semantic conformance tests.

## 4. Core types

Primitive types:
- `Int`, `Int8`, `Int16`, `Int32`, `Int64`
- `UInt8`, `UInt16`, `UInt32`, `UInt64`
- `Float32`, `Float64`
- `Bool`, `Char`, `String`, `Unit`
- `Never`, the result type of functions that cannot return a value or fall
  through. An unconditional `loop` without a `break` targeting that loop is
  terminal. A `Never` expression can end a statement block or supply the
  operand of `return`. In a conditional it leaves the other branch's type
  intact. `Never` has no storable value.

`Int` width is target/ABI policy and must be resolved before ABI stabilization.

Reference types can use the postfix `?` to admit `null`, as in `String?`.
A reference value can be lifted to its nullable type in an expected-type
context. `null` requires a nullable expected type.

`Option<T>` and `Result<T, E>` are core standard-library algebraic types.
`Some(value)` and `None` are the two `Option` cases. An `Option<String?>`
can represent both `None` and `Some(null)`. `Ok(value)` and `Err(error)` are
the two `Result` cases. Postfix `?` on `Result<T, E>` yields the `T` from
`Ok`, or returns the `Err` immediately. The enclosing function must return
a `Result<U, E>` with the same canonical error type `E`.

## 5. Functions

```stalium
fn add(a: Int, b: Int) -> Int {
    return a + b
}

async fn fetchData() -> Data {
    // implementation
}
```

- `fn` declares functions and methods.
- Default parameters are supported.
- Compile-time overload resolution is supported.
- Lambda syntax: `(x: Int) => x + 1`.
- Expression lambdas capture referenced locals by value at creation. A captured object or collection keeps its reference identity.
- `async fn` produces a task value; task execution/laziness follows DEC-017 baseline.
- `?` is used for Result error propagation, subject to a distinct parser/semantic rule from nullable type suffixes.

## 6. Expressions

Control-flow headers use mandatory parentheses. Write `if (condition)`,
`while (condition)`, `for (item in items)`, or `match (value)`. The same
rule applies to `else if` and to parameterized `catch` clauses. An unconditional
`loop` has no header.

Operator precedence is documented in `SYNTAX.md`. `&&`, `||`, and `??` short-circuit. Comparison chaining such as `a < b < c` is not supported. Ranges use `..` (exclusive end) and `..=` (inclusive end). `?.` is safe member access. `??` is null-coalescing.

`receiver?.member` evaluates its nullable receiver once and accesses the
member only when the receiver is present. A reference member yields its
nullable type, and an already nullable member keeps its type. A value
member yields `Option<T>`, as in `Array<Int>?.length` yielding `Option<Int>`.
An absent receiver yields `null` or `None` according to that result type.

Finite matches accept nested constructor patterns and optional `if (guard)`
clauses after the pattern. A guard can use the arm's bindings. A false guard
continues to the next arm. Unguarded arms determine exhaustiveness.

## 7. Class

- Class is the reference-oriented object declaration model.
- Class instances are managed by the GC.
- Class inheritance is single inheritance.
- Composition is preferred over deep inheritance.
- Class can implement multiple Interfaces.
- Constructor syntax uses `init`.
- Instance methods use `fn`; static members use `static`.
- Public and protected instance calls dispatch dynamically. `super.method()` selects the base implementation directly.
- A derived constructor may start with `super(arguments)`. During base initialization, calls on `this` dispatch within the base being initialized.
- Assignment copies an object reference, not the object body.
- Exact equality, copying, constructor failure, and lifecycle rules are governed by the accepted DEC-015 decisions and implementation tests.

Example:
```stalium
class User {
    name: String

    init(name: String) {
        this.name = name
    }

    fn greeting() -> String {
        return "Hello, " + this.name
    }
}
```

## 8. Enum

Enum is value-semantic and supports associated payloads, automatic representation, explicit integer tags, and safe integer conversion rules.

```stalium
enum Status {
    Ready,
    Running,
    Failed(Int)
}
```

Exact tag layout is compiler/runtime-owned; explicit integer tag range follows the accepted DEC-015-B-2-4 decision.

## 9. Interface

The language keyword and public terminology are `interface`, not `trait`.

- Interface supports inheritance and composition.
- Multiple Interface inheritance is supported.
- Class may implement multiple Interfaces.
- Default methods are supported.
- Conflicting default methods require explicit resolution.
- Static and dynamic dispatch are supported.
- Dynamic Interface Object uses the accepted GC-managed representation.
- Associated types are supported.

## 10. Generics

Generic functions, Class, and Interface are supported. Constraints use Interface bounds, with `+` for multiple constraints.

```stalium
fn identity<T>(value: T) -> T {
    return value
}

fn render<T: Display + Clone>(value: T) {
    // ...
}
```

Variance is checked by the compiler. Runtime representation follows the accepted DEC-015-B-4-3 choice; do not replace it with a new strategy without a decision change.

## 11. Type aliases and distinct types

```stalium
use UserId = Int
use distinct EmailAddress = String
```

`use` creates a type alias. `use distinct` creates a new nominal type identity and disallows unrestricted implicit interchange with the underlying type.

## 12. Access control and attributes

Access levels: `public`, `private`, `protected`. Default visibility, inheritance visibility, and module visibility follow DEC-015-B-6.

Attributes use `@`, e.g. `@repr(C)` and `@derive(...)`. Derivation is constrained by supported traits/interfaces and type shape.

## 13. References and mutability

- Class uses reference semantics.
- `const` prevents rebinding; it does not imply deep immutability or freeze the referenced object.
- Read-only references are distinct from global object immutability.
- The precise aliasing and mutation model follows DEC-015-D-3 and must be represented in the type checker/runtime contract.

## 14. Memory and resource lifecycle

- Managed objects use a tracing, generational GC.
- New generation: copying collector.
- Old generation: concurrent mark-sweep baseline.
- Write barriers are required for generational/concurrent correctness.
- GC roots are precise; compiler/runtime cooperate through stack maps and safepoints.
- External resources use deterministic RAII-style release.
- `defer` runs in LIFO order on normal and supported non-local exits.
- `move` transfers resource ownership; moved-from bindings cannot be used.
- Weak references do not keep targets alive.
- Ordinary managed-object cycles are handled by tracing GC.
- Shared ownership cycles are broken with Weak references.
- Finalizers are restricted and are not a substitute for deterministic cleanup.

## 15. Unsafe and FFI

- Unsafe operations are explicitly marked with `unsafe`.
- Raw pointer types include `RawPtr<T>` and `NonNullRawPtr<T>` as the design baseline.
- Raw pointer dereference requires unsafe context.
- Initial foreign ABI is C ABI.
- C-layout representation uses `@repr(C)` where valid.
- GC-managed Class objects must not be passed as ordinary C-layout structs.
- Safe code must uphold memory and type safety; unsafe blocks carry explicit obligations.

## 16. Concurrency

- Structured concurrency + Async Task + explicit native threads.
- Executor-based task scheduling; work-stealing is the selected design direction.
- Cancellation is cooperative.
- Event loop/reactor provides asynchronous I/O.
- Blocking operations use a dedicated blocking pool.
- Native threads have explicit join handles; detach is explicit.
- Synchronization primitives include Mutex, RwLock, Atomic, Channel, Once.
- Send/Sync-style concurrency safety concepts exist, but the surface syntax must use the language's Interface model consistently.
- GC cooperates with all participating threads through safepoints and root registration.

## 17. Errors

Three-level model:
- `Result<T, E>` for expected recoverable errors.
- Exceptions (`try`, `catch`, `finally`, `throw`) for exceptional runtime control flow.
- Panic for unrecoverable failures.

`?` propagates Result errors. Cleanup runs during supported exits. Exception unwinding must not cross a C ABI boundary.

## 18. Modules and imports

File-level modules. `public` controls exported API.

Supported imports:
```stalium
import app.user.User
import app.user.User as AppUser
import app.network as net
import app.network.{Client, Request as HttpRequest}
```

Do not add a second `from ... import ...` syntax.

## 19. Collection types and literals

- `T[]` is exactly `Array<T>`, including nested arrays.
- `Map<K, V>` uses `{ key: value }` map literals in expression context.
- `Set<T>` uses `Set { value1, value2 }`.
- `mapOf(...)` and `setOf(...)` are helper constructors.
- Empty collection literals require contextual or explicit element/key/value types.
- Map literal vs block ambiguity must be resolved by parser context.

## 20. Standard library groups

Core types, collections, filesystem/I/O, networking/serialization, time/math/random/formatting, concurrency. Detailed signatures and platform support remain an implementation workstream.

## 21. Compatibility

The language design is frozen as a baseline, but ABI, runtime layout, GC implementation, standard-library signatures, and parser corner cases require executable conformance tests. Changes must update the decision register, syntax, tests, and version notes.
