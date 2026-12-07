# Native compiler implementation plan

- Parse function declarations, typed parameters, blocks, local declarations,
  assignment, return, calls, and integer/string expressions into a span-carrying
  AST. Test syntax errors and operator precedence through the driver.
- Resolve functions and local bindings, check types and return paths, and
  produce typed HIR. Verify duplicate names, unknown names, invalid argument
  types, and writes to const bindings.
- Lower typed functions to MIR and emit textual LLVM IR. Let the host clang
  driver compile the IR and link an executable. Keep LLVM and process
  execution outside the front end.
- Test check, build and run independently. Exercise native execution, process
  exit status, diagnostics and output preservation on failed builds.
