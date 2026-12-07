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
conditional expressions preserve their branch behavior. The single-threaded
executor advances dependencies iteratively. The collector scans arguments in
pending frames, live roots in executing or suspended frames, and the roots of
cached results. Task handles and cached results belong to the runtime context.

Worker scheduling, cooperative cancellation, task groups and async I/O are
tracked as structured concurrency and runtime work in the roadmap.
