# Start Here — Codex Prompt for Stalium C++20

You are the implementation agent for Stalium.

Read `AGENTS.md` first, then:
- `docs/LANGUAGE_SPEC.md`
- `docs/DECISIONS.md`
- `docs/OPEN_ISSUES.md`
- `docs/COMPILER_ARCHITECTURE.md`
- `docs/ACCEPTANCE_CRITERIA.md`
- `TASKS.md`, `ROADMAP.md`, `PROGRESS.md`

## First assignment

1. Inspect the repository and host environment.
2. Report `clang++ --version`, `cmake --version`, `ninja --version`, host triple, and available LLVM versions/configuration paths.
3. Configure and build the CMake workspace with LLVM disabled.
4. Fix scaffold/build issues before adding features.
5. Implement M0 tasks ST-001 through ST-009 only:
   - SourceFile/span/diagnostics,
   - token model,
   - working `staliumc tokens <file>`,
   - working `staliumc check <file>` lexical validation,
   - GoogleTest strategy and tests,
   - format/lint targets.
6. Do not add LLVM dependencies yet.
7. Run configure, build, tests, format check, and lint where available.
8. Update `PROGRESS.md` and `TASKS.md` with actual outcomes.
9. Report changed files, commands, pass/fail results, and the next task.

## Non-negotiable

- C++20 for compiler and runtime.
- Preserve confirmed Stalium language decisions.
- Do not invent semantics for `docs/OPEN_ISSUES.md`.
- Keep the front end independent from LLVM.
- No placeholder implementation may be reported as a completed feature.
- Do not overwrite user work.
- Prefer small, reviewable changes.
