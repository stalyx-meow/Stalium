# M0 implementation plan

1. ST-001/002/007. Record host, compiler and dependency discovery. Restore the
   CMake target graph and register GoogleTest and CLI tests. Verify the dev
   preset builds all targets with LLVM disabled.
2. ST-003/004. Keep the existing source API and add source-line access and
   structured diagnostics. Test empty input, EOF and out-of-bounds offsets,
   LF/CRLF, byte columns, diagnostic severity, and source highlighting.
3. ST-005/006. Implement a shared scanner for the examples and CLI, covering
   identifiers, known keywords, decimal integers, quotes, comments, and
   documented punctuation/operators. Assert byte spans, a terminal EOF,
   recovery after bad bytes and unterminated quotes, and CLI exit status and
   streams. Reserve full literal and comment conformance for M1.
4. ST-008/009. Wire clang-format and clang-tidy across first-party C++ sources
   and verify all available preset commands. Record actual evidence in TASKS
   and PROGRESS, including any unavailable checks.
