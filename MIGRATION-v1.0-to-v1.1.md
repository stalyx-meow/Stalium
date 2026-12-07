# Migration from v1.0 to v1.1

- Replaced Rust/Cargo compiler scaffold with C++20/CMake/Ninja.
- Replaced Cargo workspace instructions and tasks with CMake targets and C++ tasks.
- Kept language design documents and accepted DEC outcomes.
- Kept LLVM as backend direction, but deferred LLVM version selection until host inspection.
- Rewrote Codex startup instructions to begin with CMake workspace validation and M0 C++ bootstrap.
- No language-level semantic decision was intentionally changed by this migration.
