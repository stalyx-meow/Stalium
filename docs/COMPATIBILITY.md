# Stalium compatibility policy

The compiler release, language revision and package compatibility line are
reported by `staliumc --version`. The first supported source baseline in
this policy is language `0.1.0`, on package compatibility line `0.1`.

| Version | Meaning |
| --- | --- |
| Compiler `0.1.0` | Version of the compiler and matching runtime distribution. CMake defines the compiler release version. |
| Language `0.1.0` | Source-language behavior covered by the specification and release conformance tests. |
| Package line `0.1` | Packages declare this line and their minimum compiler release in their release metadata. Source is rebuilt with the consuming toolchain. |

## Source compatibility

A patch release on a language line preserves documented behavior covered by
that line. Corrections for compiler bugs, safety issues and invalid programs
may change observed behavior. Changes to diagnostics can adjust wording while
preserving the documented analysis and exit status. A pre-1.0 minor revision
may change syntax or semantics. Document each incompatible change and its
migration in the release notes. Starting with language 1.0, incompatible
changes require a new major version.

Only features documented as implemented form the source compatibility
baseline. A release must run the existing regression suite and the source and
native conformance profiles where supported. Keep representative fixtures
from earlier patch releases to catch unintentional regressions.

## Source packages and binary interfaces

A pre-1.0 package is a source distribution. Its release metadata records the
package version, the exact language compatibility line and the minimum
compiler version. For example, a package declaring line `0.1` with minimum
compiler `0.1.0` is eligible for a `0.1` toolchain at version `0.1.0` or later.
Package releases should identify dependency versions and content hashes so the
same inputs can be reconstructed. Package authors bump their own version for
API changes and document their supported targets.

The current compiler consumes imported source files. Package selection and
lockfile enforcement are future package-manager features. The compatibility
line reports the policy that package tooling will consume. The startup bundle
manifest versions the historical Codex design handoff independently.

Use the compiler and runtime from the same distribution to build and link
native Stalium code. The generated calling convention, type layouts, GC
metadata and runtime ABI are internal. The supported scalar `extern "C"`
interface follows the target platform C ABI. Rebuild Stalium dependencies
from source when changing toolchain releases.
