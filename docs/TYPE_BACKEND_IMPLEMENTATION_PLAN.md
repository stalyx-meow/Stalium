# Remaining type and backend work

- Add executable and negative tests for concrete Option and Result identities,
  checked variant projections, and early Result error propagation.
- Exercise overload identity and dispatch across module boundaries, including
  duplicate signatures and contextual arguments. Preserve source diagnostics.
- Carry nominal scalar and String distinct types through signatures and
  overload resolution, and verify explicit casts in both native backends.
- Validate an optional in-process LLVM SDK path without creating a dependency
  from front-end targets. Continue to verify the default external path.
- Record the verified changes in the Chinese guide, TASKS, and PROGRESS.

## Managed-array slice

- Add a separate versioned managed-array allocation and root-frame ABI. Exercise
  marking, nested frames, static pointers, reclamation and invalid requests.
- Derive root slots from verified MIR. Publish array locals and temporaries
  around allocation safepoints, including early Result returns.
- Stress the native executable on both backends. Document this collector's
  boundary and record the remaining generational and async work.

## Distinct types over native values

- Resolve any storable underlying type while retaining each distinct declaration's
  immediate base and nominal identity. A conversion crosses one declaration.
- Share storage resolution between LLVM emission and MIR root discovery. For arrays
  and nullable arrays, track the wrapped references as locals and temporaries.
- Allow same-type equality when the underlying type supports equality. Test wrapped
  scalar and enum equality, aggregate and task casts, unsupported equality, and
  allocation stress with managed arrays passed through nested distinct types.

## Nominal declarations

- Register Class, Interface and Enum names before resolving imports and aliases.
- Resolve base types, fields, constructors and method signatures. Reject base
  kinds that violate single Class and multiple Interface inheritance, detect
  cycles, and validate required methods and default conflicts by canonical
  signature. Compile tests across modules and against duplicate and invalid
  declarations.
- Store Enum tags and payload types. Gate Class, Interface and payload Enum
  layouts at native code generation until declarations have a matching ABI.

## M4 conformance closure

- Intern generic parameters and applied nominal types by declaration identity.
  Resolve bounds in declaration scope. Substitute signatures at inheritance
  edges and infer type arguments from ordinary calls. Test matching,
  ambiguity, visibility, argument conflicts, and failed bounds.
- Validate associated types and nominal members at check time. Require a
  source diagnostic when valid typed code needs a layout the backend cannot
  yet emit.
- Verify nullable and algebraic operations, collection typing, alias identity
  and distinct conversions, with positive and negative fixtures.
- Run the dev, release, LLVM SDK, formatting, and lint suites against one
  integrated state. Record supported M4 behavior and native layout boundaries
  in the task list and Chinese language guide.
