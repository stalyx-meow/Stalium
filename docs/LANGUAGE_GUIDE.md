# Stalium Manual

[简体中文](LANGUAGE_GUIDE.zh-CN.md) · [Compatibility policy](COMPATIBILITY.md)

This manual covers the Stalium 0.1 compiler, from a first program to modules and native interoperability. Native `build` and `run` are supported on macOS ARM64, Linux x86-64, and Windows x64. On Windows, `staliumc.exe build main.stl` writes `main.exe`. [Windows setup](../cmake/README.md#windows-x64)

| Start here | Language manual | Reference |
| --- | --- | --- |
| [Getting started](#getting-started) | [Values and types](#values-and-types) | [Command-line tools](#command-line-tools) |
| [Your first program](#first-program) | [Functions and control flow](#functions-and-control-flow) | [Built-in API](#built-in-api) |
| [Working with multiple files](#modules) | [Collections and nullability](#collections-and-nullability) | [Implementation status](#implementation-status) |
| | [Classes, enums and interfaces](#nominal-types) | [Specifications and internals](#specifications) |
| | [Errors, cleanup and the C ABI](#errors-and-cleanup) | |
| | [Asynchronous tasks](#asynchronous-tasks) | |

<a id="getting-started"></a>
## Getting started

The 0.1.0 preview includes prebuilt packages for macOS ARM64, Linux x86-64,
and Windows x64. Build the current source to run the native collections,
dynamic dispatch, closures, and pattern matching described in this guide.
[Downloads and checksums](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1) · [Preview source](https://github.com/stalyx-meow/Stalium/tree/v0.1.0-preview.1)

Build from the repository root with a C++20 compiler, CMake 3.25 or later, and Ninja. Native builds use host Clang to compile LLVM IR and link the runtime. Enable the LLVM 21.1 SDK only if you want in-process object emission. CMake fetches the pinned GoogleTest source for the Release preset. [Build and offline dependency instructions](../cmake/README.md)

```sh
cmake --preset release
cmake --build --preset release
ctest --preset release --output-on-failure
cmake --install build/release --prefix "$PWD/build/install"
export PATH="$PWD/build/install/bin:$PATH"
staliumc --version
```

The compiler reports three versions. The compiler and language revisions are `0.1.0`, and the source-package compatibility line is `0.1`. Keep the installed `bin` and `lib` directories together.

<a id="first-program"></a>
## Your first program

Save this as `hello.stl`.

```stalium
fn main() {
    println("Hello, Stalium!")
}
```

```sh
staliumc check hello.stl
staliumc run hello.stl
staliumc build hello.stl -o hello
./hello
```

`check` succeeds silently. Both execution commands print `Hello, Stalium!`. The entry function takes no arguments. A `Unit` result exits successfully, and an `Int` result supplies the process exit status. The host operating system determines how much of the status a caller can observe.

<a id="values-and-types"></a>
## Values and types

Source files are UTF-8. Identifiers are case-sensitive and use ASCII letters, digits, and underscores, with a letter or underscore first. `//` starts a line comment and `/* … */` delimits a nestable block comment. The lexer preserves `/** … */` documentation comments as tokens.

| Type | Example | Behavior |
| --- | --- | --- |
| `Int`, `Int64` | `42`, `0xff`, `1_000` | Signed 64-bit integer on the current native targets |
| `Int8`, `Int16`, `Int32`, `UInt8`, `UInt16`, `UInt32`, `UInt64` | `const n: UInt8 = 255` | Fixed-width integers with contextual literal range checking |
| `Float32`, `Float64` | `6.25`, `1.25e1` | IEEE 754 single and double precision |
| `Bool` | `true`, `false` | Conditions and short-circuit logic |
| `Char` | `'你'`, `'\u{1F642}'` | One Unicode scalar value |
| `String` | `"Stalium"`, `"A\0B"` | UTF-8 byte strings backed by static literals in the native compiler |
| `Unit` | A function with no result annotation | No result payload |
| `Never` | A function that loops forever | No normal return and no storable value |

Numeric literals default to `Int` and `Float64` when the context supplies no more specific type. Integer bases use `0b`, `0o`, and `0x`. Numeric separators go between digits. Strings and characters support `\\`, `\"`, `\'`, `\n`, `\r`, `\t`, `\0`, and `\u{HEX}`.

A typed local such as `total: Int = 0` can be reassigned. `const total = 0` infers the type and prevents rebinding. Locals have block scope. `use Count = Int` gives an existing type another name. `use distinct UserId = Int` introduces a separate type with explicit conversions such as `7 as UserId` and `id as Int`. The native conversion crosses one alias layer at a time for distinct types.

Arithmetic operands use the same numeric type. Fixed-width integer addition, subtraction and multiplication wrap at the type width. Integer division truncates toward zero and traps on a zero divisor. Power `**` associates from right to left. `-2 ** 2` evaluates to `4` because unary negation binds more tightly. `is` performs a type test. For the full precedence table and grammar, see the [syntax reference](SYNTAX.md#operator-precedence-high-to-low).

<a id="functions-and-control-flow"></a>
## Functions and control flow

Functions declare parameter types and optionally a result type. Calls evaluate arguments from left to right. Default parameters follow required ones. When overloads are available, an exact parameter match ranks above nullable lifting. Ambiguous calls receive a diagnostic. Result types alone cannot distinguish overloads.

`if`, `else if`, `while`, `for` and `match` require parenthesized headers. `if` and `while` require `Bool`. `loop` repeats unconditionally. `break` and `continue` affect the innermost loop. Ordinary statements end at a newline, a semicolon, or the closing brace of the block. Start a return expression on the same line as `return`.

```stalium
fn add(value: Int, adjustment: Int = 1) -> Int {
    return value + adjustment
}

fn identity<T>(value: T) -> T { return value }

fn main() {
    const transform: (Int) -> Int = identity
    total: Int = 0
    for (index in 0..=3) {
        total += add(transform(index))
    }
    if (total == 10) {
        println(total)
    }
}
```

This prints `10`. `0..3` visits `0`, `1` and `2`. `0..=3` also visits `3`. Range bounds are evaluated once in source order. The compiler infers the generic argument of `identity` from the expected function type. Ordinary generic calls can infer type arguments from their call arguments. A lambda such as `(value: Int) => value + offset` captures `offset` by value when created. Captured objects and collections retain reference semantics. A closure can be passed to another function or returned. The conditional expression `ready ? first : second` evaluates only the selected operand. Leave whitespace before the conditional `?`. Attach the postfix Result propagation operator directly, as in `operation()?`.

<a id="collections-and-nullability"></a>
## Collections and nullability

`T[]` is an alias for `Array<T>`. Arrays and Map values support types with a native storage layout, including nested collections and managed objects. Map keys and Set elements support scalars, strings, and algebraic values with equatable payloads. Empty literals need a contextual type, such as `const empty: Int[] = []`.

```stalium
fn main() {
    const items: Int[] = [10, 20, 30]
    const prices: Map<String, Int> = {"tea": 3, "coffee": 4}
    const available = Set {"tea", "coffee"}
    const label: String? = null
    println(items[0])
    if (available.contains("tea") && prices.contains("tea")) {
        println(prices["tea"])
    }
    println(label ?? "unnamed")
}
```

The output is `10`, `3`, and `unnamed` on separate lines. An array starts at index zero. `for (item in items)` traverses it in order after evaluating the array expression once. A negative or out-of-range index traps. `items[0] = 4` writes an element. `prices["tea"] += 1` reads and updates an existing entry, and `prices["water"] = 2` inserts a new entry. A Map lookup or compound assignment traps if the key is absent. A `const` collection binding still permits writes through its reference. Repeated Map keys keep the last value, while repeated Set elements collapse to one element. String keys use byte equality.

A nullable reference like `String?` can contain its ordinary value or `null`. Bare `null` needs an expected type. `??` evaluates its fallback only when the left operand is null. `receiver?.member` evaluates the receiver once and skips the member access for a null receiver. A reference member yields a nullable reference, while a value member yields `Option<T>`. For example, `items?.length` on `Int[]?` yields `Option<Int>`.

<a id="nominal-types"></a>
## Classes, enums and interfaces

A class instance is a GC-managed reference. Binding the same instance to two variables gives both variables access to the same fields. An enum is a value that selects a named case, optionally with payloads. An interface expresses a contract checked against the implementing class. A class can inherit one class and implement several interfaces. An interface can inherit multiple interfaces.

```stalium
class Box<T> {
    value: T
    init(value: T) { this.value = value }
    fn read() -> T { return this.value }
}

enum Message<T> { Empty, Data(T) }

fn main() {
    const box = Box(42)
    const message: Message<Int> = Message.Data(box.read())
    match (message) {
        Empty => println("empty"),
        Data(value) => println(value),
    }
}
```

This prints `42`. Native class layouts support concrete classes and eligible generic instantiations. Fields have explicit types. Give each field an initializer or assign it in the constructor before using the object. Derived classes retain the fields of their base. Calls through base-class and interface references select the concrete implementation. Use `super.method()` to call the base implementation directly. A derived constructor can start with `super(arguments)` to initialize the base.

During base initialization, calls on `this` dispatch within the base currently being initialized. Omitted arguments take their defaults from the declaration selected by the receiver's static type, then the call dispatches with those values.

`match` evaluates its subject once. A match over `Bool`, an enum, `Option` or `Result` must cover all cases. Payload names are scoped to the matching arm. Use `_` to ignore a payload or to cover the remaining cases. Constructor payloads accept nested patterns such as `Some(Ok(value))`. A guard such as `Some(value) if (value > 0)` runs after the pattern matches and exposes its bindings. A failed guard continues to the next arm. Only unguarded arms contribute to exhaustiveness.

A bound such as `T: Display + Clone` requires both interfaces. Declaration-site `out T` is covariant and `in T` is contravariant. Unmarked parameters are invariant. An interface can declare `use Item` as an associated type. An implementing class supplies a definition such as `use Item = String`. The checker validates method contracts, visibility and associated types.

The integrated example uses an escaped interface closure, inherited fields, indexed collection writes, and a guarded nested match. Running `build/dev/compiler/staliumc run examples/native_features.stl` prints `57`. [Source](../examples/native_features.stl)

<a id="errors-and-cleanup"></a>
## Errors, cleanup and the C ABI

`Option<T>` models absence with `None` or presence with `Some(value)`. `Result<T, E>` models success with `Ok(value)` and failure with `Err(error)`. Use `match`, `.isSome`, or `.isOk` before reading a payload. Reading `.value` or `.error` from the wrong case traps. A postfix `?` yields the success value or returns the error from the enclosing function. Both Result types must use the same error type.

```stalium
fn read() -> Result<Int, String> { return Ok(40) }
fn compute() -> Result<Int, String> { return Ok(read()? + 2) }

fn main() {
    defer println("done")
    match (compute()) {
        Ok(value) => println(value),
        Err(message) => println(message),
    }
}
```

This prints `42` and then `done`. A `defer` expression or block runs in reverse registration order when its scope exits normally or through `return`, `break`, or `continue`. A return expression is evaluated before cleanup. Result error propagation across an active defer still has native limitations.

The native C ABI accepts direct calls to linked scalar functions from `unsafe` blocks. Supported arguments and results include 32-bit and 64-bit integers and floating-point scalars. A C function may return `Unit`. The platform C signature must match the Stalium declaration.

```stalium
extern "C" fn abs(value: Int32) -> Int32

fn main() {
    unsafe { println(abs(-42)) }
}
```

This prints `42`. Exception unwinding, raw-pointer access and broader FFI types remain in development. [Memory model](MEMORY_MODEL.md) · [ABI](ABI.md)

<a id="modules"></a>
## Working with multiple files

For `import lib.math`, the compiler looks for `lib/math.stl` under the project root. It normally starts with the entry file's directory. If the entry declares a module matching its own path, that declaration determines the project root. Imported declarations need `public` visibility. Only the entry file's `main` is used as the application entry point.

Save this as `lib/math.stl`.

```stalium
module lib.math
public fn twice(value: Int) -> Int { return value * 2 }
```

Save this as `main.stl`.

```stalium
import lib.math.{twice as double}

fn main() {
    println(double(21))
}
```

`staliumc run main.stl` prints `42`. Use `import lib.math as math` to call `math.twice(21)` instead, or `import lib.math.twice` to bind the public member directly. A dependency error reports the dependency's file and its source location.

<a id="asynchronous-tasks"></a>
## Asynchronous tasks

Calling `async fn` creates a lazy `Task<T>`, where `T` is the result type. The call evaluates and stores arguments. The first `await` drives execution, and subsequent awaits read the cached result. An unawaited body has no side effects. `await` belongs inside an asynchronous function and can occur within expressions, including loop conditions and short-circuit branches.

```stalium
async fn increment(value: Int) -> Int { return value + 1 }

async fn main() {
    const pending: Task<Int> = increment(40)
    println(1 + await pending)
}
```

This prints `42`. Each context resumes lazy dependencies iteratively and preserves managed references in pending arguments, suspended frames, and cached results.

`withTaskGroup` opens a scope. `spawnTask(group, entry, argument)` schedules
work on a bounded worker pool, and `joinTask(group, child)` returns an
`Option<Int>`. The scope waits for every child before returning. A child can
check a `cancelTasks(group)` request with `isCancelled()`. `startThread`
creates a dedicated OS thread and `joinThread` retrieves its result. Both
worker and thread entries use directly supplied capture-free `(Int) -> Int`
functions so managed values stay in their own contexts.

Use `await asyncReadByte(path, offset)` for one byte of a regular file or
`await asyncSleep(milliseconds)` for a timer. Reads return `0` through `255`,
or `-1` at EOF. Timers return `0` at expiry. Both use `-2` for invalid input,
failure or cancellation. Synchronous code can wait on `Task<Int>` with
`blockOn(task)`. File reads and timers run on separate services. A CPU worker
awaiting I/O parks until completion or cancellation. [Concurrency model](CONCURRENCY.md) · [Runnable example](../examples/gc_concurrency.stl)

<a id="command-line-tools"></a>
## Command-line tools

| Command | Result |
| --- | --- |
| `staliumc --version` | Compiler release, language revision, and package compatibility line |
| `staliumc tokens file.stl` | Tokens, lexemes and zero-based half-open byte spans |
| `staliumc parse file.stl` | Syntax validation |
| `staliumc check file.stl` | Name resolution and type checking, including imports |
| `staliumc hir file.stl` | Typed high-level IR |
| `staliumc mir file.stl` | Verified mid-level IR with concrete types and basic blocks |
| `staliumc llvm file.stl` | LLVM IR with source line metadata |
| `staliumc build file.stl -o program` | Native executable at the requested path |
| `staliumc run file.stl` | Build in a temporary directory, run, and return the program's exit status |
| `staliumc test path` | Run one file or discover `*.test.stl` recursively, in sorted path order |

Without `-o`, `build` removes the source extension to choose the output name. An extensionless input gets an `.out` suffix. An input or usage error exits with status `2`, while a compile error exits with `1`. Diagnostics report one-based lines and columns, with columns measured in UTF-8 bytes.

<a id="built-in-api"></a>
## Built-in API

These operations are available directly in Stalium source.

| Operation | Result and failure behavior |
| --- | --- |
| `println(value)` | Writes a numeric, Boolean, character, or string value and a newline to standard output |
| `items.length`, `map.length`, `set.length` | `Int` element or entry count |
| `items[index]` | Element at a zero-based `Int` index, or a runtime trap |
| `map[key]` | Value for the key, or a runtime trap when missing |
| `map.contains(key)`, `set.contains(element)` | `Bool` membership test |
| `Some(value)`, `None` | Construct an `Option<T>` |
| `Ok(value)`, `Err(error)` | Construct a `Result<T, E>` |
| `option.isSome`, `result.isOk` | `Bool` discriminant test |
| `option.value`, `result.value`, `result.error` | Active payload, or a runtime trap on the wrong case |

<a id="implementation-status"></a>
## Implementation status

`parse` accepts the widest syntax subset. `check` also verifies types and declarations, including several features that need a native layout or lowering before they can run. Examples in this manual are runnable on the native targets unless marked otherwise.

Planned work includes explicit move and by-reference capture, exception unwinding, broader FFI, more transferable types, resumable worker callbacks, general file and socket APIs, a formatter, LSP and package management. [Roadmap](../ROADMAP.md) · [Open issues](OPEN_ISSUES.md)

<a id="specifications"></a>
## Specifications and internals

- [Language specification](LANGUAGE_SPEC.md) and [grammar and operators](SYNTAX.md)
- [Compatibility policy](COMPATIBILITY.md) and [design decisions](DECISIONS.md)
- [Memory model](MEMORY_MODEL.md), [concurrency](CONCURRENCY.md), and [ABI](ABI.md)
- [Standard-library design](STANDARD_LIBRARY.md)
- [Compiler architecture](COMPILER_ARCHITECTURE.md), [build configuration](../cmake/README.md), and [acceptance criteria](ACCEPTANCE_CRITERIA.md)
