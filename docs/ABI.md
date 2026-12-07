# Stalium ABI and Build Contract

## ABI layers

- Native ABI: internal Stalium calls; versioned with compiler/runtime compatibility policy.
- C ABI: initial foreign-function interface and plugin boundary.

## Name mangling

Use a deterministic, versioned mangling scheme encoding module path, declaration identity, overload signature, and required generic identity. The exact byte grammar must be frozen before external binary compatibility is promised.

## Linking

Use LLVM object emission and platform system linkers. Support executable, static library, dynamic library, and C library linking.

## Build system

Declarative manifest, dependency lockfile, incremental compilation, parallel builds, Debug/Release profiles, target triple and sysroot.

Provisional project files:
- `package.toml`
- `package.lock`
- `build.toml`

Provisional CLI:
- `staliumc build`
- `staliumc run`
- `staliumc check`
- `staliumc test`
- `staliumc fmt`

A dedicated package manager command `stpm` is provisional.

## FFI safety

- C ABI values must have defined layout and ownership.
- GC-managed Class objects do not cross as ordinary C structs.
- Use opaque handles or explicit pin/retain/release APIs where needed.
- Exceptions must not unwind across C ABI boundaries.
- Native callbacks must register roots and obey thread attachment rules.


## Implemented native runtime boundary

The executable wrapper creates and destroys an opaque runtime context with the
`stalium_runtime_v1_*` functions. Generated Stalium functions pass the context
as their first internal parameter. The C boundary contains allocation failures without C++ exceptions escaping.

Static arrays and dynamic integer arrays use a 64-bit length followed by
64-bit elements. The current native strings store a 64-bit byte count
followed by UTF-8 bytes. Map and Set handles are opaque to generated code.
These layouts are internal to the matching compiler and runtime build.

Native algebraic values are passed and copied by value. Option and Result
use a Boolean discriminant. Payload enums use a signed 64-bit tag and
fixed typed payload fields in case declaration order. Inactive fields are
zero-initialized. Concrete generic enum applications use their substituted
payload types. Native aggregate layouts support scalars, immutable
module-backed strings, and nested supported algebraic values. Equality
compares the discriminant and then comparable active payload fields. Managed
reference leaves participate in tracing. Recursive by-value layouts remain
unsupported.

Managed integer arrays use `stalium_runtime_v1_gc_int_array`. The compiler
derives a typed root slot layout from verified MIR and registers each
activation's slots in LIFO order. The same slots hold managed Class and
nullable Class references. Allocation is the collection safepoint. The
compiler supplies each `stalium_runtime_v1_gc_object` call with the target
payload size and an immutable, increasing list of byte offsets for managed
reference leaves, including leaves in nested algebraic fields. The runtime
keeps this metadata with the allocation and
traces those fields from registered roots. Static arrays are never registered
as managed allocations. The earlier `stalium_runtime_v1_int_array` entry retains
context-lifetime behavior for its existing callers. Maps and sets are still
context-owned. Generated managed field stores call
`stalium_runtime_v1_gc_write_barrier` before another safepoint. The barrier
remembers the object if it has already promoted to the old generation. The
explicit `stalium_runtime_v1_gc_collect` entry collects both generations.
Native stack-map sections record the location and size of the registered root
frame at allocation sites. The runtime scans that frame directly.

The typed task ABI allocates a persistent frame, result storage and root slots
based on sizes emitted by the compiler. The task factory writes typed arguments
into frame storage and publishes managed leaves before another safepoint. A step
either returns a dependency handle or publishes the result and returns null.
When a task completes, the executor releases the frame and retains only the
cached result and its roots. Typed frames and result storage share the lifetime
of their context-owned handles. The integer-specific runtime entry points
remain available for existing callers.
