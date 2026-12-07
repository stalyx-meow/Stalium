# Module and native runtime implementation

1. Test grouped and member imports, qualified function/type names, exports,
   initialization-free import cycles, diagnostic source selection, and native
   execution across files.
2. Load source modules by a fixed root and bind their imports before collecting
   signatures. Resolve function and transparent alias names in their
   declaring modules. Lower calls to globally stable IDs for one executable.
3. Add the first explicit native runtime ABI and use it for dynamically
   populated integer arrays. Check allocation, bounds, lifetime, and argument
   evaluation order through native tests.
4. Update the language guide, decision register, and verification records.
   Run both build presets, tests, formatter and static analysis.
