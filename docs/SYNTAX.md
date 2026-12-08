# Stalium Syntax Reference

This document is the parser-facing syntax baseline. Where EBNF is incomplete or ambiguous, see `OPEN_ISSUES.md`; do not guess silently.

## Operator precedence (high to low)

| Level | Operators | Associativity |
|---:|---|---|
| 1 | calls, `[]`, `.`, `?.`, postfix `?` | left |
| 2 | unary `! ~ + - * await move` | right |
| 3 | `**` | right |
| 4 | `* / %` | left |
| 5 | `+ -` | left |
| 6 | `<< >>` | left |
| 7 | `< > <= >= is` | non-chainable comparisons |
| 8 | `== !=` | non-chainable comparisons |
| 9 | `&` | left |
| 10 | `^` | left |
| 11 | `\|` | left |
| 12 | `&&` | left |
| 13 | `\|\|` | left |
| 14 | `??` | left |
| 15 | `.. ..=` | non-associative |
| 16 | conditional `?:` | right |

`as Type` binds below exponentiation and above multiplication. Chained
casts are left-associative. Both `as` and `is` accept compound type operands.
In these operands, attach an angle argument list to the type name and a
nullable suffix to the type, as in `value is Array<Int>?`. A space before
the conditional question mark distinguishes it from a nullable suffix or
postfix propagation. Write `isReady ? first : second` or `result?`.
Parentheses can enclose a cast before propagation, as in `(value as T)?`.

Assignment and the compound forms `+=`, `-=`, `*=`, `/=`, `%=`, and
`??=` are statements. The grammar accepts a binding, member, index, or
dereference on the left.

## Type syntax

```stalium
Int
String?
Int[]
Int[][]
Map<String, Int>
Set<Int>
Array<Array<Int>>
(A, B) -> C
async (Request) -> Response
```

`T[]` is syntactic sugar for `Array<T>`. The parser supports nested generic
arguments and postfix array and nullable suffixes. To make a function type
nullable, use parentheses around it, as in `((Int) -> Bool)?`. In type
context, adjacent closing angles are consumed individually.

## Declarations

```stalium
count: Int = 1
const label: String = "hello"

fn add(a: Int, b: Int) -> Int {
    return a + b
}

class Box<T> {
    value: T
    init(value: T) {
        this.value = value
    }
}

interface Display {
    fn display() -> String
}

enum Outcome<T, E> {
    Ok(T),
    Err(E)
}

use Id = Int
use distinct Email = String
```

A file may declare `module app.network`. Class and Interface base type lists
follow a colon. The parser records type arguments and declarations before
name and inheritance checks.

Class and Interface type parameters are invariant by default. Write
`interface Source<out T>` to declare a covariant parameter and
`interface Sink<in T>` to declare a contravariant parameter. The markers
are contextual and precede the parameter name. They can be combined with
bounds, as in `out T: Display`.

An Interface declares an associated type with `use Item` and can add
Interface bounds with `use Item: Display + Clone`. An implementing Class
defines the type with an alias such as `use Item = Message`. Use the
associated name directly in member signatures.

```stalium
interface Source {
    use Item
    fn current() -> Item
}

class Counter : Source {
    use Item = Int
    value: Int

    init(value: Int) { this.value = value }
    fn current() -> Item { return this.value }
}

fn count() -> Int { return Counter(3).current() }
```

`staliumc check` validates the example. Native Class construction and
method calls require object layout and dispatch support.

## Control flow

Parentheses are required around the headers of `if`, `else if`, `while`,
`for`, and `match`. Use `for (item in items)`. An unconditional `loop`
has no header.

```stalium
if (ready) {
    start()
} else {
    stop()
}

for (item in items) {
    process(item)
}

while (running) {
    tick()
}

loop {
    break
}

match (outcome) {
    Ok(value) => consume(value)
    Err(error) => report(error)
}
```

Arms use `pattern => simpleStatement` or `pattern => { statements }`.
An optional `if (condition)` between the pattern and `=>` is a Boolean guard.
The guard can use names bound by the pattern. A false guard advances to the
next arm. A newline or comma can separate arms. For a single-statement arm,
a semicolon also works.

Match subjects are `Bool`, `Option`, `Result`, or a nonempty enum. Use `_` to
discard a value. Enum, `Option` and `Result` cases may be bare or qualified. Constructor arguments
can bind names, discard values with `_`, match compatible literals, or
contain further constructor patterns. Parentheses can group a pattern.
Guarded arms contribute no coverage to exhaustiveness.

```stalium
match (outcome) {
    Ok(Some(value)) if (value > 0) => consume(value)
    Ok(_) => {}
    Err(error) => report(error)
}
```

## Collection literals

```stalium
const values: Int[] = [1, 2, 3]
const lookup: Map<String, Int> = {"one": 1, "two": 2}
const tags: Set<String> = Set {"compiler", "runtime"}
```

Collections allow trailing commas. At the start of a statement, braces delimit
a block. Use parentheses to parse a map literal in that position. Control-flow headers use parentheses, including for collection-valued expressions.

## Async and cleanup

```stalium
async fn main() {
    const task = spawn(load())
    const value = await task
}

fn work() {
    defer release()
    // ...
}
```

A deferred action can also be a block, written `defer { release() }`.
Exception handling uses `try { ... } catch (problem: Error) { ... }`.
A catch-all `catch { ... }` must be the last catch. A `finally { ... }`
block may follow the catches or appear immediately after the try block.
Use `throw expression` to raise an exception.

`unsafe { ... }` marks an unsafe block. Unary `*pointer` parses a raw pointer
dereference and can appear on the left of an assignment.

## Import aliases

```stalium
import app.network as net
import app.user.User as AppUser
import app.network.{Client, Request as HttpRequest}
```

## Parser implementation notes

- Use recursive descent for declarations/statements and Pratt parsing for expressions.
- Longest-match lexing.
- Keep `?` token handling context-aware: nullable type suffix, null-coalescing `??`, and Result propagation postfix.
- Distinguish map literals from blocks using expression context and lookahead; empty `{}` requires type context or explicit constructor.
- Generic `<...>` parsing must avoid confusing type arguments with relational operators.
- Error recovery synchronization: `}`, declaration starters, semicolon, EOF.
