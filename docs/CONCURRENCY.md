# Stalium Concurrency Model

## Design baseline

- Structured concurrency.
- Async Task abstraction.
- Explicit native threads.
- Executor-based scheduling with work-stealing direction.
- Cooperative cancellation.
- Event-loop/reactor async I/O.
- Dedicated blocking pool.
- Mutex, RwLock, Atomic, Channel, Once.
- GC integration through thread registration, safepoints, and precise roots.

## Invariants

1. Parent task scope owns child task lifetime.
2. Scope exit waits for children or cancels them according to failure/cancellation policy.
3. Cancellation is cooperative; never asynchronously kill arbitrary code.
4. Blocking operations must not stall the async executor's worker pool.
5. Safe code must not permit data races.
6. References live across `await` must remain valid and visible to GC.
7. Thread shutdown and executor shutdown must be deterministic.

## Surface terminology

The language keyword is `interface`. Do not introduce `trait` as a second user-facing abstraction. If Send/Sync capabilities are represented by built-in Interfaces, document their compiler treatment.

## Open implementation details

Task start semantics, spawn APIs, task groups, panic propagation, scheduler fairness, channel backpressure, atomic memory ordering, and executor shutdown are tracked for implementation-time specification.


## Native task lowering

An `async fn` creates a lazy `Task<T>` for its declared result type. Native
functions, methods and function values support parameters and results with
native layouts, including managed references and algebraic values. A call
copies arguments into the task frame. The first `await` runs the task and
later awaits reuse its result. An unawaited task has no body side effects.

MIR splits suspension from expression evaluation. Values evaluated before
an `await` live in task-frame locals. Short-circuit operators, coalescing and
conditional expressions preserve their branch behavior. Each context advances
its lazy task dependencies iteratively. The collector scans arguments in
pending frames, live roots in executing or suspended frames, and the roots of
cached results. Task handles and cached results belong to the runtime context.

## Native task groups and threads

`withTaskGroup(body: (TaskGroup) -> Int) -> Int` runs the body in the calling
context and waits for every child before returning the body's value. The body
may capture locals. `spawnTask(group, entry, argument)` returns a `ScopedTask`.
The entry is a directly supplied capture-free synchronous `(Int) -> Int`
function or lambda, and each invocation runs in an isolated runtime context.
`joinTask(group, child) -> Option<Int>` reads the cached result. The scope
must still be active and own the child. A stale or foreign handle yields `None`.
An invalid spawn or a scheduler infrastructure failure traps.

`cancelTasks(group) -> Bool` requests cooperative cancellation and returns
`false` for an invalid group. `isCancelled() -> Bool` checks cancellation of
the current scope and its ancestors. Runnable children execute and can honor
the request at explicit polls or while waiting on native I/O. A child that
ignores cancellation can keep the scope open.

The executor starts a bounded pool of 2–8 workers per owning context on first
spawn. Workers prefer their local deque and can steal work from peers. A
worker joining a queued child can execute that specific child. A worker
awaiting external I/O parks until completion or cancellation. Other workers
can run ready jobs. When every worker is parked, queued CPU jobs wait for a
worker to become available. `blockOn(task: Task<Int>) -> Int` drives a lazy
task from synchronous code. Asynchronous code uses `await`.

`startThread(entry, argument) -> NativeThread` starts a dedicated OS thread
with the same isolated `(Int) -> Int` entry contract. `joinThread(thread) ->
Option<Int>` waits and caches its result. Context destruction joins outstanding
native threads. A standalone thread has independent cancellation. Each context
has one mutator. Only scalar arguments and results cross the context boundary,
so mutable objects, collections and closure environments stay on their own heap.

## Asynchronous I/O

`asyncReadByte(path: String, offset: Int) -> Task<Int>` reads one byte from a
regular file. An await returns `0`–`255` for a byte, `-1` for EOF or `-2` for
invalid input, cancellation or I/O failure. File reads run on a dedicated
blocking pool. The runtime can discard a canceled read while the blocking
operation finishes on that pool. `asyncSleep(milliseconds: Int) -> Task<Int>`
uses a monotonic timer queue and returns `0` at expiry or `-2` on cancellation
or invalid input. Both operations start on the first await and cache the result.
Socket and general descriptor readiness remain future work.
