# Stalium Open Issues and Required Clarifications

Codex must not silently resolve these as if they were user-confirmed decisions. Use conservative implementation boundaries and add tests where possible.

## P0 — resolve before affected feature ships

1. **Nullable vs Option**: DEC-030 defines separate nullable reference and tagged Option semantics. Native tagged layouts handle supported scalars and nested algebraic values. The collector traces nested managed payloads. Conversion optimizations remain open.
2. **`?` token overloading**: Postfix `?` propagates Result errors with identical error type. Native propagation can reconstruct the error in a Result with a different success payload. Cleanup on propagation remains open.
3. **Struct/value records**: Prior summaries establish Class and Enum decisions, but do not reliably establish whether a separate record/value type exists. Do not globally claim “Struct is removed” without recovering the original decision.
4. **Interface associated types and generic runtime**: Specify associated type resolution, witness metadata, and interaction with DEC-015-B-4-3 runtime representation.
5. **Mutability and aliasing**: Convert DEC-015-D-3 option B into a precise borrow/aliasing rule. Read-only reference semantics must not be approximated by `const` alone.
6. **Class equality/copy/lifecycle**: Expand the selected DEC-015-B-1-8 outcomes into exact rules for identity equality, structural equality, explicit cloning, initialization failure, and destruction.
7. **Enum tag range/layout**: Exact integer range, duplicate tags, payload layout, and niche optimization policy.
8. **GC ABI**: Generated roots support relocation within a context. Shared-heap thread registration, pinning, and FFI handles remain open.
9. **Async and GC interaction**: Typed task frames retain relocatable roots across await. Cross-worker resumable callbacks, cancellation cleanup on exceptional exits, and panic propagation remain open.
10. **Exception ABI**: Unwinding strategy, cleanup ordering, panic boundary, and C ABI interoperability.
11. **ABI stability**: Native ABI versioning, symbol mangling grammar, calling convention, aggregate passing, and generic symbol policy.

## P1 — resolve during corresponding implementation phase

12. `Int` on future targets. The macOS ARM64 width and arithmetic rules are recorded in DEC-025.
13. Float32 and cross-target floating-point behavior. Native Float64 is defined in DEC-026. Signed integer division and remainder are defined in DEC-025.
14. String indexing model (bytes, Unicode scalar values, grapheme clusters) and complexity.
15. Dynamic Array capacity behavior and slice invalidation. Arrays currently have fixed length and support indexed mutation.
16. Map/Set iteration order and hash randomization guarantees. The native table currently uses linear lookup with typed equality.
17. Exact default visibility and module export rules from DEC-015-B-6.
18. Attribute registry and derive list.
19. Extend match subjects and coverage beyond the finite types in DEC-033. Native finite matches already support nested payload patterns and guards.
20. Explicit move and by-reference lambda capture. Native expression lambdas capture referenced locals by value and keep their managed environments alive through GC.
21. Variance uses declaration-site `out` and `in` with invariance by default. Runtime representation remains open.
22. Import resolution, cyclic modules, re-export, and wildcard import behavior.
23. Package manifest schema, lockfile format, registry protocol, and supply-chain verification.
24. Full standard-library API signatures and error taxonomy.
25. Formatter style and semicolon insertion details.
26. Windows/macOS/Linux runtime support matrix.

## P2 — future quality and ecosystem
27. Macro/metaprogramming strategy (not required for MVP).
28. REPL and scripting mode.
29. WASM target and sandboxing.
30. Package registry and signed releases.
31. IDE/debugger advanced features.
32. Formal language specification and conformance suite.

## Rule for Codex
Implement only features whose semantics are sufficiently specified. For an open issue, either:
- keep the feature behind an internal interface,
- implement a minimal non-committal prototype with tests marked experimental, or
- stop and ask the user when the choice changes language semantics.
