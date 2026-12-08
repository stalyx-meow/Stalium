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

The executable wrapper creates an opaque runtime context with
`stalium_runtime_v1_create_moving` and releases it with
`stalium_runtime_v1_destroy`. Generated Stalium functions pass the context
as their first internal parameter. The C boundary contains allocation failures without C++ exceptions escaping.

Native arrays use a 64-bit length followed by typed elements. The current
native strings store a 64-bit byte count followed by UTF-8 bytes. Map and
Set handles are opaque to generated code.
These layouts are internal to the matching compiler and runtime build.

Native class payloads begin with a compilation-local 64-bit class ID. Each
derived layout keeps the base field sequence at the same offsets and then
appends its own fields. Interface upcasts preserve the managed object pointer.
After specialization, typed dispatch functions select a concrete method or
an interface default using the class ID. The header contains no managed
pointer and is omitted from the collector's field offsets.

Native algebraic values are passed and copied by value. Option and Result
use a Boolean discriminant. Payload enums use a signed 64-bit tag and
fixed typed payload fields in case declaration order. Inactive fields are
zero-initialized. Concrete generic enum applications use their substituted
payload types. Native aggregate layouts support scalars, immutable
module-backed strings, and nested supported algebraic values. Equality
compares the discriminant and then comparable active payload fields. Managed
reference leaves participate in tracing. Recursive by-value layouts remain
unsupported.

The compiler derives a typed root slot layout from verified MIR and
registers each activation's mutable slots with `stalium_runtime_v1_gc_push_moving`
in LIFO order. Slots hold managed
references, including nullable references. Allocation is the collection safepoint. The
compiler supplies each `stalium_runtime_v1_gc_object` call with the target
payload size and an immutable, increasing list of byte offsets for managed
reference leaves, including leaves in nested algebraic fields. The runtime
keeps this metadata with the allocation and traces those fields from
registered roots. `stalium_runtime_v1_gc_array` supplies the element count,
stride and reference offsets shared by all elements. The typed Map and Set
entry point `stalium_runtime_v1_gc_table` takes key and value sizes, value
reference offsets and a key equality function. Table stores copy bytes and
remember written old tables internally. The earlier integer array and
string-key table entry points remain available for existing callers.
Generated managed field and array element stores call
`stalium_runtime_v1_gc_write_barrier` before another safepoint. The barrier
remembers the object if it has already promoted to the old generation. The
explicit `stalium_runtime_v1_gc_collect` entry collects both generations.
Native stack-map sections record the location and size of the registered root
frame at allocation sites. The runtime scans that frame directly.

The relocatable typed task ABI allocates a persistent frame, result storage and root slots
based on sizes emitted by the compiler. The task factory writes typed arguments
into frame storage and publishes managed leaves before another safepoint. A step
either returns a dependency handle or publishes the result and returns null.
When a task completes, the executor releases the frame and retains only the
cached result and its roots. Typed frames and result storage share the lifetime
of their context-owned handles. The integer-specific runtime entry points
remain available for existing callers. The compiler supplies result byte
offsets to `stalium_runtime_v1_task_create_relocatable` so GC can rewrite cached
results after movement. The last root slots correspond to these offsets.

Structured-concurrency handles are opaque, context-owned values outside the
managed heap. The task-group body receives its context, closure environment
and group handle. Isolated workers and native thread callbacks receive their
fresh context, a null environment, and a copied `Int` argument. The result is
copied back as `Int`. A group retains opaque handle identities until context
destruction so expired identifiers can be rejected. The external I/O pool
owns copies of its file arguments and does not hold Stalium context pointers.
