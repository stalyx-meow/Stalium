# Planned Developer Toolchain (DEC-024 proposal)

Planned scope, not separately frozen language semantics.

- Formatter: clang-format with repository-pinned style.
- LSP: C++ implementation using a maintained LSP library or protocol layer; choose after a small compatibility spike.
- Debugger: LLDB/GDB integration through debug info and standard protocols.
- Test runner: Stalium-specific test discovery/reporting, backed by GoogleTest for compiler tests.
- Documentation generator: extract doc comments and render Markdown/HTML.
- CLI: init, check, build, run, test, fmt, doc, clean, toolchain.

Reuse mature debugger infrastructure. Keep language-specific behavior in compiler APIs.
