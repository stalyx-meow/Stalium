# Skill: Stalium Compiler Engineering

Use small, independently testable compiler stages.
- Lexer/parser must not depend on LLVM.
- Preserve source spans through AST/HIR/MIR.
- Use canonical type IDs and explicit conversion/assignability rules.
- Add positive and negative conformance fixtures.
- Use Pratt parsing for expressions only after tokenization rules are tested.
- Verify MIR invariants before code generation.
- Do not add LLVM dependency until the backend spike.
- Never claim generated code works without compiling and executing it.
