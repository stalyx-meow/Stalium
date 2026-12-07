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

The type checker accepts indexed assignment to arrays and maps using the
collection element or value type for the right-hand side. This includes
compound assignment. A `const` binding prevents rebinding the collection.
The native collection implementations currently provide read-only access,
so `build` and `run` diagnose indexed assignment.

## API policy
Do not expose unreviewed APIs as stable. Each API needs signature, error behavior, ownership/lifetime, thread-safety, platform availability, and tests.
