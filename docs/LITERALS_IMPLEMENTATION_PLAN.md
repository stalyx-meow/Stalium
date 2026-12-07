# Literal and documentation implementation plan

1. Complete ST-014 through ST-016. Validate UTF-8, decode escapes and
   Unicode scalars, preserve documentation comments as tokens, and add
   positive and recovery tests through the lexer and driver.
2. Carry decoded values through the AST and HIR. Add native Char and
   Float64 values, comparisons and floating-point arithmetic. Preserve
   embedded zero bytes when printing static strings. Exercise diagnostics
   and executable output independently.
3. Add transparent aliases and innermost loop targets through parser,
   semantic analysis and MIR. Exercise forward and cyclic aliases and
   invalid loop exits as native CLI cases.
4. Write the language manual in Chinese. Cover the implemented grammar,
   operator and type behavior and command-line workflow. Compile and run
   the manual's executable examples as part of the test suite.
5. Run debug and release builds and tests, formatting, and static analysis.
   Record the separately tracked task status and observed outcomes.
