# Skill: Stalium Runtime and GC

Treat GC correctness as a safety-critical compiler/runtime contract.
- Define object layout and type metadata before allocation.
- Define thread attachment and root registration.
- Safepoints must cover all managed references.
- Moving GC must update all roots and derived pointers.
- Write barriers must preserve generational and concurrent invariants.
- FFI requires explicit handles/pinning and exception boundaries.
- Stress test allocation, promotion, weak references, cycles, and concurrent mutation.
- Never substitute finalizers for deterministic resource cleanup.
