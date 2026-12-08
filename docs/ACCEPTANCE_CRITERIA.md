# Stalium Acceptance Criteria

## M0 bootstrap

- Configure, build and run the enabled tests with LLVM disabled.
- Track source byte spans and render errors with file, line and column.
- Dump tokens for the example sources and exit nonzero on lexical errors.
- Diagnose unknown bytes and unterminated quotes or comments. Recover across
  an invalid byte or an unterminated quote at a line break.
- Reject unavailable CLI commands and invalid input paths with nonzero exits.
- Provide runnable formatting and static-analysis targets for installed tools.

## Front-end milestone
- Lexer tokenizes all documented keywords/operators with longest-match behavior.
- Every token carries a valid byte span and line/column mapping.
- Malformed numbers, strings, escapes, and comments produce diagnostics, not panics.
- Parser accepts all supported examples and rejects malformed constructs with recovery.
- Parser AST retains source spans.
- `T[]` normalizes to `Array<T>`.
- Import aliases parse correctly.
- Map literal/block ambiguity has explicit parser tests.
- `?` token contexts have separate tests.
- Finite match arms preserve source spans, recover at arm boundaries, and require a parenthesized subject.
- Bitwise and exponentiation tests verify precedence, right-associative power, and invalid operand types.
- Compound operands to `as` and `is` preserve the distinction between generic brackets, comparison operators, nullable suffixes, and conditional expressions.
- Declaration subnodes retain source spans for grouped import members, generic parameters, and value parameters.
- Match pattern parsing rejects arbitrary expressions and recovers at the next arm.

## Type-system milestone
- Positive and negative tests for nullability, Option, Result, aliases, distinct types, generics, variance, Class, Enum, Interface, overloads, and access control.
- Error recovery does not cascade uncontrolled diagnostics.
- Finite matches check nominal case identity, branch-scoped payload names, and exhaustiveness.
- Applied generic types preserve declaration identity and enforce interface bounds.
- Generic function and method calls infer types, reject conflicting arguments, and exclude candidates with failed interface bounds.
- Concrete associated types substitute through inherited method contracts. Field and method checks cover visibility and static and instance receivers.
- Structurally typed programs that need unavailable native layouts receive a source diagnostic before LLVM emission.

## Backend milestone
- LLVM version and binding choice documented.
- At least one function can be emitted, linked, and executed.
- Windows x64 produces a PE executable from `.stl`. Tests run the `.exe`
  directly and check output, exit status, and preservation after a failed build.
- Debug information points to source lines.
- Backend does not bypass type checking.
- A match subject and integer range bounds each evaluate once. Inclusive integer ranges visit the maximum Int endpoint without overflowing.
- Native indexed Array and Map writes preserve evaluation order and retain managed values through GC.
- Inherited fields and calls through class and interface references run end to end. Regression cases cover construction, overloads, defaults, and generic interface views.
- Escaping closures retain captured values through GC. Nested match patterns bind before guards run, and guarded arms leave the required exhaustiveness checks in place.

## Runtime milestone
- GC stress tests prove roots are retained and unreachable objects reclaimed.
- If moving GC is enabled, all live references are correctly updated.
- FFI handles cannot expose stale managed pointers.
- defer/RAII cleanup is verified on normal return and supported error paths.
- Async tasks preserve roots across suspension.
- Young survivors move and roots, interior references, and cached task results are rewritten. Old collection reclaims an unreachable promoted graph while the mutator continues between safepoints.
- Task scopes drain children, nested joins make progress, and cancellation reaches running and queued children. Explicit native threads join at context shutdown.
- Regular-file reads and timers start on demand. Pending timer waits observe cancellation. A nested join or an I/O wait can finish while another queued job is waiting for the caller to request cancellation.

## Release milestone
- Clean checkout builds reproducibly.
- CI runs formatting, clang-tidy, build, and tests.
- Standard library APIs have documented errors, ownership, thread safety, and platform support.
- All known limitations are listed; no placeholder feature is advertised as complete.
