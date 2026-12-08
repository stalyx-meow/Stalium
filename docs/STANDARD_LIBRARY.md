# Stalium Standard Library Baseline

## Core types
`String`, `Array<T>`, `Slice<T>`, `Option<T>`, `Result<T, E>`, numeric primitives, `Bool`, `Char`, `Unit`.

## Collections
`Array<T>`, `List<T>`, `Deque<T>`, `Map<K,V>`, `Set<T>`, `BTreeMap<K,V>`, `BTreeSet<T>`, `Heap<T>`, `Queue<T>`, `Stack<T>`.

## I/O and filesystem
File, Path, directory traversal, metadata, buffered I/O, standard streams, async I/O.

## Network and serialization
HTTP client/server, TCP, UDP, WebSocket, TLS, JSON, binary encoding.

## Time/math/random/format
System time, monotonic clock, Duration, math functions, random generators, secure random API, formatting.

## Concurrency
Task, Thread, Mutex, RwLock, Atomic, Channel, CancellationToken, Once, Shared, Weak.

## Collection syntax
```stalium
const values: Int[] = [1, 2, 3]
const index: Map<String, Int> = {"a": 1}
const unique: Set<Int> = Set {1, 2, 3}
const map = mapOf("a" to 1)
const set = setOf(1, 2, 3)
```

`T[]` is exactly `Array<T>`. Empty literals require contextual type information.

Array indexes have type `Int`. Map indexes use the declared key type `K`, and
the lookup has value type `V`. `.length` has type `Int` on all three collection
types. `.contains(key)` returns `Bool` and takes a key of type `K` for maps or
an element of type `T` for sets. Collection type arguments cannot be `Unit`.

Native arrays and map values accept types with a storable native layout.
Map keys and set elements use value equality for scalars, strings, and
algebraic values with equatable payloads. Class identity and mutable
collections are outside the supported key contract. Tables currently use
linear lookup with a compiler-generated equality function.

Array and Map indexed assignment accepts simple and compound assignment.
Plain Map assignment inserts or replaces the key. Reading or updating an
absent key with a compound assignment traps. Array reads and writes check
bounds. Compound assignment evaluates the receiver and index once and
reads the current value before evaluating the right-hand side. A `const`
binding prevents rebinding and allows mutation through the collection
reference. Array literals create independent, fixed-length arrays.

## Native concurrency and I/O built-ins

`withTaskGroup`, `spawnTask`, `joinTask`, `cancelTasks`, and `isCancelled`
manage scoped jobs. `startThread` and `joinThread` manage explicit isolated
native threads. `asyncReadByte` and `asyncSleep` create lazy `Task<Int>` values,
and `blockOn` waits on such a task from synchronous code. Result codes,
lifetime rules and cross-context argument restrictions are in
[the concurrency model](CONCURRENCY.md).

## API policy
Do not expose unreviewed APIs as stable. Each API needs signature, error behavior, ownership/lifetime, thread-safety, platform availability, and tests.
