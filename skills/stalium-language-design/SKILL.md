# Skill: Stalium Language Design

Before proposing syntax or semantics:
1. Read `docs/LANGUAGE_SPEC.md`, `docs/DECISIONS.md`, and `docs/OPEN_ISSUES.md`.
2. Preserve confirmed decisions.
3. Use `interface` as the public abstraction keyword.
4. Keep `T[]`, `Map<K,V>` map literals, `Set<T>` set literals, `use`, `use distinct`, and `import as`.
5. Identify whether a proposal is syntax, static semantics, runtime behavior, or tooling.
6. Add positive and negative examples.
7. If semantics are open, write an issue instead of guessing.
8. Update grammar, spec, tests, and decision register together.
