function(expect_cli command input expected_result expected_out expected_err)
  execute_process(COMMAND "${COMPILER}" "${command}" "${input}"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT result STREQUAL expected_result OR NOT out MATCHES "${expected_out}"
      OR NOT err MATCHES "${expected_err}")
    message(FATAL_ERROR "${command} ${input}: exit ${result}, stdout=[${out}], stderr=[${err}]")
  endif()
endfunction()

# configure_file writes the requested newline bytes on every host.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/m0-invalid.in" "ok\n$ \"open\nnext\n")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/m0-invalid.in"
  "${CMAKE_CURRENT_BINARY_DIR}/m0-invalid.stl" @ONLY NEWLINE_STYLE CRLF)
set(invalid "${CMAKE_CURRENT_BINARY_DIR}/m0-invalid.stl")
foreach(example IN ITEMS hello import_alias collections)
  expect_cli(tokens "${EXAMPLES}/${example}.stl" 0 "EndOfFile" "^$")
endforeach()
expect_cli(tokens "${EXAMPLES}/hello.stl" 0 "Keyword.*fn.*EndOfFile" "^$")
expect_cli(tokens "${invalid}" 1 "Invalid.*next.*EndOfFile" "m0-invalid.stl:2:1: error:")
expect_cli(check "${invalid}" 1 "^$" "m0-invalid.stl:2:1: error:.*m0-invalid.stl:2:3: error:")
expect_cli(check "${invalid}.missing" 2 "^$" "cannot open")
expect_cli(check "${EXAMPLES}" 2 "^$" "cannot read|cannot open")
expect_cli(check "${EXAMPLES}/hello.stl" 0 "^$" "^$")
expect_cli(unknown "${EXAMPLES}/hello.stl" 2 "^$" "usage:")
execute_process(COMMAND "${COMPILER}" check RESULT_VARIABLE argc_result ERROR_VARIABLE argc_err)
if(NOT argc_result STREQUAL "2" OR NOT argc_err MATCHES "usage:")
  message(FATAL_ERROR "missing file argument was not rejected")
endif()

set(golden_source "${CMAKE_CURRENT_BINARY_DIR}/lexical-golden.stl")
file(WRITE "${golden_source}" [=[/** doc */ fn f() { println('\n') }]=])
execute_process(COMMAND "${COMPILER}" tokens "${golden_source}"
  RESULT_VARIABLE golden_status OUTPUT_VARIABLE golden_output ERROR_VARIABLE golden_error)
set(golden_expected [=[1:1 [0,10) DocComment "/** doc */"
1:12 [11,13) Keyword "fn"
1:15 [14,15) Identifier "f"
1:16 [15,16) Punctuation "("
1:17 [16,17) Punctuation ")"
1:19 [18,19) Punctuation "{"
1:21 [20,27) Identifier "println"
1:28 [27,28) Punctuation "("
1:29 [28,32) CharacterLiteral "'\\n'"
1:33 [32,33) Punctuation ")"
1:35 [34,35) Punctuation "}"
1:36 [35,35) EndOfFile ""
]=])
if(NOT golden_status STREQUAL "0" OR NOT golden_output STREQUAL golden_expected
   OR NOT golden_error STREQUAL "")
  message(FATAL_ERROR "Token output differs from the golden result:\n${golden_output}${golden_error}")
endif()

foreach(example IN ITEMS hello collections import_alias)
  expect_cli(parse "${EXAMPLES}/${example}.stl" 0 "^$" "^$")
endforeach()
expect_cli(check "${EXAMPLES}/collections.stl" 1 "^$" "println expects")
expect_cli(check "${EXAMPLES}/import_alias.stl" 1 "^$" "cannot resolve import")

foreach(header IN ITEMS "if true" "while true" "for value in [1]" "if (true) {} else if true")
  set(unparenthesized "${CMAKE_CURRENT_BINARY_DIR}/unparenthesized.stl")
  file(WRITE "${unparenthesized}" "fn main() { ${header} {} }\n")
  expect_cli(parse "${unparenthesized}" 1 "^$" "error: expected '\\('")
endforeach()

set(structured "${CMAKE_CURRENT_BINARY_DIR}/structured.stl")
file(WRITE "${structured}" [=[
fn work() {
    defer release()
    defer { release() }
    unsafe { ffi() }
    try {
        throw failure()
    } catch (problem: Error) {
        report(problem)
    } catch {
        recover()
    } finally {
        finalize()
    }
}
]=])
expect_cli(parse "${structured}" 0 "^$" "^$")
file(WRITE "${structured}" "fn work() { try {} catch problem {} }\n")
expect_cli(parse "${structured}" 1 "^$" "error: expected '\\('")
file(WRITE "${structured}" "fn work() { try {} }\n")
expect_cli(parse "${structured}" 1 "^$" "try requires a catch or finally")

set(structural "${CMAKE_CURRENT_BINARY_DIR}/canonical-structural.stl")
file(WRITE "${structural}" [=[
use Item = Int
use Rows = Item[][]
fn pass(rows: Rows) -> Array<Array<Int>> { return rows }
fn shaped(value: Map<String, Set<Bool>>) -> Map<String, Set<Bool>> { return value }
fn handle(callback: (Rows) -> Bool) -> (Array<Array<Int>>) -> Bool { return callback }
fn algebraic(value: Result<Option<String>, Rows>) -> Result<Option<String>, Int[][]> { return value }
fn nullable(rows: Array<Bool>?) -> Bool[]? { return rows }
fn main() {}
]=])
expect_cli(check "${structural}" 0 "^$" "^$")
expect_cli(build "${structural}" 1 "^$" "native code generation does not support type")
file(WRITE "${structural}" [=[
fn pass(rows: Int[][]) -> Float64[][] { return rows }
]=])
expect_cli(check "${structural}" 1 "^$" "return type: expected Array<Array<Float64>>, found Array<Array<Int>>")
file(WRITE "${structural}" "fn broken(rows: Map<Int>) {}\n")
expect_cli(check "${structural}" 1 "^$" "Map expects 2 type arguments")

set(structural_dir "${CMAKE_CURRENT_BINARY_DIR}/structural-modules")
file(MAKE_DIRECTORY "${structural_dir}")
file(WRITE "${structural_dir}/library.stl" [=[
module library
public fn rows(value: Int[][]) -> Int[][] { return value }
]=])
file(WRITE "${structural_dir}/main.stl" [=[
import library as lib
fn main() {}
]=])
expect_cli(check "${structural_dir}/main.stl" 0 "^$" "^$")
expect_cli(build "${structural_dir}/main.stl" 1 "^$"
  "library.stl:2:[0-9]+: error: native code generation does not support type")

set(lambda "${CMAKE_CURRENT_BINARY_DIR}/lambda.stl")
file(WRITE "${lambda}" [=[
fn work() {
    const increment = (value: Int) => value + 1
    const noop = () => 0
    const consume = move resource
    const matches = resource is Resource
}
]=])
expect_cli(parse "${lambda}" 0 "^$" "^$")
expect_cli(check "${lambda}" 1 "^$" "move is not supported")

set(generic_values "${CMAKE_CURRENT_BINARY_DIR}/generic-values.stl")
file(WRITE "${generic_values}" [=[
fn extract(values: Array<String>) -> String { return values[0] }
fn search(values: Map<Int, String>) -> Bool { return values.contains(3) }
fn member(values: Set<Int>) -> Bool { return values.contains(2) }
fn main() {
    const strings: String[] = ["value"]
    const table: Map<Int, String> = {3: extract(strings)}
    const seen = Set {1, 2}
    const found: Bool = search(table) && member(seen)
    const info: String = table[3]
    const count: Int = table.length + strings.length + seen.length
    const payload: Option<String> = Some(info)
    const some: String = payload.value
    const empty: Option<String> = None
    const result: Result<String, Int> = Err(1)
    const error: Int = result.error
}
]=])
expect_cli(check "${generic_values}" 0 "^$" "^$")
expect_cli(build "${generic_values}" 1 "^$" "native code generation does not support type")
file(WRITE "${generic_values}" "fn bad(values: Array<String>) -> Int { return values[0] }\n")
expect_cli(check "${generic_values}" 1 "^$" "return type")
file(WRITE "${generic_values}" "fn bad() -> Option<String> { return Some(1) }\n")
expect_cli(check "${generic_values}" 1 "^$" "constructor argument type")

set(algebraic_values "${CMAKE_CURRENT_BINARY_DIR}/algebraic-values.stl")
file(WRITE "${algebraic_values}" [=[
use Failure = String
fn convert(input: Result<Int, Failure>) -> Result<Bool, String> {
    return Ok(input? > 0)
}
fn measure(input: Array<Bool>?) -> Option<Int> { return input?.length }
]=])
expect_cli(check "${algebraic_values}" 0 "^$" "^$")
file(WRITE "${algebraic_values}" [=[
use distinct Failure = String
fn bad(input: Result<Int, Failure>) -> Result<Int, String> { return Ok(input?) }
]=])
expect_cli(check "${algebraic_values}" 1 "^$" "Result propagation requires the same error type")
file(WRITE "${algebraic_values}" "fn bad(input: Int[]) { const value = input?.length }\n")
expect_cli(check "${algebraic_values}" 1 "^$" "safe member access requires a nullable receiver")
file(WRITE "${algebraic_values}" "fn bad(input: Int[]?) { const value = input?.missing }\n")
expect_cli(check "${algebraic_values}" 1 "^$" "unsupported member 'missing'")
file(WRITE "${algebraic_values}" "fn bad(input: Int?) {}\n")
expect_cli(check "${algebraic_values}" 1 "^$" "nullable types require a reference payload")
file(WRITE "${algebraic_values}" [=[
class Entry { public name: String; public next: Entry? }
class Box<T> { public value: T }
fn getName(input: Entry?) -> String? { return input?.name }
fn nextName(input: Entry?) -> String? { return input?.next?.name }
fn genericName(input: Box<String>?) -> String? { return input?.value }
fn genericCount(input: Box<Int>?) -> Option<Int> { return input?.value }
fn wrapped() -> Option<String?> { return Some(null) }
]=])
expect_cli(check "${algebraic_values}" 0 "^$" "^$")
file(WRITE "${algebraic_values}" "fn bad() -> String? { return None }\n")
expect_cli(check "${algebraic_values}" 1 "^$" "None requires an Option context")

set(never "${CMAKE_CURRENT_BINARY_DIR}/never.stl")
file(WRITE "${never}" [=[
fn idle() -> Never { loop { continue } }
fn stop() -> Never { idle() }
fn number() -> Int { return stop() }
fn maybe(stopNow: Bool) -> Int {
    if (stopNow) { stop() } else { return 1 }
}
]=])
expect_cli(check "${never}" 0 "^$" "^$")
file(WRITE "${never}" "fn bad() -> Never { loop { break } }\n")
expect_cli(check "${never}" 1 "^$" "function may exit without returning a value")
file(WRITE "${never}" "fn bad() -> Never { return 1 }\n")
expect_cli(check "${never}" 1 "^$" "return type: expected Never, found Int")
file(WRITE "${never}" "fn bad(value: Never) {}\n")
expect_cli(check "${never}" 1 "^$" "Never cannot be stored as a value")

set(payload_enum "${CMAKE_CURRENT_BINARY_DIR}/payload-enum.stl")
file(WRITE "${payload_enum}" [=[
enum Event { Empty, Change(String, Int) }
fn event() -> Event { return Event.Change("name", 1) }
fn count(value: Event) -> Int {
    match (value) {
        Event.Change(label, count) => return count
        Empty => return 0
    }
}
fn main() { const amount: Int = count(event()) }
]=])
expect_cli(check "${payload_enum}" 0 "^$" "^$")
file(WRITE "${payload_enum}" "enum Event { Change(String, Int) }\nfn event() -> Event { return Event.Change(1, 2) }\n")
expect_cli(check "${payload_enum}" 1 "^$" "enum payload type")
file(WRITE "${payload_enum}" "enum Event { Change(String, Int) }\nfn bad(value: Event) { match (value) { Change(label) => {} } }\n")
expect_cli(check "${payload_enum}" 1 "^$" "enum pattern expects 2 payload bindings")

set(generics "${CMAKE_CURRENT_BINARY_DIR}/generic-conformance.stl")
file(WRITE "${generics}" [=[
interface Display {}
class Item: Display {}
interface Source<out T> { fn get() -> T }
class Concrete: Source<Item> { fn get() -> Item { return this.value } value: Item }
class Box<T: Display> { value: T }
fn identity<T>(value: T) -> T { return value }
fn first<T>(items: Array<T>) -> T { return items[0] }
fn pass(value: Box<Item>) -> Box<Item> { return identity(value) }
fn main() {
    const value: Int = identity(7)
    const text: String = first(["text"])
}
]=])
expect_cli(check "${generics}" 0 "^$" "^$")
expect_cli(build "${generics}" 1 "^$" "native code generation does not support")
file(WRITE "${generics}" [=[
interface Display {}
class Box<T: Display> { value: T }
fn bad(value: Box<Int>) {}
]=])
expect_cli(check "${generics}" 1 "^$" "does not satisfy.*Display")
file(WRITE "${generics}" [=[
fn repeat<T>(left: T, right: T) -> T { return left }
fn main() { const value = repeat(1, "text") }
]=])
expect_cli(check "${generics}" 1 "^$" "no overload matches")
file(WRITE "${generics}" [=[
interface Display {}
class Item: Display {}
interface Source<out T> { fn get() -> T }
interface Sink<in T> { fn put(value: T) }
fn covariant(value: Source<Item>) -> Source<Display> { return value }
fn contravariant(value: Sink<Display>) -> Sink<Item> { return value }
fn requires<T: Display>(value: T) -> T { return value }
fn forward<T: Display>(value: T) -> T { return requires(value) }
]=])
expect_cli(check "${generics}" 0 "^$" "^$")
file(WRITE "${generics}" [=[
interface Display {}
fn requires<T: Display>(value: T) -> T { return value }
fn main() { const value = requires(1) }
]=])
expect_cli(check "${generics}" 1 "^$" "does not satisfy interface bound Display")

set(callables "${CMAKE_CURRENT_BINARY_DIR}/callables.stl")
file(WRITE "${callables}" [=[
fn withDefault(value: Int = 2) -> Int { return value }
fn identity<T>(value: T) -> T { return value }
fn apply(callable: (Int) -> Int, n: Int) -> Int { return callable(n) }
fn main() {
    const label: String = "captured"
    const read: () -> String = () => label
    const text: String = read()
    const intIdentity: (Int) -> Int = identity
    const checked: Int = intIdentity(1)
    const assigned: Int = apply((n: Int) => n + 1, withDefault())
}
]=])
expect_cli(check "${callables}" 0 "^$" "^$")
expect_cli(build "${callables}" 1 "^$" "native code generation does not support")
file(WRITE "${callables}" "fn bad(value: Int = false) {}\n")
expect_cli(check "${callables}" 1 "^$" "default argument type")
file(WRITE "${callables}" "fn bad(f: (Int) -> Int) { f(false) }\n")
expect_cli(check "${callables}" 1 "^$" "argument type")

set(generic_enum "${CMAKE_CURRENT_BINARY_DIR}/generic-enum.stl")
file(WRITE "${generic_enum}" [=[
enum Choice<T> { Empty, Item(T) }
fn selected() -> Choice<String> { return Choice.Item("text") }
fn empty() -> Choice<String> { return Choice.Empty }
fn value(choice: Choice<String>) -> String {
    match (choice) {
        Choice.Item(payload) => return payload
        Empty => return "empty"
    }
}
fn main() { const inferred = Choice.Item(1) }
]=])
expect_cli(check "${generic_enum}" 0 "^$" "^$")
file(WRITE "${generic_enum}" [=[
enum Choice<T> { Item(T) }
fn bad() -> Choice<String> { return Choice.Item(1) }
]=])
expect_cli(check "${generic_enum}" 1 "^$" "enum payload type")
file(WRITE "${generics}" [=[
interface Display {}
fn choice<T: Display>(value: T) -> Bool { return false }
fn choice<T>(value: Array<T>) -> Bool { return true }
fn main() { const selected: Bool = choice([1]) }
]=])
expect_cli(check "${generics}" 0 "^$" "^$")
