set(root "${CMAKE_CURRENT_BINARY_DIR}/modules-test")
file(MAKE_DIRECTORY "${root}/lib" "${root}/second")
file(WRITE "${root}/lib/math.stl" [=[
module lib.math
import second.tools as tools
public use Count = Int
public use distinct Ticket = Count
public enum Signal { Ready, Done }
use InternalCount = Count
fn privateStep(value: InternalCount) -> Int { return value + 1 }
public fn twice(value: Count) -> Count { return tools.doubleIt(privateStep(value)) }
public fn twice(value: String) -> String { return value }
fn twice(value: Bool) -> Bool { return value }
public fn shift(value: Int) -> Int { return value << 1 }
]=])
file(WRITE "${root}/second/tools.stl" [=[
module second.tools
import lib.math.{Count}
public fn doubleIt(value: Count) -> Int { return value * 2 }
fn main() { println("wrong entry") }
]=])
file(WRITE "${root}/main.stl" [=[
module main
import lib.math as math
import lib.math.{twice as bump, Count}
import lib.math.shift as doubleShift
fn main() {
    const a: Count = bump(9)
    const b: math.Count = math.twice(4)
    println(a + b + doubleShift(3))
    println(bump("overload"))
    println(math.Signal.Ready != math.Signal.Done)
    const ticket: math.Ticket = 12 as math.Ticket
    println(ticket as Int)
}
]=])

function(expect command name expected_status expected_output expected_error)
  execute_process(COMMAND "${COMPILER}" "${command}" "${root}/${name}.stl"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  string(REPLACE "\\" "/" error "${error}")
  if(NOT status STREQUAL expected_status OR NOT output MATCHES "${expected_output}"
      OR NOT error MATCHES "${expected_error}")
    message(FATAL_ERROR "${name}: exit ${status}, stdout=[${output}], stderr=[${error}]")
  endif()
endfunction()
expect(check main 0 "^$" "^$")
if(NATIVE)
  expect(run main 0 "^36\noverload\ntrue\n12\n$" "^$")
endif()
file(WRITE "${root}/private.stl" "import lib.math.privateStep\nfn main() {}\n")
expect(check private 1 "^$" "private.stl:1:[0-9]+: error:.*not public")
file(WRITE "${root}/private-type.stl" "import lib.math as math\nfn f(n: math.InternalCount) {}\n")
expect(check private-type 1 "^$" "private-type.stl:2:[0-9]+: error:.*not public")
file(WRITE "${root}/missing.stl" "import lib.no_such_module\nfn main() {}\n")
expect(check missing 1 "^$" "missing.stl:1:1: error:.*cannot resolve import")
file(WRITE "${root}/duplicate.stl" "import lib.math.{twice as f, shift as f}\nfn main() {}\n")
expect(check duplicate 1 "^$" "duplicate import binding")
file(WRITE "${root}/lib/bad.stl" "module lib.bad\npublic fn bad() -> Int { return true }\n")
file(WRITE "${root}/bad-library.stl" "import lib.bad as bad\nfn main() {}\n")
expect(check bad-library 1 "^$" "lib/bad.stl:2:[0-9]+: error: return type")
file(WRITE "${root}/lib/conflict.stl" "module lib.conflict\npublic private fn get() -> Int { return 1 }\n")
file(WRITE "${root}/conflict.stl" "import lib.conflict as conflict\nfn main() {}\n")
expect(check conflict 1 "^$" "conflict.stl:2:[0-9]+: error: conflicting visibility modifiers")
file(WRITE "${root}/lib/wrong.stl" "module lib.different\npublic fn value() -> Int { return 1 }\n")
file(WRITE "${root}/wrong.stl" "import lib.wrong\nfn main() {}\n")
expect(check wrong 1 "^$" "lib/wrong.stl:1:1: error: module declaration does not match")

file(WRITE "${root}/private-overload.stl" "import lib.math.twice
fn main() { twice(true) }
")
expect(check private-overload 1 "^$" "no overload matches the argument types")

file(WRITE "${root}/lib/contracts.stl" [=[
module lib.contracts
public interface Readable { fn read() -> Int }
public interface Cached : Readable { fn read() -> Int { return 10 } }
public class Base { value: String }
interface Internal { fn hide() }
]=])
file(WRITE "${root}/nominal-valid.stl" [=[
import lib.contracts.{Base, Cached, Readable}
class One : Base, Cached { init(text: String) { this.value = text } }
interface Left : Cached {}
interface Right : Cached {}
class Diamond : Left, Right {}
class Two : Readable { public fn read() -> Int { return 12 } }
interface Alternate : Readable { fn read() -> Int { return 18 } }
interface Preferred : Cached { fn read() -> Int { return 14 } }
class Explicit : Cached, Alternate { fn read() -> Int { return 16 } }
class Specific : Cached, Preferred {}
enum Message { Value(Int), Failure(String), End }
fn pass(value: Message) -> Message { return value }
fn useOne(value: One) -> One { return value }
fn main() {}
]=])
expect(check nominal-valid 0 "^$" "^$")
expect(build nominal-valid 1 "^$" "native code generation does not support type")

file(WRITE "${root}/nominal-private.stl" "import lib.contracts.Internal\nclass Derived : Internal {}\n")
expect(check nominal-private 1 "^$" "imported member 'Internal' is not public")
file(WRITE "${root}/nominal-bases.stl" [=[
class One {}
class Two {}
class Three : One, Two {}
]=])
expect(check nominal-bases 1 "^$" "at most one base class")
file(WRITE "${root}/nominal-interface-base.stl" [=[
class One {}
interface Derived : One {}
]=])
expect(check nominal-interface-base 1 "^$" "interface bases must be interfaces")
file(WRITE "${root}/nominal-cycle.stl" [=[
interface One : Two {}
interface Two : One {}
]=])
expect(check nominal-cycle 1 "^$" "cyclic inheritance")
file(WRITE "${root}/nominal-missing.stl" [=[
interface Readable { fn read() -> Int }
class Unreadable : Readable {}
]=])
expect(check nominal-missing 1 "^$" "does not implement method 'read'")
file(WRITE "${root}/nominal-signature.stl" [=[
interface Readable { fn read() -> Int }
class Invalid : Readable { public fn read() -> String { return "12" } }
]=])
expect(check nominal-signature 1 "^$" "incompatible signature for inherited method 'read'")
file(WRITE "${root}/nominal-defaults.stl" [=[
interface A { fn read() -> Int { return 1 } }
interface B { fn read() -> Int { return 2 } }
class Ambiguous : A, B {}
]=])
expect(check nominal-defaults 1 "^$" "conflicting defaults for method 'read'")
file(WRITE "${root}/nominal-fields.stl" [=[
class Invalid {
    field: Int
    field: String
}
]=])
expect(check nominal-fields 1 "^$" "duplicate field 'field'")
file(WRITE "${root}/nominal-constructors.stl" [=[
use Count = Int
class Invalid {
    init(value: Count) {}
    init(other: Int) {}
}
]=])
expect(check nominal-constructors 1 "^$" "duplicate constructor signature")
file(WRITE "${root}/nominal-enum-payload.stl" [=[
enum Invalid { Case(Unit) }
]=])
expect(check nominal-enum-payload 1 "^$" "Unit cannot be stored as a value")

file(WRITE "${root}/associated-valid.stl" [=[
interface Display { fn display() -> String }
class Text : Display { fn display() -> String { return "text" } }
interface Source {
    use Item: Display
    fn read(value: Item) -> Option<Item> { return Some(value) }
}
interface Forwarder : Source {
    fn forward(value: Item) -> Option<Item> { return Some(value) }
}
class Reader : Forwarder {
    use Payload = Text
    use Item = Payload
    fn read(value: Item) -> Option<Item> { return Some(value) }
    fn forward(value: Text) -> Option<Text> { return Some(value) }
}
fn main() {}
]=])
expect(check associated-valid 0 "^$" "^$")

file(WRITE "${root}/associated-missing.stl" [=[
interface Source { use Item }
class Reader : Source {}
]=])
expect(check associated-missing 1 "^$" "does not define associated type 'Item'")

file(WRITE "${root}/associated-bound.stl" [=[
interface Display { fn display() -> String }
interface Source { use Item: Display }
class Reader : Source { use Item = Int }
]=])
expect(check associated-bound 1 "^$" "does not satisfy bound 'Display'")

file(WRITE "${root}/associated-signature.stl" [=[
interface Source {
    use Item
    fn read(value: Item) -> Option<Item>
}
class Reader : Source {
    use Item = String
    fn read(value: String) -> Option<Int> { return Some(1) }
}
]=])
expect(check associated-signature 1 "^$" "incompatible signature for inherited method 'read'")

file(WRITE "${root}/member-alias-cycle.stl" [=[
class Reader {
    use First = Second
    use Second = Option<First>
}
]=])
expect(check member-alias-cycle 1 "^$" "cyclic member type alias")

file(WRITE "${root}/member-body-return.stl" [=[
class Reader { fn read() -> Int { return true } }
]=])
expect(check member-body-return 1 "^$" "return type: expected Int, found Bool")

file(WRITE "${root}/member-body-field.stl" [=[
class Reader {
    value: Int
    init(value: String) { this.value = value }
}
]=])
expect(check member-body-field 1 "^$" "assignment type: expected Int, found String")

file(WRITE "${root}/nominal-operations.stl" [=[
interface Measure { fn value() -> Int }
class Gauge : Measure {
    private reading: Int
    init(reading: Int) { this.reading = reading }
    fn value() -> Int { return this.reading }
    fn adjusted(delta: Int) -> Int { return this.value() + delta }
    static fn zero() -> Int { return 0 }
}
fn read(value: Measure) -> Int { return value.value() }
fn main() {
    const gauge = Gauge(4)
    const reading = read(gauge) + gauge.adjusted(3) + Gauge.zero()
}
]=])
expect(check nominal-operations 0 "^$" "^$")
expect(build nominal-operations 1 "^$" "native code generation does not support class construction")

file(WRITE "${root}/nominal-operation-private.stl" [=[
class Hidden { private value: Int }
fn read(value: Hidden) -> Int { return value.value }
]=])
expect(check nominal-operation-private 1 "^$" "field 'value' is not accessible")

file(WRITE "${root}/nominal-operation-argument.stl" [=[
class Gauge {
    fn adjust(delta: Int) -> Int { return delta }
}
fn check(value: Gauge) -> Int { return value.adjust(false) }
]=])
expect(check nominal-operation-argument 1 "^$" "argument type: expected Int, found Bool")

file(WRITE "${root}/nominal-bound-method.stl" [=[
interface Measured { fn measure() -> Int }
fn read<T: Measured>(value: T) -> Int { return value.measure() }
]=])
expect(check nominal-bound-method 0 "^$" "^$")

file(WRITE "${root}/generic-method.stl" [=[
interface Readable<T> { fn read() -> T }
class Number : Readable<Int> { fn read() -> Int { return 5 } }
interface Applies<T> { fn apply<U: Readable<T>>(value: U) -> T }
class Evaluator : Applies<Int> {
    fn apply<R: Readable<Int>>(value: R) -> Int { return value.read() }
    fn keep<T>(value: T) -> T { return value }
}
fn evaluate(engine: Evaluator, number: Number) -> Int {
    return engine.keep(engine.apply(number))
}
]=])
expect(check generic-method 0 "^$" "^$")

file(WRITE "${root}/generic-method-bound.stl" [=[
interface Readable { fn read() -> Int }
class Evaluator { fn apply<T: Readable>(value: T) -> Int { return value.read() } }
fn evaluate(engine: Evaluator) -> Int { return engine.apply("invalid") }
]=])
expect(check generic-method-bound 1 "^$" "does not satisfy interface bound Readable")

file(WRITE "${root}/generic-method-duplicate.stl" [=[
class Evaluator {
    fn keep<T>(value: T) -> T { return value }
    fn keep<U>(value: U) -> U { return value }
}
]=])
expect(check generic-method-duplicate 1 "^$" "duplicate method signature for 'keep'")

file(WRITE "${root}/qualified-associated.stl" [=[
use Payload = Later.Item
class First { fn next(value: Later.Item) -> Payload { return value } }
interface Source { use Item }
class Later : Source { use Item = Int }
fn count(value: Later.Item) -> Payload { return value }
]=])
expect(check qualified-associated 0 "^$" "^$")

file(WRITE "${root}/qualified-associated-cycle.stl" [=[
class A { use Item = B.Item }
class B { use Item = A.Item }
]=])
expect(check qualified-associated-cycle 1 "^$" "cyclic member type alias")

file(WRITE "${root}/qualified-associated-abstract.stl" [=[
interface Source { use Item }
fn count(value: Source.Item) {}
]=])
expect(check qualified-associated-abstract 1 "^$" "associated type 'Item' has no concrete definition")

file(WRITE "${root}/static-fields.stl" [=[
class Counter {
    public static count: Int = 0
    public static const limit: Int = 8
    private static hidden: Int = 1
}
fn main() {
    Counter.count += 1
    const count: Int = Counter.count
    const limit: Int = Counter.limit
}
]=])
expect(check static-fields 0 "^$" "^$")
file(WRITE "${root}/static-fields.stl" [=[
class Counter { public static const limit: Int = 8 }
fn main() { Counter.limit = 1 }
]=])
expect(check static-fields 1 "^$" "cannot assign to const field")
file(WRITE "${root}/static-fields.stl" [=[
class Counter { public count: Int = 0 }
fn main() { const count = Counter.count }
]=])
expect(check static-fields 1 "^$" "instance field.*requires an object receiver")
