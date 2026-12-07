# M2 parser and native array implementation

- Extend the span-carrying AST and recursive-descent parser with compound
  types, function signatures, module/import and type declarations. Confirm
  generic closers are split only in type context. Check representative
  syntax and recovery through parser tests and the CLI.
- Parse array, map and set literals, calls, member access and indexes.
  Verify collection delimiters, nesting, trailing commas and brace
  disambiguation in statement contexts.
- Lower a read-only native Int array subset to static LLVM data with
  explicit lengths and checked indexing. Keep declarations and expressions
  whose semantics are pending out of code generation, with source-located
  diagnostics.
- Update the Chinese guide and run its examples under CTest. Run the dev and
  release suites, formatter and clang-tidy, and update TASKS and PROGRESS.

### Native match slice (ST-020, ST-023, ST-042, ST-044)

Add source-spanned arms to the parser and require a parenthesized subject.
Type-check Bool, plain nominal enum, Option<Int> and Result<Int, String>
patterns, with branch-local payload names. Lower a single subject evaluation
and exhaustive typed branches through HIR to the existing MIR control flow.
Exercise syntax, diagnostics and native execution, then run the project build,
test, formatting and lint targets.

Extend the Pratt table with integer bitwise and exponentiation operators
(ST-024). Verify associativity, mixed precedence, operand diagnostics and
native overflow behavior.

Accept non-associative integer ranges as direct `for` iterables. Lower
both forms through typed HIR with bounds evaluated left to right once,
loop control preserved and the inclusive upper endpoint handled without
incrementing past Int.max.

### M2 and M4 combined acceptance

Complete the syntax AST and precedence suite first. Add conditional expressions
with lazy typed branches, compound assignment, and the remaining structured
statement syntax. Exercise syntax recovery and snapshot representative trees.
Keep the parser reusable by the LLVM-free frontend. Check each reserved syntax
independently against the documented grammar.

Complete M4 using canonical type identity and typed semantic tests for every
family. Establish representation and checking before nominal and generic
operations. Verify native-supported features through build/run and test
diagnostics for invalid types. Collect all M2/M4 acceptance evidence, including
the Chinese language reference, in one delivery.

### M2 acceptance closure

- Record full spans for parameters, generic parameters, and grouped imports.
- Parse match patterns separately from value expressions. Retain the
  existing expression arena for pattern nodes consumed by semantic analysis.
- Parse compound casts and type tests with expression-aware angle and suffix
  boundaries. Preserve comparison, shift, conditional, and propagation
  parsing. Validate unsafe dereference as syntax and keep its checker
  diagnostic until the runtime feature is implemented.
- Assert successful and malformed cases in the parser suite and run every
  checked-in example through the parse command. Run the dev, release,
  and LLVM-enabled suites, formatting, and lint.
