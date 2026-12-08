# Stalium Progress

Last updated: 2026-12-08.

## Moving GC and native concurrency

Generated programs evacuate live young allocations and update registered
roots, heap edges, suspended task roots, and cached results. Old collection
captures the heap graph at a safepoint, then marks and reclaims detached
storage in the background. Each context has one mutator. Snapshot capture
still visits the heap while that mutator is stopped.

Native task groups drain all children before returning and propagate
cooperative cancellation. A bounded work-stealing pool schedules jobs.
Explicit OS threads and worker jobs use isolated contexts, with an `Int`
argument and result and a capture-free entry point. File byte reads use a
dedicated blocking pool. Timers use a separate deadline queue.

Review found that a worker could run a sibling while joining a child or
waiting for I/O. The sibling could then wait for a cancellation request that
the caller could issue only after the original wait returned. Both new
regressions failed on that implementation. A worker now runs only the
specific queued child it is joining, and I/O waits park until completion or
cancellation. When all workers are parked, queued CPU jobs wait for a free
worker. General socket and descriptor readiness and resumable worker
callbacks remain open.

On macOS ARM64 with Apple Clang 21, CMake 4.5.1, Ninja 1.13.2 and GoogleTest
1.17, the revised concurrency and I/O suite passed 30 repetitions of 14
tests. The same tests plus automatic old collection passed 15 repetitions
under ThreadSanitizer. The example emitted an ARM64 Mach-O executable and
printed `42`, `42`, `42`, and `0`. Its LLVM IR also emitted Windows x64 COFF
and Linux x86-64 ELF relocatable objects. Windows and Linux runtime execution
of this batch remains unverified. The published preview packages predate it.

| Verification command | Result |
| --- | --- |
| `cmake --preset dev -DSTALIUM_REQUIRE_NATIVE=ON`, `cmake --build --preset dev --parallel 4`, `ctest --preset dev --output-on-failure --parallel 4` | 73/73 passed |
| `cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON`, `cmake --build --preset release --parallel 4`, `ctest --preset release --output-on-failure --parallel 4` | 73/73 passed |
| `cmake --build /tmp/stalium-no-sdk-final --parallel 3`, `ctest --test-dir /tmp/stalium-no-sdk-final --output-on-failure --parallel 4` with `STALIUM_ENABLE_LLVM=OFF` and `STALIUM_NATIVE_CLANG=OFF` | 68/68 passed |
| `cmake --build --preset dev --target format-check` | Passed |
| `cmake --build --preset dev --target lint` | Passed on macOS SDK 26.5 with clang-tidy 21.1.6 after excluding `modernize-use-trailing-return-type` in `.clang-tidy`. All 30 translation units were processed, with 1,067 reported warnings and exit code 0 |
| `build/dev/compiler/staliumc build examples/gc_concurrency.stl -o /tmp/stalium-join-demo` followed by `/tmp/stalium-join-demo` | Exited successfully with the expected four lines |

[Example](examples/gc_concurrency.stl) · [Concurrency contract](docs/CONCURRENCY.md) · [GC contract](docs/MEMORY_MODEL.md)

An isolated `<string>` translation unit reproduced `missing '(' after
'__has_feature'` when the trailing-return style check was enabled. The other
checks use the normal macOS SDK and compile database. The earlier macOS 15.4
workaround lacked floating-point `std::from_chars` and is unnecessary.

## Native language expansion

- Arrays, Map values and Set/Map keys use typed layouts. GC follows managed
  leaves in collection entries. Indexed Array and Map writes preserve
  evaluation order, support compound updates and use write barriers.
- Derived classes retain the base field prefix and run base initialization
  before initializing their own fields. Native dispatch follows the selected
  class overload or interface method, including compatible generic views.
  Default arguments are evaluated before dispatch. Calls on `this` during
  base initialization dispatch within the base currently being initialized.
- Native closures carry a code pointer and managed capture environment.
  Escaping closures retain captured values, including `this` and `super`
  views. Captured objects keep reference identity.
- Finite native matches support recursive payload patterns and `if (guard)`.
  Bindings are available to guards. Unguarded arms determine exhaustiveness.

Verified on macOS ARM64 with Apple Clang 21.0.0, CMake 4.5.1, Ninja
1.13.2 and GoogleTest 1.17.0. The native driver compiled LLVM IR through
external Clang with target `arm64-apple-darwin25.6.0`. The optional LLVM
C++ SDK was unavailable in this environment.

| Command | Result |
| --- | --- |
| `cmake --preset dev -DSTALIUM_REQUIRE_NATIVE=ON` and `cmake --build --preset dev --parallel 5` | Configured and built |
| `ctest --preset dev --output-on-failure --parallel 5` | 56/56 passed |
| `cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON` and `cmake --build --preset release --parallel 4` | Configured and built |
| `ctest --preset release --output-on-failure --parallel 5` | 56/56 passed |
| `ctest --test-dir /tmp/stalium-no-sdk-final --output-on-failure --parallel 4` with `STALIUM_ENABLE_LLVM=OFF` and `STALIUM_NATIVE_CLANG=OFF` | 52/52 passed |
| `cmake --build --preset dev --target format-check` | Passed |
| `cmake --build --preset dev --target lint` | Clang-tidy 21.1.6 fails with `missing '(' after '__has_feature'` on the default macOS 26.5 SDK |
| `cmake --build /tmp/stalium-lint-sdk15 --target lint` with the macOS 15.4 SDK | Failed. The older libc++ headers lack the floating-point `std::from_chars` overloads used by the compiler |
| `build/dev/compiler/staliumc build examples/native_features.stl -o /tmp/stalium-native-acceptance` followed by `/tmp/stalium-native-acceptance` | ARM64 Mach-O executable printed `57` |

The example's LLVM IR also compiled to x86-64 Windows COFF and Linux ELF
relocatable objects. Windows and Linux linking and execution of this batch
remain unverified. The public preview ZIPs predate this work.

Arrays are fixed length. Map and Set use linear lookup with typed key
equality. By-reference capture, native static fields, general constructor
flow analysis, dependent associated-type projections, and further match
subject types remain open.

[Integrated example](examples/native_features.stl) · [Native tests](tests/native.cmake) · [English guide](docs/LANGUAGE_GUIDE.md) · [Chinese guide](docs/LANGUAGE_GUIDE.zh-CN.md)

## Cross-platform binary downloads

ST-095 installs the portable compiler and its runtime into a distribution
directory, adds an example and a usage note, and produces a ZIP with a
SHA-256 file. The portable driver resolves external tools through `PATH`
so downloads can use the receiving system's Clang and linker.

`cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON -DSTALIUM_PORTABLE_TOOLCHAIN=ON`,
`cmake --build --preset release --parallel 4`, and
`ctest --preset release --output-on-failure --no-tests=error -j4` passed on
all three CI platforms. On each runner, `cmake -P cmake/PackageRelease.cmake`
with the build, output and platform arguments extracted the package, built the
bundled example and checked its output. The three downloaded CI ZIPs passed
`unzip -tq` and SHA-256 verification. The original Windows checksum
used CRLF. Its release checksum uses LF with the same digest, and the
packaging script now emits LF on every platform.

All six published assets were retrieved through the public GitHub API and
matched the release SHA-256 digests. The Windows packaging rerun passed
with LF checksums. [Windows packaging rerun](https://github.com/stalyx-meow/Stalium/actions/runs/47997693692)

The package job's commit is `e6738b2`. The macOS binary declares macOS 26
as its deployment target. The Linux binary was built on Ubuntu 24.04. The
downloaded Windows compiler was identified as PE32+ x86-64.
[Preview release](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1) · [Three-platform CI](https://github.com/stalyx-meow/Stalium/actions/runs/47996631371)

## Windows x64 native toolchain

ST-094 adds Windows native linking and execution to the external Clang
backend. The driver emits `x86_64-pc-windows-msvc` COFF, links a PE executable
with the matching Stalium runtime, and publishes `main.exe` by default for
`main.stl`. The Windows release job runs the native conformance suite and
launches the executable directly. The direct execution test prints `42`,
exits with status `7`, checks output paths with spaces, and confirms a
failed build preserves the previous output.

The first Windows run passed the direct executable test but exposed a
fixture named `nul.stl`, which Windows resolves as a device. The fixture
now uses a regular filename and checks the exact bytes of the embedded NUL,
UTF-8 payload and platform-specific line endings.

| Check | Observed result |
| --- | --- |
| Windows Server 2022 x64, `cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON -DCMAKE_CXX_FLAGS=/utf-8`, `cmake --build --preset release --parallel 4`, `ctest --preset release --output-on-failure --no-tests=error -j4` | MSVC 19.44.35230 and Clang 19.1.5. All 55 tests passed, including `StaliumWindowsExecutable`. [Windows CI job](https://github.com/stalyx-meow/Stalium/actions/runs/47993932997/job/147232563717) |
| macOS ARM64, `cmake --preset dev`, `cmake --build --preset dev --parallel 6`, `ctest --preset dev --output-on-failure -j6` | Apple Clang 21.0.0, CMake 3.31.10, Ninja 1.11.1, GoogleTest 1.17.0. All 54 tests passed. |
| `cmake --build build/llvm-dev --parallel 4`, `ctest --test-dir build/llvm-dev --output-on-failure -j4` | LLVM SDK 21.1.8 build and all 54 tests passed. |
| Clean Release build with `-DSTALIUM_NATIVE_CLANG=OFF`, `ctest --test-dir build/windows-change-front-only --output-on-failure -j4` | Front-end-only build and all 50 tests passed. |
| `clang --target=x86_64-pc-windows-msvc -x ir -c program.ll -o program.obj`, `llvm-readobj --file-headers --sections program.obj` | LLVM 21.1.8 emitted AMD64 COFF with `.llvm_stackmaps` for the native conformance program. |
| `cmake --build --preset dev --target format-check`, `cmake --build --preset dev --target lint` | Format passed. Static analysis exited 0 with 1,898 advisory warnings. |

## Release gate verification

ST-090 adds source and native conformance profiles with exact program output
and diagnostic contracts. The integrated fixture checks import aliasing,
distinct types, generic classes and enums, pattern matching, and typed tasks.
ST-093 adds the compatibility policy and a test for `staliumc --version`.

ST-092 uses the pinned GoogleTest release and compares two fresh source and
build trees. The initial Mach-O comparison caught scratch object paths and
timestamps in the Darwin debug map. The native driver links an explicitly
named object, removes the scratch directory prefix from the debug map and
sets `ZERO_AR_DATE` in the linker process. The compiler resolves the runtime
relative to its executable. Apple archive creation normalizes timestamps
and installation copies the archive with its existing symbol table. The two
clean Release runs each
passed 54/54 on macOS ARM64 with Apple Clang 21.0.0, CMake 3.31.10, Ninja
1.11.1 and the unpacked GoogleTest 1.17.0 distribution.

| Check | Observed result |
| --- | --- |
| `ctest --preset dev --output-on-failure -j4` | 54/54 passed. |
| `cmake -DWORK=/tmp/stalium-dist-final.f8Cn2u -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/private/tmp/stalium-m0-gtest/googletest-1.17.0 -P cmake/VerifyReproducibleRelease.cmake` | Both clean builds and test suites passed. All four artifacts matched. Sample IR SHA-256 `bf4b1d6697488992551b210a566ac1e1be9375e8d79c6ea737194519d0619440`. Sample ARM64 executable SHA-256 `d839223ba6ca1c04d49ea1b7a01791c08bf9438a0d830edc5fe53f56f8b3d869`. |
| `cmake --preset release -B <empty-dir> -DSTALIUM_NATIVE_CLANG=OFF -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/private/tmp/stalium-m0-gtest/googletest-1.17.0`, `cmake --build <dir> --parallel 4`, `ctest --test-dir <dir> --output-on-failure --no-tests=error -j4` | Front-end profile built on macOS ARM64 and passed 50/50. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build build/llvm-dev --parallel 4`, `ctest --test-dir build/llvm-dev --output-on-failure --no-tests=error -j4` | LLVM SDK 21.1.8 build passed 54/54. |
| `cmake --build --preset dev --target lint` | Exited 0 with 1,897 advisory warning lines. |
| `ruby -e 'require "psych"; abort unless Psych.parse_file(".github/workflows/ci.yml")'` | Workflow YAML parsed locally. |

ST-091 passed on `c757ff0`. The macOS ARM64 job passed native tests, formatting
and the clean installation comparison. The Linux x64 job passed native tests
and clang-tidy. The Windows x64 MSVC job passed the front-end and runtime unit
test profile. The macOS runner was cancelled while queued on the first
attempt, then completed successfully on retry.
[GitHub Actions run 47786042969, attempt 2](https://github.com/stalyx-meow/Stalium/actions/runs/47786042969/attempts/2).

## ST-055 and ST-056 acceptance

ST-055 traces nested managed payloads in concrete and generic heap fields,
using the same layout paths as frame roots. Stores to these fields trigger the
write barrier. Native tests promote the holder, update its aggregate field,
trigger further collections, and check the retained payload. A generated
ARM64 object contains the LLVM stack-map section.

ST-056 lowers await in MIR expressions, including loop predicates, conditional
expressions, short circuit, and coalescing. Typed task frames retain pending
arguments and suspended locals, and result slots retain cached managed values.
Native tests cover 10,000 iterative dependencies, async methods and function
values, default arguments, and Result error propagation.

| Command | Observed result |
| --- | --- |
| `cmake --build --preset dev`, `ctest --preset dev --output-on-failure -j4` | Build succeeded and 51/51 tests passed. |
| `cmake --build --preset release --parallel 4`, `ctest --test-dir build/release --output-on-failure -j4` | Build succeeded and 51/51 tests passed. |
| `cmake --build build/llvm-dev --parallel 4`, `ctest --test-dir build/llvm-dev --output-on-failure -j4` | LLVM SDK 21.1.8 build succeeded and 51/51 tests passed. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | Exited 0 with advisory warnings. |

Moving and concurrent GC, worker scheduling, cancellation and structured task
groups remain tracked in the roadmap.

## Native compiler, runtime, and tools progress

The native ARM64 tests cover generic free functions, generic methods and
supported generic Class layouts. Option, Result and payload Enum values
support flat matching and retain managed references in locals and temporaries.
The allocator uses a nonmoving generational collector with precise registered
frames and write barriers. LLVM object tests inspect DWARF line tables and
native stack-map sections. Direct await sites can suspend lazy Task<Int>
functions and preserve managed roots. Lexical defer handles ordinary scope
exit, return, break and continue. Scalar extern "C" calls inside unsafe blocks
are lowered using the platform C calling convention. The driver provides
HIR, MIR and LLVM IR dumps and native test discovery.

The initial 51-test Debug run caught a C ABI call rejected by the MIR verifier.
The fix connects foreign declarations and calls through specialization, MIR
verification and LLVM emission. The scalar FFI fixture now prints 17, 2.5
and A on separate lines.

| Command | Observed result |
| --- | --- |
| `cmake --build --preset dev`, `ctest --preset dev --output-on-failure -j4` | Build succeeded and all 51 tests passed on macOS ARM64. |
| `cmake --build --preset release --parallel 4`, `ctest --test-dir build/release --output-on-failure -j4` | Build succeeded and all 51 tests passed. |
| `cmake --build build/llvm-dev --parallel 4`, `ctest --test-dir build/llvm-dev --output-on-failure -j4` | LLVM SDK 21.1.8 build succeeded and all 51 tests passed. |
| `cmake --build --preset dev --target format-check` | Passed. |

At this checkpoint ST-055, ST-056 and the release gates remained open.

## M4 type checker acceptance

Completed ST-040 through ST-046 against the type checker acceptance
suite. Canonical types include structural shapes and applied nominal
declarations. The checker validates numeric ranges, nullable references,
safe member access, and `Never`. Collection checks include contextual
literal and index typing and typed Array/Map writes. General Option,
Result and payload Enum values support constructors, projections and
flat exhaustive matching. Result propagation preserves error type identity.

Class and Interface checks cover concrete associated types, base and
visibility rules, field reads and writes, and constructor and method
signatures and bodies. Generic functions and methods infer arguments and
enforce Interface bounds, and variance governs nominal conversions.
Callable checks cover function values, lambdas, default arguments and
typed async calls. A source diagnostic guards cases with no native
layout or lowering. See DEC-038 and DEC-039 for the remaining layout,
constructor initialization and dependent projection work.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured with LLVM SDK disabled, built, and passed 43/43 tests. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built, and passed 43/43 tests. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | LLVM 21.1.8 build passed 43/43 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | Exited 0 with 1,447 advisory warning lines. |
| `build/llvm-dev/compiler/staliumc build build/dev/tests/native-cli/safe-member.stl -o build/stalium-m4-safe-member`, `file build/stalium-m4-safe-member`, `build/stalium-m4-safe-member` | An independent ARM64 Mach-O executable returned 0 and printed `array`, `2`, `array`, `false`, `1`, `false`, `2` on separate lines. |

The LLVM SDK uses target `arm64-apple-darwin25.6.0` with configuration
under `/private/tmp/stalium-llvm21/llvm@21/21.1.8_1/lib/cmake/llvm`.

## M2 parser and AST acceptance

Completed ST-020 and ST-022 through ST-024. The parser records spans for
grouped imports, generic parameters, value parameters, and lambda
parameters. It parses match patterns separately from value expressions,
handles compound type operands for `is` and `as`, and recognizes raw
pointer dereference in expressions and assignment targets. The syntax
reference and Chinese guide describe the roles of the question mark and
the statement forms for assignment, exception handling, and cleanup.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured and built with the LLVM SDK disabled. Passed 43/43 tests. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Release passed 43/43 tests. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | LLVM SDK build passed 43/43 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | Exited 0 with 1,198 advisory warning lines. |
| `build/dev/compiler/staliumc parse` for every `examples/*.stl` | All three examples passed. |

The new tests reproduce the missing compound type operands and the
acceptance of arbitrary value expressions as patterns. Tests also cover
source spans and recovery at a subsequent match arm. Semantic checking
and native lowering for the remaining language features follow their
respective milestones.

## M2 and M4 integration checkpoint

The parser has AST snapshots and recovery tests, conditional expressions,
compound assignment, typed lambdas, and syntax for exception handling,
cleanup, associated types, and variance. Native execution covers
conditional expressions, local compound assignment, fixed-width integers,
and Float32.

The checker now canonicalizes recursive type shapes and checks generic
built-in collection literals and operations, Option and Result
constructors, nominal inheritance, and interface method contracts.
Payload enum construction and flat exhaustive matching are checked,
including binding arity and payload types. Native builds diagnose
payload enums and generic built-in layouts without native support.

`cmake --build --preset dev` and `ctest --preset dev --output-on-failure`
passed 40/40 tests after correcting the match checker to recognize enums
by nominal kind. `cmake --build --preset dev --target format-check` passed.
Generic nominal instantiation, full constraint enforcement, associated type
resolution, and native object and payload enum layouts remain open.

## Native finite matches and integer expressions

ST-020, ST-023, ST-024, ST-026, ST-042 and ST-044 gained coverage. The
parser retains arm spans, requires a parenthesized match subject and
recovers at the next arm. Finite native matches cover Bool, plain enums,
Option<Int> and Result<Int, String>. The type checker verifies coverage
and case identity and introduces payload bindings local to each arm.
HIR saves the subject once and MIR dispatches to the selected arm.

The native backend also supports integer bitwise operators and right-
associative exponentiation. A direct integer range in a parenthesized for
header evaluates both bounds once. The inclusive form handles Int.max
with normal break and continue behavior. The Chinese language guide
includes an executable Result match and exponentiation example.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured and built with LLVM SDK disabled. Passed 31/31 tests. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured and built. Passed 31/31 tests. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | Built with LLVM 21.1.8 for arm64-apple-darwin25.6.0. Passed 31/31 tests. |
| `cmake --build --preset dev --target format-check` | Passed with Apple clang-format. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 exited 0 with 936 advisory warning lines. |
| `build/llvm-dev/compiler/staliumc build build/llvm-dev/tests/native-cli/match.stl -o build/stalium-match`, `file build/stalium-match`, `build/stalium-match` | An independent ARM64 Mach-O program exited 0 and printed `next`, `17`, `fallback`, `error`, `42`, `0`, `9` on separate lines. |
| `build/dev/compiler/staliumc build build/dev/tests/native-cli/ranges.stl -o build/stalium-ranges`, `file build/stalium-ranges`, `build/stalium-ranges` | An independent ARM64 Mach-O program exited 0, evaluated the bounds in order and visited the inclusive Int.max endpoint. |

Apple Clang 21.0.0, CMake 3.31.10, Ninja
1.11.1.git.kitware.jobserver-1 and local GoogleTest 1.17.0 were used on
macOS ARM64. The LLVM SDK configuration was loaded from
`/private/tmp/stalium-llvm21/llvm@21/21.1.8_1/lib/cmake/llvm`.
The initial native test run showed the negative exponent trapped with
exit 133. The test originally treated a regex as an exact expected exit
code. The corrected trap assertion passed in all three configurations.

Remaining M2 and M4 work includes declaration and control-flow coverage,
conditional expressions, parser snapshots, general canonical generic
types, nullable types, collections, and full Class/Enum/Interface
semantics. The task checkboxes track milestone-wide acceptance.
See [DEC-033 through DEC-035](docs/DECISIONS.md#dec-033--finite-match-statements).

## Native allocation ABI, managed arrays and lazy tasks

ST-054 is complete for the initial native runtime ABI and allocation.
ST-055 now has typed shadow-stack roots derived from verified MIR,
compiler-generated root registration and removal, and allocation
safepoints for a single-threaded nonmoving integer-array collector.
Static arrays and context-owned collections keep their separate paths.
ST-056 now has lazy Task<Int> lowering and a single-threaded inline
executor. Task arguments are copied, pending bodies run at first await,
and later awaits reuse the result.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured, built and passed 30/30 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 exited 0 with 884 advisory warning lines. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built and passed 30/30 tests. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | LLVM 21.1.8 SDK backend built and passed 30/30 tests. |
| `build/dev/compiler/staliumc build build/dev/tests/native-cli/gc-await.stl -o build/stalium-gc-await`, `file build/stalium-gc-await`, `build/stalium-gc-await` | ARM64 Mach-O printed `80` and `7` on separate lines. |
| `nm -g build/stalium-gc-await` | The executable contains the v1 GC and task ABI entry points. |

Runtime tests check that rooted arrays remain valid and unrooted arrays
are reclaimed, that nested frames behave correctly, and that task handles
enforce ownership and cache results. Native tests cover allocation stress,
late call arguments, early Result errors, lazy execution, repeated await,
and roots live while a nested task allocates. General object tracing,
native stack maps, write barriers, moving collection, suspension, structured
task scopes and the full executor remain open under ST-055 and ST-056.
See [DEC-032](docs/DECISIONS.md#dec-032--native-managed-array-and-task-abi-slice).

## Native distinct values and explicit casts

ST-045 now supports module-scoped distinct values over Int, Float64, Bool,
Char and String alongside transparent aliases. Signatures, equality and
overload resolution retain the nominal identity. The backend shares the
underlying scalar or pointer layout, and `as` is required to cross the
distinct type boundary. The checker rejects implicit conversion, direct
conversion between distinct types and cyclic aliases. Collection,
aggregate and other underlying types keep ST-045 open. See
[DEC-031](docs/DECISIONS.md#dec-031--native-distinct-types-and-casts).

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured, built and passed 28/28 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 exited 0 with 825 advisory warning lines. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built and passed 28/28 tests. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | Built and passed 28/28 tests with the LLVM SDK backend. |
| `build/llvm-dev/compiler/staliumc build build/llvm-dev/tests/native-cli/distinct.stl -o build/stalium-distinct`, `file build/stalium-distinct`, `build/stalium-distinct` | ARM64 Mach-O ran independently and printed `user`, `integer`, `true`, `42`, `true`, and `a@example.org`. |

The native tests cover the supported underlying types, imported distinct
types, explicit and implicit conversions, alias cycles, and overload
selection. The Chinese guide example includes a distinct integer conversion
and remains part of CTest.

## Parenthesized control flow, native variants and LLVM SDK

`if`, `else if`, `while` and `for` now require parenthesized headers.
Updated the grammar baseline, guide and fixtures. The negative CLI cases
assert rejection of each bare header. This implements DEC-029.

Closed ST-047 for the supported native function surface. Overload resolution
checks canonical parameter types, nullable lifts, contextual arguments,
ambiguity and cross-module visibility. Plain nominal enums, concrete
`Option<Int>` and `Result<Int, String>`, checked members and Result postfix
propagation run through HIR and native code generation. Generic
instantiation, payload enums and class/interface behavior remain open.

Closed ST-052 by implementing and exercising the optional LLVM C++ adapter.
System proxy `http://127.0.0.1:7890` was supplied explicitly to curl.
The official release range probe returned HTTP 206 for 4 MiB in 3.57 s.
The Homebrew LLVM 21.1.8 ARM64 archive returned HTTP 200 for 321,735,174
bytes in 18.80 s. The SHA-256 matched the formula bottle metadata. The
relocated SDK and zstd dependency are staged only under
`/private/tmp/stalium-llvm21`. No system proxy or package installation was
changed.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured, built, and passed 28/28 tests on the external backend. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built and passed 28/28 tests. |
| `cmake -S . -B build/llvm-dev -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSTALIUM_ENABLE_LLVM=ON -DLLVM_DIR=/private/tmp/stalium-llvm21/llvm@21/21.1.8_1/lib/cmake/llvm -DCMAKE_PREFIX_PATH=/private/tmp/stalium-llvm21/zstd/1.6.0 -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/private/tmp/stalium-m0-gtest/googletest-1.17.0` | Found LLVM 21.1.8 and configured. |
| `cmake --build build/llvm-dev`, `ctest --test-dir build/llvm-dev --output-on-failure` | Built and passed 28/28 tests on the in-process backend. |
| `build/llvm-dev/compiler/staliumc build examples/hello.stl -o build/stalium-llvm-hello`, `file build/stalium-llvm-hello`, `build/stalium-llvm-hello` | Produced ARM64 Mach-O, printed `Hello, Stalium!` and exited 0. |
| `otool -L build/llvm-dev/compiler/staliumc` | The compiler links `@rpath/libLLVM.dylib` at version 21.1.8. |
| `cmake -S . -B build/native-frontend -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF -DSTALIUM_NATIVE_CLANG=STALIUM_NATIVE_CLANG-NOTFOUND` and `cmake --build build/native-frontend` | Built the front end without the native driver or LLVM SDK configured. Its `check` command accepted the guide program. |

`llvm-config --version --host-target --cmakedir` reported LLVM 21.1.8,
`arm64-apple-darwin25.6.0` and the SDK CMake path used above. The SDK backend
parses and verifies textual LLVM IR and emits an object in process using
TargetMachine. Clang links the object with the native runtime. Precise
GC metadata and async lowering/execution remain outstanding.

## M3 through M5+ native module and runtime slice

Completed ST-030 through ST-033 for the native declaration surface and
ST-050 through ST-051 for typed HIR and verified MIR. The driver discovers
module sources under a fixed root. Semantic analysis binds grouped and direct
imports, applies public visibility to function and transparent type alias
exports, and retains unit-specific diagnostics. Native code generation uses
graph-wide function IDs and selects main from the entry unit.

The type checker now knows canonical nullable String and integer-array
references, coalescing, and native `Array<Int>`, `Map<String, Int>`, and
`Set<String>` values. Dynamic collection storage is context-owned through the
versioned C ABI and freed on normal exit. The MIR verifier rejects malformed
expression references, loads, call targets and signatures. No managed
collector or async lowering is active. The contracts are in
[DEC-028](docs/DECISIONS.md#dec-028--modules-nullable-references-and-native-runtime-abi)
and the [Chinese guide](docs/LANGUAGE_GUIDE.zh-CN.md).

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured, built, and passed 28/28 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 analyzed 19 translation units, exited 0 and emitted 725 advisory warning lines. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built, and passed 28/28 tests. |
| `cmake -S . -B build/native-frontend -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF -DSTALIUM_NATIVE_CLANG=STALIUM_NATIVE_CLANG-NOTFOUND`, `cmake --build build/native-frontend`, `build/native-frontend/compiler/staliumc check build/dev/tests/modules-test/main.stl` | Built and type-checked a multi-file program without the LLVM SDK or native driver configured. |
| `build/dev/compiler/staliumc build build/dev/tests/modules-test/main.stl -o build/stalium-modules`, `file build/stalium-modules`, `build/stalium-modules` | Produced an ARM64 Mach-O and independently printed `36`. |
| `build/dev/compiler/staliumc build build/dev/tests/language-guide.stl -o build/stalium-guide`, `build/stalium-guide`, `nm -g build/stalium-guide` | The guide program ran and the executable contained the v1 runtime symbols. |

Native host clang is Apple clang 21.0.0, target
`arm64-apple-darwin25.6.0`. No `LLVMConfig.cmake` or `llvm-config` was found
under the inspected system, developer tool, Xcode or package-manager paths.
The compiler continues to emit textual LLVM IR to the external clang driver.

Tests cover grouped import resolution, cycles without initialization,
private member diagnostics, mismatched module declarations, incorrect
types from a dependency, allocation stability, lazy `??`, checked indexes,
duplicate collection entries, missing-key traps, and corrupted MIR
references. Work remains on full nominal, generic and overload semantics,
Option/Result, the LLVM C++ API, managed object metadata and precise GC, and
async execution.

## M2 compound types, declarations and collections

Completed ST-021 and ST-025. The AST and parser now preserve compound types,
module and import names, grouped aliases, classes, interfaces, enums, fields,
constructors, generic bounds, function signatures and collection literals.
Postfix arrays normalize to a generic Array shape. Nested closing angles
split only in type context. The parser recovers at block and declaration
boundaries and distinguishes expression-context maps from blocks.
`staliumc parse` exposes syntax checking without native semantic analysis.

The native pipeline supports a static read-only `Array<Int>` subset with
signed integer literal elements, expected-type empty literals, checked
indexing, length, function arguments and returns, and evaluate-once `for`
iteration. Array iteration is lowered to existing HIR constructs. Nested
compound types, Map, Set and nominal declarations retain syntax-only support.
[DEC-027](docs/DECISIONS.md#dec-027--m2-declarations-compound-types-and-native-arrays)
records the implementation decisions.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev`, `ctest --preset dev --output-on-failure` | Configured, built and passed 24/24 tests. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 analyzed 17 translation units, exited 0 and emitted 559 advisory warning lines. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built and passed 24/24 tests. |
| `cmake -S . -B build/native-frontend -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF -DSTALIUM_NATIVE_CLANG=STALIUM_NATIVE_CLANG-NOTFOUND`, `cmake --build build/native-frontend` | Built all targets without the native driver or LLVM SDK. |
| `build/native-frontend/compiler/staliumc parse examples/collections.stl`, `build/native-frontend/compiler/staliumc parse examples/import_alias.stl`, `build/native-frontend/compiler/staliumc check build/dev/tests/language-guide.stl` | All exited 0. |
| `build/dev/compiler/staliumc build build/dev/tests/language-guide.stl -o build/stalium-guide`, `file build/stalium-guide`, `build/stalium-guide` | ARM64 Mach-O independently printed `Stalium`, `10`, `你`, `6.25`, `true`, `20`, `3`, and `60`. |

Tests covered compound AST shapes, grouped imports, statement recovery, invalid
element/index types, rejection of untyped empty arrays, negative and upper
bounds traps, and array iteration with break/continue. CTest extracts and
checks both examples from the [Chinese guide](docs/LANGUAGE_GUIDE.zh-CN.md).
Remaining M2 language cases include full statement/expression grammar and
broader parser recovery conformance. Full nominal and module behavior belongs
to the semantic milestones.

## M1 conformance and language guide

Completed ST-014 through ST-016. The lexer validates UTF-8, decodes string and
character escapes, retains documentation-comment tokens and recovers after
malformed input. The native pipeline now supports `Char`, `Float64`,
length-prefixed static strings with embedded NUL bytes, and String equality.
Transparent `use` aliases resolve forward declarations and reject cycles.
`else if`, `loop`, `break` and `continue` lower to the existing CFG.

The [Chinese language guide](docs/LANGUAGE_GUIDE.zh-CN.md) documents the
working compiler, implemented grammar and type behavior. CTest extracts the
program from the guide and verifies its native stdout and exit status.
[DEC-026](docs/DECISIONS.md#dec-026--quoted-values-floating-point-and-native-control-flow)
records the updated contracts.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev`, `cmake --build --preset dev` | Configured and built successfully using the cached GoogleTest source override. |
| `ctest --preset dev --output-on-failure` | 21/21 passed, including the exact token output check and the language guide executable. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 exited 0, analyzed 17 translation units and emitted 445 advisory warning lines. |
| `cmake --preset release`, `cmake --build --preset release`, `ctest --test-dir build/release --output-on-failure` | Configured, built and passed 21/21 tests. |
| `cmake -S . -B build/native-frontend -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF -DSTALIUM_NATIVE_CLANG=STALIUM_NATIVE_CLANG-NOTFOUND`, `cmake --build build/native-frontend`, `build/native-frontend/compiler/staliumc check build/dev/tests/language-guide.stl` | Configured, built and checked the guide source without an LLVM SDK or configured native driver. |
| `build/dev/compiler/staliumc build build/dev/tests/language-guide.stl -o build/stalium-guide`, `file build/stalium-guide`, `build/stalium-guide` | Produced and ran an ARM64 Mach-O. Output was `Stalium`, `10`, `你`, `6.25`, and `true`, each on its own line. |

Negative cases include invalid UTF-8, invalid Unicode escapes, multi-scalar
characters, mixed numeric operands, out-of-range floats, unknown or cyclic
aliases, and loop exits outside loops. Native integration also compares raw
stdout bytes for strings with embedded NUL. The guide's 12 local links were
checked against repository files.

Next incomplete milestone is M2 parser conformance, beginning with additional
declarations and compound type syntax. Modules, collection semantics, distinct
types, object/generic types, managed runtime, concurrency, FFI and the complete
standard library remain open.

## Native compiler slice

Implemented a single-file native pipeline through AST, name resolution, type
checking, HIR, verified MIR, textual LLVM IR, and host linking. Added
functions, recursion, local scopes, typed declarations, assignment, branches,
loops, supported integer and Boolean expressions, and static string printing.
The lexer now recognizes radix prefixes, digit separators and decimal float
spelling. Native floating-point values, character escapes and documentation
comment tokens are still pending. [DEC-025](docs/DECISIONS.md#dec-025--native-compiler-conventions)
records the current integer, function entry, literal and backend contracts.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev` and `cmake --build --preset dev` | Configured and built using the cached GoogleTest source override. |
| `ctest --preset dev --output-on-failure` | 17/17 passed, including 15 GoogleTest cases and two CLI suites. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 analyzed 17 translation units, exited 0 and emitted 351 warning lines. |
| `cmake --preset release` and `cmake --build --preset release` | Configured and built using the cached GoogleTest source override. |
| `ctest --test-dir build/release --output-on-failure` | 17/17 passed. |
| `cmake -S . -B build/native-frontend -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF -DSTALIUM_NATIVE_CLANG=STALIUM_NATIVE_CLANG-NOTFOUND` and `cmake --build build/native-frontend` | All targets built with no native clang driver or LLVM SDK configured. |
| `build/native-frontend/compiler/staliumc check examples/hello.stl` | Exit 0 without the native tool configured. |
| `build/dev/compiler/staliumc run examples/hello.stl` | Printed `Hello, Stalium!` and exited 0. |
| `build/dev/compiler/staliumc build examples/hello.stl -o build/stalium-hello`, `file build/stalium-hello`, and `build/stalium-hello` | Produced an ARM64 Mach-O that printed `Hello, Stalium!` and exited 0. |

Native toolchain: `/usr/bin/clang` resolves to Apple clang 21.0.0 on host
triple `arm64-apple-darwin25.6.0`. Clang consumes textual LLVM IR and links
using the host SDK. No `LLVMConfig.cmake` or LLVM development library is
configured. The in-process API spike (ST-052) is still open.

End-to-end tests executed forward calls, recursion, loops, branches,
short-circuit evaluation, and integer division boundaries. They also checked
source-located errors, observable exit status, output paths containing
spaces, failed build preservation and rejection of source overwrites.
Additional lexer, parser, scope and MIR tests verify the representation
and error boundaries separately.

Next: finish ST-014 through ST-016, extend parser conformance to declarations,
types and modules, then connect object representation, runtime and GC,
async, FFI and the standard library. The single-file native executable
path is working. Full language release acceptance remains open.

## M0 baseline

ST-001 through ST-009 are complete. The [M0 plan](docs/M0_PLAN.md) covers the
compiler libraries, lexical CLI, tests, and developer tools. Source spans,
diagnostic rendering, the token model, and the bootstrap scanner are
implemented. The back-end, runtime, and front-end targets beyond the lexer
retain their staged implementation milestones.

## Validation evidence

The development host was macOS 26.7.3 ARM64. `clang++ --version` reported
Apple Clang 21.0.0 (clang-2100.1.1.101), target `arm64-apple-darwin25.6.0`.
No Git metadata, LLVM development configuration or llvm-config executable
was found. CMake, Ninja, clang-tidy and GoogleTest were initially absent.
After staging dependencies under `/private/tmp`, the versions used were
CMake 3.31.10, Ninja 1.11.1.git.kitware.jobserver-1, and GoogleTest 1.17.0.
`xcrun clang-format --version` reported Apple clang-format 21.0.0
(clang-2100.1.1.101). The pinned GoogleTest archive's SHA-256 matched the CMake
dependency declaration. Test configurations used the unpacked source override.

| Command | Observed result |
| --- | --- |
| `cmake --preset dev -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/private/tmp/stalium-m0-gtest/googletest-1.17.0 -USTALIUM_CLANG_FORMAT -DSTALIUM_CLANG_TIDY=/private/tmp/stalium-m0-tidy22/clang_tidy/data/bin/clang-tidy` | Configured with LLVM disabled. |
| `cmake --build --preset dev` | Built successfully with `-std=c++20`. |
| `ctest --preset dev --output-on-failure` | 9/9 passed, including 8 GoogleTest cases and the CLI suite. |
| `cmake --build --preset dev --target format-check` | Passed. |
| `cmake --build --preset dev --target lint` | clang-tidy 22.1.8 analyzed 15 translation units, exited 0, and emitted 92 warning lines under the existing advisory checks. |
| `cmake --preset release -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/private/tmp/stalium-m0-gtest/googletest-1.17.0` | Configured with LLVM disabled. |
| `cmake --build --preset release` | Built all targets. GoogleTest emitted one Apple Clang character-conversion warning in its own header. |
| `ctest --test-dir build/release --output-on-failure` | 9/9 passed. |
| `cmake -S . -B build/m0-no-llvm -G Ninja -DSTALIUM_BUILD_TESTS=OFF -DSTALIUM_ENABLE_LLVM=OFF` and `cmake --build build/m0-no-llvm` | Configured and built without LLVM or GoogleTest. |
| `build/dev/compiler/staliumc tokens examples/hello.stl` | Exit 0, 11 rows including EOF. |
| `build/dev/compiler/staliumc check examples/hello.stl` and `build/m0-no-llvm/compiler/staliumc check examples/hello.stl` | Both exited 0 with no output. |
| `clang++ -std=c++20 -Icompiler/include -Iruntime/include -x c++ -fsyntax-only -` | Each of the five public headers compiled in its own translation unit. |

The initial configure reproduced the missing diagnostic source. Before
implementation the CLI reported the bootstrap placeholder and the new unit
tests failed to compile against the scaffold APIs. The first integrated test
run caught a directory input treated as an empty file on macOS. The driver
now requires a regular source file, and the regression passes.
clang-tidy 21.1.6 produced `missing '(' after '__has_feature'` with the host
SDK. The full lint run above used 22.1.8 without changes to the lint checks.
The release acceptance reference to Rust's Clippy was aligned with the
existing C++20 and clang-tidy decision.

## Original M0 handoff

Start M1 at ST-010 by freezing the token and span contract in conformance
tests. Continue with identifier and keyword coverage and longest-match cases
(ST-011/012), full numeric grammar and escape/character validation
(ST-013/014), comment representation (ST-015), and golden and malformed-input
suites (ST-016). LLVM version selection and executable code generation remain
at ST-052 and later.
