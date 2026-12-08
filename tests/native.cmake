set(work "${CMAKE_CURRENT_BINARY_DIR}/native-cli")
file(MAKE_DIRECTORY "${work}")
if(WIN32)
  set(executable "${work}/compiled app.exe")
  set(newline_hex "0d0a")
else()
  set(executable "${work}/compiled app")
  set(newline_hex "0a")
endif()

function(expect command program status output diagnostic)
  execute_process(COMMAND "${COMPILER}" "${command}" "${work}/${program}.stl" ${ARGN}
    WORKING_DIRECTORY "${work}" RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT result STREQUAL status OR NOT out MATCHES "${output}" OR NOT err MATCHES "${diagnostic}")
    message(FATAL_ERROR "${command} ${program}: exit ${result}, stdout=[${out}], stderr=[${err}]")
  endif()
endfunction()

function(expect_trap program)
  execute_process(COMMAND "${COMPILER}" run "${work}/${program}.stl"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(WIN32)
    expect(build "${program}" 0 "^$" "^$" -o "${work}/trap.exe")
    execute_process(COMMAND "${work}/trap.exe" RESULT_VARIABLE direct_status)
    if(direct_status STREQUAL "0" OR NOT status STREQUAL direct_status)
      message(FATAL_ERROR "${program}: run returned ${status}, direct execution returned ${direct_status}")
    endif()
  elseif(NOT status MATCHES "^1[0-9][0-9]$")
    message(FATAL_ERROR "${program}: expected signal exit, received ${status}")
  endif()
  if(NOT output STREQUAL "" OR NOT error STREQUAL "")
    message(FATAL_ERROR "${program}: unexpected stdout=[${output}], stderr=[${error}]")
  endif()
endfunction()

file(WRITE "${work}/valid.stl" [=[
fn main() -> Int {
    println("hello")
    value: Int = score(2, 3)
    value = value - 1
    println(value)
    return 0
}
fn score(a: Int, b: Int) -> Int {
    return a + b * 4
}
]=])
expect(check valid 0 "^$" "^$")
expect(run valid 0 "^hello\n13\n$" "^$")

file(WRITE "${work}/managed-class.stl" [=[
class Link {
    active: Bool = true
    next: Link? = null
    data: Int[] = [0]
    init(value: Int) { this.data = [value] }
    fn read() -> Int { return this.data[0] }
}
class Empty {}
fn churn(value: Int) {
    for (index in 0..100) { spare: Link = Link(value + index) }
}
fn churnAndReturn() -> Int { churn(100); return 0 }
fn readAfterAllocation(target: Link, ignored: Int) -> Int { return target.read() }
fn update(target: Link, value: Int) {
    target.next = Link(value)
    churn(value)
}
fn main() {
    empty: Empty = Empty()
    link: Link = Link(1)
    alias: Link = link
    churn(0)
    update(alias, 42)
    alias.active = false
    successor: Link = link.next ?? link
    successor.next = link
    churn(2)
    println(successor.read())
    println(link.read())
    println(link.active)
    println(readAfterAllocation(Link(7), churnAndReturn()))
}
]=])
expect(run managed-class 0 "^42\n1\nfalse\n7\n$" "^$")

file(WRITE "${work}/inherited-dispatch.stl" [=[
interface Reader { fn read() -> Int }
interface Twice : Reader { fn twice() -> Int { return this.read() * 2 } }
class Derived : Base, Twice {
    two: Int = 2
    init(value: Int) { super(value) }
    fn read() -> Int { return super.read() + this.two }
}
class Base : Reader {
    protected data: Int[]
    init(value: Int) { this.data = [value] }
    fn read() -> Int { return this.data[0] }
}
fn throughBase(value: Base) -> Int { return value.read() }
fn throughInterface(value: Reader) -> Int { return value.read() }
fn churn() { for (index in 0..180) { const garbage = Base(index) } }
fn main() {
    const item: Derived = Derived(40)
    const iface: Twice = item
    const base: Base = item
    churn()
    println(throughBase(item))
    println(throughInterface(item))
    println(iface.twice())
    println(base is Derived)
    println(base is Twice)
    const absent: Reader? = null
    println(absent is Reader)
}
]=])
expect(run inherited-dispatch 0 "^42\n42\n84\ntrue\ntrue\nfalse\n$" "^$")

file(WRITE "${work}/generic-inherited-dispatch.stl" [=[
interface Inspect<T> {
    fn read() -> T
    fn value() -> T { return this.read() }
}
class Child<T> : GenericBase<T> {
    value: T
    init(value: T) { super(value); this.value = value }
    fn read() -> T { return this.value }
}
class GenericBase<T> : Inspect<T> {
    protected base: T
    init(value: T) { this.base = value }
    fn read() -> T { return this.base }
}
fn asBase(value: GenericBase<Int>) -> Int { return value.read() }
fn asInterface(value: Inspect<Int>) -> Int { return value.value() }
fn bounded<T: Inspect<Int>>(value: T) -> Int { return value.read() }
fn main() {
    const a = Child(42)
    const b: Inspect<String> = Child("label")
    println(asBase(a))
    println(asInterface(a))
    println(bounded(a))
    println(b.value())
}
]=])
expect(run generic-inherited-dispatch 0 "^42\n42\n42\nlabel\n$" "^$")

file(WRITE "${work}/variant-dispatch.stl" [=[
class Animal { fn speak() -> Int { return 1 } }
class Dog : Animal { fn speak() -> Int { return 42 } }
interface Source<out T> { fn next() -> T }
class DogSource : Source<Dog> { fn next() -> Dog { return Dog() } }
interface Sink<in T> { fn consume(value: T) -> Int }
class AnimalSink : Sink<Animal> { fn consume(value: Animal) -> Int { return value.speak() } }
fn main() {
    const source: Source<Animal> = DogSource()
    const sink: Sink<Dog> = AnimalSink()
    println(source.next().speak())
    println(sink.consume(Dog()))
}
]=])
expect(run variant-dispatch 0 "^42\n42\n$" "^$")

file(WRITE "${work}/late-base-initialization.stl" [=[
class Base {}
class Derived : Base { init() { println(1); super() } }
fn main() { const item = Derived() }
]=])
expect(check late-base-initialization 1 "^$" "super.*must be the first statement")

file(WRITE "${work}/missing-base-initialization.stl" [=[
class Base { data: Int; init(value: Int) { this.data = value } }
class Derived : Base {}
fn main() { const item = Derived() }
]=])
expect(build missing-base-initialization 1 "^$" "implicit base initialization without an accessible zero-argument base constructor")

file(WRITE "${work}/safe-class-field.stl" [=[
class Cell {
    length: Int = 42
    text: String = "cell"
    next: Cell? = null
}
fn main() {
    present: Cell? = Cell()
    absent: Cell? = null
    println(present?.length.value)
    println(absent?.length.isSome)
    println(present?.text ?? "empty")
    println(absent?.text ?? "empty")
    println(present?.next?.length.isSome)
}
]=])
expect(run safe-class-field 0 "^42\nfalse\ncell\nempty\nfalse\n$" "^$")

file(WRITE "${work}/constructor-fields.stl" [=[
fn allocate(value: Int) -> Int {
    for (index in 0..100) { pad: Int[] = [value + index] }
    return value
}
class Entry {
    count: Int = 7
    data: Int[]
    code: Int
    init(value: Int) {
        this.data = [allocate(value)]
        this.code = allocate(value + 1)
        println(this.count)
    }
}
fn main() {
    entry: Entry = Entry(40)
    println(entry.data[0] + entry.code)
}
]=])
expect(run constructor-fields 0 "^7\n81\n$" "^$")

file(WRITE "${work}/uninitialized-native-class.stl" [=[
class Link { data: Int }
fn main() { link: Link = Link(); println(link.data) }
]=])
expect(build uninitialized-native-class 1 "^$" "native code generation does not support class construction")

file(WRITE "${work}/constructor-initialization-bypass.stl" [=[
class Link {
    data: Int
    init(valid: Bool) {
        if (valid) { return }
        this.data = 7
    }
}
fn main() { link: Link = Link(true); println(link.data) }
]=])
expect(build constructor-initialization-bypass 1 "^$" "native code generation does not support class construction")

file(WRITE "${work}/constructor-initialization-escape.stl" [=[
class Link {
    data: Int
    init() { this.data = inspect(this) }
}
fn inspect(link: Link) -> Int { return link.data }
fn main() { link: Link = Link(); println(link.data) }
]=])
expect(build constructor-initialization-escape 1 "^$" "native code generation does not support class construction")

expect(build valid 0 "^$" "^$" -o "${executable}")
execute_process(COMMAND "${executable}" RESULT_VARIABLE result OUTPUT_VARIABLE out)
if(NOT result STREQUAL "0" OR NOT out STREQUAL "hello\n13\n")
  message(FATAL_ERROR "Generated executable returned ${result} and emitted [${out}]")
endif()

file(WRITE "${work}/exit.stl" "fn main() -> Int { return 7 }\n")
expect(run exit 7 "^$" "^$")
file(WRITE "${work}/unknown.stl" "fn main() { println(missing) }\n")
expect(check unknown 1 "^$" "unknown.stl:1:21: error: unknown name")
expect(build unknown 1 "^$" "unknown name" -o "${executable}")
execute_process(COMMAND "${executable}" RESULT_VARIABLE result OUTPUT_VARIABLE out)
if(NOT result STREQUAL "0" OR NOT out STREQUAL "hello\n13\n")
  message(FATAL_ERROR "Failed build did not preserve the executable")
endif()
file(WRITE "${work}/const.stl" "fn main() { const n = 1; n = 2 }\n")
expect(check const 1 "^$" "cannot assign to const")
file(WRITE "${work}/type.stl" "fn main() { f(\"text\") }\nfn f(n: Int) {}\n")
expect(check type 1 "^$" "argument type")
file(WRITE "${work}/syntax.stl" "fn main( { }\n")
expect(check syntax 1 "^$" "syntax.stl:1:10: error:")
file(WRITE "${work}/control.stl" [=[
fn main() {
    count: Int = 0
    sum: Int = 0x0
    while (count < 0b11) {
        if (count == 1 || false && mustNotRun()) {
            sum = sum + 1_000
        } else {
            sum = sum + count
        }
        count = count + 1
    }
    println(sum)
    println(-9 / 2)
    println(-9 % 2)
    println(-9223372036854775808 / -1)
    println(factorial(5))
}
fn factorial(n: Int) -> Int {
    if (n <= 1) { return 1 } else { return n * factorial(n - 1) }
}
fn mustNotRun() -> Bool { println("unexpected"); return true }
]=])
expect(run control 0 "^1002\n-4\n-1\n-9223372036854775808\n120\n$" "^$")
file(WRITE "${work}/bad-number.stl" "fn main() { println(0b102) }\n")
expect(check bad-number 1 "^$" "malformed integer literal")
file(WRITE "${work}/unreturned.stl" "fn choose(flag: Bool) -> Int { if (flag) { return 1 } }\n")
expect(check unreturned 1 "^$" "without returning a value")
file(WRITE "${work}/no-main.stl" "fn helper() {}\n")
expect(build no-main 1 "^$" "require a main function")
expect(build valid 2 "^$" "must not overwrite" -o "${work}/valid.stl")
file(WRITE "${work}/literals.stl" [=[
/** Example using characters and floating-point values. */
fn main() {
    const face: Char = '\u{1F642}'
    if (face == '🙂' && 'A' < 'é') {
        println(face)
    }
    const distance: Float64 = 1.25e1 / 2.0
    if (distance == 6.25) {
        println(distance + 0.0)
    }
}
]=])
expect(run literals 0 "^🙂\n6.25\n$" "^$")
file(WRITE "${work}/embedded-zero.stl" [=[
fn main() { println("A\0B"); println("é\u{1F642}") }
]=])
execute_process(COMMAND "${COMPILER}" run "${work}/embedded-zero.stl"
  RESULT_VARIABLE result OUTPUT_FILE "${work}/embedded-zero.out" ERROR_VARIABLE err)
file(READ "${work}/embedded-zero.out" bytes HEX)
if(NOT result STREQUAL "0" OR NOT bytes STREQUAL "410042${newline_hex}c3a9f09f9982${newline_hex}" OR NOT err STREQUAL "")
  message(FATAL_ERROR "Embedded-zero run: exit=${result}, bytes=${bytes}, stderr=[${err}]")
endif()
file(WRITE "${work}/mixed.stl" "fn main() { println(1 + 2.0) }\n")
expect(check mixed 1 "^$" "operand type")
file(WRITE "${work}/overflow-float.stl" "fn main() { println(1e400) }\n")
expect(check overflow-float 1 "^$" "floating-point literal is out of range")
file(WRITE "${work}/aliases.stl" [=[
use Count = Whole
use Whole = Int

fn main() {
    count: Count = 0
    loop {
        count = count + 1
        if (count < 3) {
            continue
        } else if (count == 4) {
            break
        }
        println(count)
    }
    while (count < 8) {
        count = count + 1
        if (count == 5) { continue }
        println(count)
        break
    }
}
]=])
expect(run aliases 0 "^3\n6\n$" "^$")
file(WRITE "${work}/alias-cycle.stl" "use A = B\nuse B = A\n")
expect(check alias-cycle 1 "^$" "cyclic type alias")
file(WRITE "${work}/alias-unknown.stl" "use A = Missing\n")
expect(check alias-unknown 1 "^$" "unsupported type 'Missing'")
file(WRITE "${work}/break-outside.stl" "fn main() { if (true) { break } }\n")
expect(check break-outside 1 "^$" "break is only valid inside a loop")
file(WRITE "${work}/continue-outside.stl" "fn main() { continue }\n")
expect(check continue-outside 1 "^$" "continue is only valid inside a loop")
file(WRITE "${work}/string-equality.stl" [=[
fn get() -> String { return "A\0é" }
fn main() {
    println(get() == "A\u{0}\u{E9}")
    println(get() != "A\0e")
    println(get() == "A")
    println("" == "")
}
]=])
expect(run string-equality 0 "^true\ntrue\nfalse\ntrue\n$" "^$")
file(WRITE "${work}/arrays.stl" [=[
use Counts = Array<Int>
fn make() -> Counts { return [0xA, -20, 30,] }
fn first(values: Int[]) -> Int { return values[0] }
fn main() {
    const values: Counts = make()
    println(first(values))
    println(values[1])
    println(values.length)
    const empty: Int[] = []
    println(empty.length)
    println([4, 5][1])
}
]=])
expect(run arrays 0 "^10\n-20\n3\n0\n5\n$" "^$")
file(WRITE "${work}/untyped-empty.stl" "fn main() { const empty = [] }\n")
expect(check untyped-empty 1 "^$" "empty array literal requires")
file(WRITE "${work}/bad-element.stl" "fn main() { const a: Int[] = [1, true] }\n")
expect(check bad-element 1 "^$" "array element type")
file(WRITE "${work}/bad-index.stl" "fn main() { println([1][false]) }\n")
expect(check bad-index 1 "^$" "array index type")

file(WRITE "${work}/collection-types.stl" [=[
fn main() {
    const rows: Array<Array<Int>> = [[1], []]
    const lookup: Map<UInt8, Array<Int>> = {1: []}
    const flags: Set<UInt8> = Set {2}
    const row: Int[] = lookup[1]
    const length: Int = rows[0].length + row.length + lookup.length + flags.length
    const exists: Bool = lookup.contains(1) && flags.contains(2)
}
]=])
expect(check collection-types 0 "^$" "^$")
expect(run collection-types 0 "^$" "^$")

file(WRITE "${work}/collection-assign.stl" [=[
fn main() {
    const values = [1, 2]
    const scores = {"a": 1}
    values[0] = 3
    values[1] += 2
    scores["a"] = 4
    scores["new"] = 5
    println(values[0] + values[1] + scores["a"] + scores["new"])
}
]=])
expect(check collection-assign 0 "^$" "^$")
expect(run collection-assign 0 "^16\n$" "^$")

file(WRITE "${work}/contextual-collection-assign.stl" [=[
fn assign(lookup: Map<UInt8, Int[]>, strings: Array<String?>) {
    lookup[1] = []
    strings[0] ??= "default"
}
]=])
expect(check contextual-collection-assign 0 "^$" "^$")

file(WRITE "${work}/typed-collection-mutation.stl" [=[
class Holder { value: Int; init(value: Int) { this.value = value } }
enum Key { One(String), Two }
fn fresh() -> Int[] { return [0] }
fn target(values: Int[]) -> Int[] { println("target"); return values }
fn index() -> Int { println("index"); return 0 }
fn promote() {
    for (i in 0..200) { const unused = [i] }
}
fn main() {
    const first = fresh()
    first[0] = 7
    println(fresh()[0])
    target(first)[index()] += 2
    println(first[0])
    const values: Array<Holder> = [Holder(1)]
    const map: Map<Key, Option<Holder>> = {Key.One("a"): Some(Holder(2))}
    const flags = Set {Key.One("a"), Key.One("a"), Key.Two}
    const strings: Array<String?> = [null]
    strings[0] ??= "filled"
    println(strings[0] ?? "missing")
    println(flags.length)
    println(flags.contains(Key.One("a")))
    promote()
    values[0] = Holder(20)
    map[Key.One("a")] = Some(Holder(22))
    promote()
    for (holder in values) { println(holder.value + map[Key.One("a")].value.value) }
}
]=])
expect(run typed-collection-mutation 0 "^0\ntarget\nindex\n9\nfilled\n2\ntrue\n42\n$" "^$")

file(WRITE "${work}/collection-nullable-await.stl" [=[
async fn produce() -> Int { return 42 }
async fn main() {
    const values: UInt8[]? = [1, 2]
    println(values?.length.value)
    const mapping: Map<Bool, Int> = {false: 1}
    mapping[true] = await produce()
    println(mapping[true])
}
]=])
expect(run collection-nullable-await 0 "^2\n42\n$" "^$")

file(WRITE "${work}/collection-recursive-enum.stl" [=[
enum Node { Leaf(Int), Children(Array<Node>) }
fn main() {
    const nodes = [Node.Leaf(42)]
    const node = Node.Children(nodes)
    match (node) {
        Children(entries) => { match (entries[0]) { Leaf(value) => { println(value) }, _ => {} } },
        _ => {}
    }
}
]=])
expect(run collection-recursive-enum 0 "^42\n$" "^$")

file(WRITE "${work}/collection-closures.stl" [=[
fn make(offset: Int) -> (Int) -> Int { return (input: Int) => input + offset }
fn spin() { for (i in 0..240) { const garbage = make(i) } }
fn main() {
    const values: Array<(Int) -> Int> = [make(1)]
    const handlers: Map<Int, (Int) -> Int> = {0: make(2)}
    spin()
    values[0] = make(20)
    handlers[0] = make(22)
    spin()
    println(values[0](0) + handlers[0](0))
}
]=])
expect(run collection-closures 0 "^42\n$" "^$")

file(WRITE "${work}/unsupported-collection-key.stl" [=[
class Value {}
fn main() { const table: Map<Value, Int> = {}; println(table.length) }
]=])
expect(build unsupported-collection-key 1 "^$" "native code generation does not support type 'Map<Value, Int>'")

file(WRITE "${work}/collection-write-bounds.stl" "fn main() { const values = [1]; values[-1] = 2 }\n")
expect_trap(collection-write-bounds)

file(WRITE "${work}/wrong-array-assignment.stl" "fn main() { const a = [1]; a[0] = true }\n")
expect(check wrong-array-assignment 1 "^$" "indexed assignment type: expected Int, found Bool")
file(WRITE "${work}/wrong-map-assignment.stl" "fn main() { const m = {\"a\": 1}; m[false] = 2 }\n")
expect(check wrong-map-assignment 1 "^$" "map index type: expected String, found Bool")
file(WRITE "${work}/wrong-set-contains.stl" "fn main() { const s = Set {1}; s.contains(false) }\n")
expect(check wrong-set-contains 1 "^$" "contains argument type: expected Int, found Bool")
foreach(type IN ITEMS "Unit[]" "Map<String, Unit>" "Set<Unit>")
  file(WRITE "${work}/unit-collection.stl" "fn consume(values: ${type}) {}\n")
  expect(check unit-collection 1 "^$" "Unit cannot be stored in a collection")
endforeach()

file(WRITE "${work}/pending-collection.stl" "fn main() { const entries = {\"x\": 1} }\n")
expect(check pending-collection 0 "^$" "^$")
file(WRITE "${work}/shift.stl" "fn main() { println(-16 >> 2); println(2 + 3 << 1) }\n")
expect(run shift 0 "^-4\n10\n$" "^$")
foreach(index IN ITEMS -1 1)
  file(WRITE "${work}/bounds.stl" "fn main() { println([1][${index}]) }\n")
  expect_trap(bounds)
endforeach()
file(WRITE "${work}/foreach.stl" [=[
fn input() -> Int[] {
    println("once")
    return [1, 2, 3, 4]
}
fn main() {
    for (value in input()) {
        if (value == 2) { continue }
        if (value == 4) { break }
        println(value)
    }
    const zero: Int[] = []
    for (value in zero) { println(value) }
}
]=])
expect(run foreach 0 "^once\n1\n3\n$" "^$")
file(WRITE "${work}/not-iterable.stl" "fn main() { for (value in 1) { println(value) } }\n")
expect(check not-iterable 1 "^$" "for iterable type")
file(WRITE "${work}/dynamic-array.stl" [=[
fn make(number: Int) -> Int[] { return [number + 1, get(number), number * 2] }
fn get(number: Int) -> Int { println(number); return number + 3 }
fn main() {
    const values = make(8)
    println(values.length)
    for (value in values) { println(value) }
}
]=])
expect(run dynamic-array 0 "^8\n3\n9\n11\n16\n$" "^$")
file(WRITE "${work}/nullable.stl" [=[
fn fallback() -> String { println("fallback"); return "default" }
fn missing() -> String? { return null }
fn present() -> String? { return "present" }
fn absentArray() -> Int[]? { return null }
fn main() {
    println(present() ?? fallback())
    println(missing() ?? fallback())
    const values: Int[]? = [11, 22]
    println((values ?? [0])[1])
    println((absentArray() ?? []).length)
}
]=])
expect(run nullable 0 "^present\nfallback\ndefault\n22\n0\n$" "^$")
file(WRITE "${work}/nullable-bad.stl" "fn main() { const n: String? = null; println(n ?? 1) }\n")
expect(check nullable-bad 1 "^$" "coalescing fallback type")
file(WRITE "${work}/nullable-unknown.stl" "fn main() { const n = null }\n")
expect(check nullable-unknown 1 "^$" "null requires a nullable type")

file(WRITE "${work}/safe-member.stl" [=[
fn array(present: Bool) -> Int[]? {
    println("array")
    if (present) { return [3, 4] }
    return null
}
fn main() {
    const size = array(true)?.length
    println(size.value)
    const missing = array(false)?.length
    println(missing.isSome)
    const map: Map<String, Int>? = {"one": 1}
    println(map?.length.value)
    const tags: Set<String>? = null
    println(tags?.length.isSome)
    println((tags ?? Set {"one", "two"}).length)
}
]=])
expect(run safe-member 0 "^array\n2\narray\nfalse\n1\nfalse\n2\n$" "^$")

file(WRITE "${work}/never.stl" [=[
fn idle() -> Never {
    loop {
        loop { break }
        continue
    }
}
fn stop() -> Never { idle() }
fn number() -> Int { return stop() }
fn choose(stopNow: Bool) -> Int {
    if (stopNow) { stop() } else { return 3 }
}
fn fallback(stopNow: Bool) -> Int { return stopNow ? stop() : 7 }
fn keep(stopNow: Bool) -> Int { return stopNow ? 9 : stop() }
fn chooseStop(first: Bool) -> Never { first ? idle() : stop() }
fn main() {
    println(choose(false))
    println(fallback(false))
    println(keep(true))
}
]=])
expect(run never 0 "^3\n7\n9\n$" "^$")
file(WRITE "${work}/map-set.stl" [=[
fn main() {
    const scores: Map<String, Int> = {"one": 1, "two": 2, "one": 9}
    println(scores["one"])
    println(scores.length)
    println(scores.contains("two"))
    println(scores.contains("missing"))
    const tags: Set<String> = Set {"compiler", "runtime", "compiler"}
    println(tags.length)
    println(tags.contains("runtime"))
    println(tags.contains("tests"))
    const blank: Map<String, Int> = {}
    const emptyTags: Set<String> = Set {}
    println(blank.length)
    println(emptyTags.length)
}
]=])
expect(run map-set 0 "^9\n2\ntrue\nfalse\n2\ntrue\nfalse\n0\n0\n$" "^$")
file(WRITE "${work}/map-key.stl" "fn main() { const table: Map<String, Int> = {1: 2} }\n")
expect(check map-key 1 "^$" "map key type")
file(WRITE "${work}/set-element.stl" "fn main() { const items: Set<String> = Set {1} }\n")
expect(check set-element 1 "^$" "set element type")
file(WRITE "${work}/missing-map-key.stl" [=[
fn main() { const table = {"one": 1}; println(table["two"]) }
]=])
expect_trap(missing-map-key)
file(WRITE "${work}/algebraic.stl" [=[
fn parseNumber(ok: Bool) -> Result<Int, String> {
    if (ok) { return Ok(41) }
    return Err("bad input")
}
fn transform(ok: Bool) -> Result<Int, String> {
    const value = parseNumber(ok)?
    return Ok(value + 1)
}
fn main() {
    const present: Option<Int> = Some(5)
    const missing: Option<Int> = None
    println(present.isSome)
    println(present.value)
    println(missing.isSome)
    const success = transform(true)
    const failure = transform(false)
    println(success.isOk)
    println(success.value)
    println(failure.isOk)
    println(failure.error)
}
]=])
expect(run algebraic 0 "^true\n5\nfalse\ntrue\n42\nfalse\nbad input\n$" "^$")
file(WRITE "${work}/propagation-bad.stl" [=[
fn fail() -> Result<Int, String> { return Err("error") }
fn main() { const bad = fail()? }
]=])
expect(check propagation-bad 1 "^$" "Result propagation requires a Result return type")
file(WRITE "${work}/option-bad.stl" "fn main() { const x: Option<Int> = null }\n")
expect(check option-bad 1 "^$" "null requires a nullable type")

file(WRITE "${work}/overloads.stl" [=[
fn describe(n: String) -> String { return n }
fn describe(n: Int) -> Int { return n + 1 }
fn describe(a: Int, b: Int) -> Int { return a + b }
fn label(s: String?) -> String { return s ?? "missing" }
fn label(s: String) -> String { return "exact" }
fn main() {
    println(describe("text"))
    println(describe(41))
    println(describe(2, 3))
    println(label("one"))
    println(label(null))
}
]=])
expect(run overloads 0 "^text\n42\n5\nexact\nmissing\n$" "^$")
file(WRITE "${work}/duplicate-overload.stl" [=[
use Number = Int
fn f(n: Number) -> Int { return 1 }
fn f(n: Int) -> Bool { return true }
]=])
expect(check duplicate-overload 1 "^$" "duplicate function signature")
file(WRITE "${work}/ambiguous-overload.stl" [=[
fn f(n: String?) {}
fn f(n: Int[]?) {}
fn main() { f(null) }
]=])
expect(check ambiguous-overload 1 "^$" "ambiguous overload")
file(WRITE "${work}/enums.stl" [=[
enum State { Ready = -3, Running, Done = 9 }
enum Mode { Ready }
fn ready() -> State { return State.Ready }
fn stateCode(state: State) -> Int {
    if (state == State.Ready) { return 1 }
    return 2
}
fn main() {
    println(stateCode(ready()))
    println(State.Running != State.Done)
    println(Mode.Ready == Mode.Ready)
}
]=])
expect(run enums 0 "^1\ntrue\ntrue\n$" "^$")
file(WRITE "${work}/enum-nominal.stl" [=[
enum A { Value }
enum B { Value }
fn accept(value: A) {}
fn main() { accept(B.Value) }
]=])
expect(check enum-nominal 1 "^$" "argument type: expected A, found B")
file(WRITE "${work}/enum-tags.stl" "enum Conflict { A = 1, B = 1 }\n")
expect(check enum-tags 1 "^$" "duplicate enum tag")

file(WRITE "${work}/distinct.stl" [=[
use Whole = Int
use distinct UserId = Whole
use distinct DeviceId = Int
use distinct Email = String
use Id = UserId
fn label(value: Int) -> String { return "integer" }
fn label(value: UserId) -> String { return "user" }
fn main() {
    const user: Id = -42 as UserId
    println(label(user))
    println(label(user as Int))
    println(user == (-42 as Id))
    const device: DeviceId = 42 as DeviceId
    println(device as Int)
    const email = "a@example.org" as Email
    println(email == ("a@example.org" as Email))
    println(email as String)
}
]=])
expect(run distinct 0 "^user\ninteger\ntrue\n42\ntrue\na@example.org\n$" "^$")
file(WRITE "${work}/distinct-implicit.stl" "use distinct Id = Int\nfn main() { const v: Id = 1 }\n")
expect(check distinct-implicit 1 "^$" "initializer type: expected Id, found Int")
file(WRITE "${work}/distinct-cross.stl" "use distinct A = Int\nuse distinct B = Int\nfn main() { const b = (1 as A) as B }\n")
expect(check distinct-cross 1 "^$" "cannot convert A to B")
file(WRITE "${work}/distinct-cycle.stl" "use distinct A = B\nuse B = A\n")
expect(check distinct-cycle 1 "^$" "cyclic type alias")
file(WRITE "${work}/distinct-base.stl" "use distinct Nothing = Unit\n")
expect(check distinct-base 1 "^$" "distinct types require a storable underlying type")
file(WRITE "${work}/distinct-scalars.stl" [=[
use distinct Weight = Float64
use distinct Enabled = Bool
use distinct Letter = Char
fn main() {
    const weight = 1.25 as Weight
    println(weight == (1.25 as Weight))
    println((true as Enabled) == (false as Enabled))
    println(('你' as Letter) as Char)
}
]=])
expect(run distinct-scalars 0 "^true\nfalse\n你\n$" "^$")

file(WRITE "${work}/distinct-native-values.stl" [=[
use Numbers = Int[]
use OptionalNumbers = Int[]?
use Scores = Map<String, Int>
use Labels = Set<String>
use MaybeInt = Option<Int>
use Outcome = Result<Int, String>
use Pending = Task<Int>
use distinct Series = Numbers
use distinct Batch = Series
use distinct OptionalSeries = OptionalNumbers
use distinct Scoreboard = Scores
use distinct LabelGroup = Labels
use distinct Candidate = MaybeInt
use distinct Search = Outcome
use distinct Job = Pending
enum Status { Ready, Error }
use distinct TaggedStatus = Status
use distinct WrappedStatus = TaggedStatus

fn churn() -> Int {
    index: Int = 0
    while (index < 80) {
        const array: Numbers = [index]
        index = index + 1
    }
    return index
}
fn package(value: Int) -> Batch {
    return ([value] as Series) as Batch
}
fn read(batch: Batch, ignored: Int) -> Int {
    return ((batch as Series) as Numbers)[0]
}
fn makeOptional(value: Int) -> OptionalSeries {
    const optional: OptionalNumbers = [value]
    return optional as OptionalSeries
}
async fn compute() -> Int { return 17 }
async fn main() -> Int {
    const saved = package(11)
    const nullable = makeOptional(13)
    const empty: OptionalNumbers = null
    const boxedEmpty = empty as OptionalSeries
    println(churn())
    println(read(saved, churn()))
    println(read(package(12), churn()))
    println(((nullable as OptionalNumbers) ?? [0])[0])
    println(((boxedEmpty as OptionalNumbers) ?? [5])[0])
    const ratings = {"one": 1} as Scoreboard
    println((ratings as Scores)["one"])
    const labels = Set {"valid"} as LabelGroup
    println((labels as Labels).contains("valid"))
    const candidate = Some(14) as Candidate
    println((candidate as MaybeInt).value)
    const outcome = Err("error") as Search
    println((outcome as Outcome).error)
    println((Status.Ready as TaggedStatus as WrappedStatus) == (Status.Ready as TaggedStatus as WrappedStatus))
    const job = compute() as Job
    println(await (job as Pending))
    return 0
}
]=])
expect(run distinct-native-values 0 "^80\n11\n12\n13\n5\n1\ntrue\n14\nerror\ntrue\n17\n$" "^$")
file(WRITE "${work}/distinct-collection-equality.stl" [=[
use distinct Series = Int[]
fn main() { const a = [1] as Series; println(a == a) }
]=])
expect(check distinct-collection-equality 1 "^$" "operator '==' does not accept Series")
file(WRITE "${work}/gc-roots.stl" [=[
fn array(x: Int) -> Int[] { return [x] }
fn churn() -> Int[] {
    n: Int = 0
    while (n < 64) {
        array(n)
        n = n + 1
    }
    return array(99)
}
fn first(left: Int[], right: Int[]) -> Int { return left[0] + right[0] }
fn fail() -> Result<Int, String> { return Err("early") }
fn leave() -> Result<Int, String> {
    const retained = array(3)
    return Ok(retained[0] + fail()?)
}
fn main() {
    const kept = array(17)
    const res = leave()
    println(res.error)
    println(first(array(8), churn()))
    println(kept[0])
}
]=])
expect(run gc-roots 0 "^early\n107\n17\n$" "^$")
file(WRITE "${work}/task.stl" [=[
async fn step(value: Int) -> Int {
    println(value)
    return value + 1
}
async fn chain(value: Int) -> Int {
    const child: Task<Int> = step(value)
    println("created")
    const first = await child
    return first + await child
}
async fn main() -> Int {
    const pending = chain(20)
    const dropped = step(999)
    println("starting")
    println(await pending)
    return 0
}
]=])
expect(run task 0 "^starting\ncreated\n20\n42\n$" "^$")
file(WRITE "${work}/await-outside.stl" "async fn task() -> Int { return 1 }\nfn main() { println(await task()) }\n")
expect(check await-outside 1 "^$" "await is only supported inside an async function")
file(WRITE "${work}/task-capture.stl" [=[
async fn read(values: Int[]) -> Int { return values[0] }
async fn main() { println(await read([23])) }
]=])
expect(run task-capture 0 "^23\n$" "^$")
file(WRITE "${work}/gc-await.stl" [=[
fn array(value: Int) -> Int[] { return [value] }
async fn churn() -> Int {
    n: Int = 0
    while (n < 80) {
        array(n)
        n = n + 1
    }
    return n
}
async fn main() -> Int {
    const kept: Int[]? = array(7)
    println(await churn())
    println((kept ?? [0])[0])
    return 0
}
]=])
expect(run gc-await 0 "^80\n7\n$" "^$")

file(WRITE "${work}/gc-relocation.stl" [=[
class Box { value: Int; init(value: Int) { this.value = value } }
enum Packet { Wrapped(Box), Empty }
fn churn() -> Int {
    for (index in 0..64) { Box(index) }
    return 0
}
fn read(packet: Packet, ignored: Int) -> Int {
    match (packet) {
        Packet.Wrapped(box) => { return box.value }
        Packet.Empty => { return 0 }
    }
}
async fn cached() -> Packet { return Packet.Wrapped(Box(34)) }
async fn suspend() -> Int { return churn() }
async fn main() {
    const stored: Packet = Packet.Wrapped(Box(10))
    const values: Box[] = [Box(churn() + 12), Box(0)]
    const map: Map<Int, Box> = { 1: Box(churn() + 14) }
    println(read(Packet.Wrapped(Box(42)), churn()))
    println(values[churn()].value)
    println(map[churn() + 1].value)
    println(read(stored, churn()))
    const task = cached()
    println(read(await task, 0))
    println(await suspend())
    println(read(await task, 0))
    println(read(Packet.Wrapped(Box(56)), await suspend()))
}
]=])
expect(run gc-relocation 0 "^42\n12\n14\n10\n34\n0\n34\n56\n$" "^$")

file(WRITE "${work}/suspendable-task.stl" [=[
fn array(value: Int) -> Int[] { return [value] }
async fn descend(level: Int) -> Int {
    if (level == 0) {
        for (index in 0..100) { array(index) }
        return 0
    }
    const previous: Int = await descend(level - 1)
    return previous + 1
}
async fn passthrough() -> Int { return await descend(10000) }
async fn dormant() -> Int { println("unexpected"); return await descend(0) }
async fn main() -> Int {
    const kept: Int[]? = array(42)
    const pending: Task<Int> = passthrough()
    const dropped: Task<Int> = dormant()
    const first: Int = await pending
    const second: Int = await pending
    println(first + second)
    println((kept ?? [0])[0])
    return 0
}
]=])
expect(llvm suspendable-task 0 "= call ptr @stalium_runtime_v1_task_create_relocatable" "^$")
expect(run suspendable-task 0 "^20000\n42\n$" "^$")

file(WRITE "${work}/match.stl" [=[
enum State { Ready, Done }
fn next() -> State { println("next"); return State.Done }
fn code(state: State) -> Int {
    match (state) {
        Ready => return 0
        State.Done => { return 17 }
    }
}
fn describe(result: Result<Int, String>) {
    match (result) {
        Err(message) => println(message),
        Ok(value) => println(value),
    }
}
fn option(value: Option<Int>) -> Int {
    match (value) {
        None => return 0
        Some(item) => return item
    }
}
fn main() {
    println(code(next()))
    match (false) {
        true => println("wrong")
        _ => println("fallback")
    }
    describe(Err("error"))
    describe(Ok(42))
    println(option(None))
    println(option(Some(9)))
}
]=])
expect(run match 0 "^next\n17\nfallback\nerror\n42\n0\n9\n$" "^$")
file(WRITE "${work}/match-missing.stl" [=[
enum State { Ready, Done }
fn main() { match (State.Ready) { Ready => {} } }
]=])
expect(check match-missing 1 "^$" "non-exhaustive match.*Done")
file(WRITE "${work}/match-duplicate.stl" [=[
enum State { Ready, Done }
fn main() { match (State.Ready) { Ready => {}, State.Ready => {}, _ => {} } }
]=])
expect(check match-duplicate 1 "^$" "duplicate match pattern")
file(WRITE "${work}/match-after-wildcard.stl" [=[
fn main() { match (true) { _ => {}, true => {} } }
]=])
expect(check match-after-wildcard 1 "^$" "unreachable match arm")
file(WRITE "${work}/match-mismatched.stl" [=[
enum A { Ready }
enum B { Ready }
fn main() { match (A.Ready) { B.Ready => {} } }
]=])
expect(check match-mismatched 1 "^$" "pattern must name a case of enum 'A'")
file(WRITE "${work}/match-parens.stl" "fn main() { match true { _ => {} } }\n")
expect(check match-parens 1 "^$" "expected '\\('")
file(WRITE "${work}/match-payload-scope.stl" [=[
fn main() {
    value: Option<Int> = Some(2)
    match (value) { Some(item) => println(item), None => {} }
    println(item)
}
]=])
expect(check match-payload-scope 1 "^$" "unknown name 'item'")

file(WRITE "${work}/bitwise-power.stl" [=[
fn main() {
    println(1 | 3 ^ 6 & 2)
    println(~0)
    println(2 ** 3 ** 2)
    println(-2 ** 2)
    println(3 * 2 ** 3)
    println(0 ** 0)
    println(2 ** 63)
}
]=])
expect(run bitwise-power 0 "^1\n-1\n512\n4\n24\n1\n-9223372036854775808\n$" "^$")
file(WRITE "${work}/bitwise-type.stl" "fn main() { println(1.0 & 1.0) }\n")
expect(check bitwise-type 1 "^$" "does not accept Float64")
file(WRITE "${work}/power-type.stl" "fn main() { println(2 ** true) }\n")
expect(check power-type 1 "^$" "operand type")
file(WRITE "${work}/negative-exponent.stl" [=[
fn power(base: Int, exp: Int) -> Int { return base ** exp }
fn main() { println(power(2, -1)) }
]=])
expect_trap(negative-exponent)

file(WRITE "${work}/ranges.stl" [=[
fn start() -> Int { println("start"); return 0 }
fn finish() -> Int { println("end"); return 3 }
fn main() {
    for (index in start()..finish()) {
        if (index == 1) { continue }
        println(index)
    }
    for (index in 3..3) { println("empty") }
    for (index in 4..=3) { println("descending") }
    for (index in 4..=6) {
        if (index == 5) { break }
        println(index)
    }
    for (index in 9223372036854775806..=9223372036854775807) {
        println(index)
        continue
    }
}
]=])
expect(run ranges 0 "^start\nend\n0\n2\n4\n9223372036854775806\n9223372036854775807\n$" "^$")
file(WRITE "${work}/range-type.stl" "fn main() { for (index in true..1) {} }\n")
expect(check range-type 1 "^$" "range lower bound type")
file(WRITE "${work}/range-chain.stl" "fn main() { for (index in 1..2..3) {} }\n")
expect(check range-chain 1 "^$" "range operators cannot be chained")
file(WRITE "${work}/range-value.stl" "fn main() { const values = 1..3 }\n")
expect(check range-value 1 "^$" "range is only supported directly as a for iterable")

file(WRITE "${work}/conditional.stl" [=[
fn visit(n: Int) -> Int { println(n); return n }
fn get() -> Result<Int, String> { return Ok(6) }
fn compose() -> Result<Int, String> {
    return Ok(true ? get()? + 1 : visit(90))
}
fn main() {
    println(false ? visit(10) : true ? visit(20) : visit(30))
    println(true || false ? 1 + 2 : 4)
    const name: String? = true ? null : "unexpected"
    println(name ?? "missing")
    println(compose().value)
}
]=])
expect(run conditional 0 "^20\n20\n3\nmissing\n7\n$" "^$")
file(WRITE "${work}/conditional-type.stl" "fn main() { println(true ? 1 : false) }\n")
expect(check conditional-type 1 "^$" "conditional branch type")
file(WRITE "${work}/conditional-condition.stl" "fn main() { println(0 ? 1 : 2) }\n")
expect(check conditional-condition 1 "^$" "conditional condition type")

file(WRITE "${work}/compound-assign.stl" [=[
fn fallback() -> String { println("fallback"); return "ready" }
fn main() {
    n: Int = 10
    n += 3
    n *= 2
    n -= 4
    n /= 2
    n %= 3
    println(n)
    name: String? = null
    name ??= fallback()
    name ??= fallback()
    println(name ?? "missing")
}
]=])
expect(run compound-assign 0 "^2\nfallback\nready\n$" "^$")
file(WRITE "${work}/const-compound-assign.stl" "fn main() { const n = 1; n += 2 }\n")
expect(check const-compound-assign 1 "^$" "cannot assign to const")
file(WRITE "${work}/invalid-coalesce-assign.stl" [=[
fn main() { n: Int = 1; n ??= 2 }
]=])
expect(check invalid-coalesce-assign 1 "^$" "left operand of.*must be nullable")

file(WRITE "${work}/type-test.stl" [=[
use Count = Int
use distinct UserId = Int
fn value() -> Int { println("value"); return 2 }
fn main() {
    println(value() is Count ? "yes" : "no")
    println(7 as UserId is Int)
    println(7 as UserId is UserId)
}
]=])
expect(run type-test 0 "^value\nyes\nfalse\ntrue\n$" "^$")

file(WRITE "${work}/integer-widths.stl" [=[
fn next(value: Int8) -> Int8 { return value + 1 }
fn main() {
    const tiny: Int8 = 127
    println(next(tiny))
    const lower: Int16 = -32768
    println(lower / -1)
    println(lower >> 14)
    const word: Int32 = 2147483647
    println(word + 1)
    const byte: UInt8 = 255
    println(byte + 1)
    println(byte >> 7)
    println(byte > 1)
    const half: UInt16 = 65535
    println(half / 255)
    const doubleWord: UInt32 = 4294967295
    println(doubleWord)
    const max: UInt64 = 18446744073709551615
    println(max)
    println(max % 2)
}
]=])
expect(run integer-widths 0 "^-128\n-32768\n-2\n-2147483648\n0\n1\ntrue\n257\n4294967295\n18446744073709551615\n1\n$" "^$")
file(WRITE "${work}/integer-range.stl" "fn main() { const n: Int8 = 128 }\n")
expect(check integer-range 1 "^$" "Int8.*out of range")
file(WRITE "${work}/unsigned-negative.stl" "fn main() { const n: UInt16 = -1 }\n")
expect(check unsigned-negative 1 "^$" "UInt16.*out of range")
file(WRITE "${work}/integer-mixed-width.stl" "fn main() { const n: Int8 = 1; const other: Int16 = 1; println(n + other) }\n")
expect(check integer-mixed-width 1 "^$" "operand type: expected Int8, found Int16")

file(WRITE "${work}/float32.stl" [=[
fn add(value: Float32) -> Float32 { return value + 1.0 }
fn main() {
    const value: Float32 = 16777216.0
    const decimal: Float32 = 0.1
    println(add(value))
    println(decimal)
    println(decimal + -1.5 < 0.0)
}
]=])
expect(run float32 0 "^16777216\n0[.]10000000149011612\ntrue\n$" "^$")
file(WRITE "${work}/float32-overflow.stl" "fn main() { const n: Float32 = 1e100 }\n")
expect(check float32-overflow 1 "^$" "Float32.*out of range")

file(WRITE "${work}/algebraic-values.stl" [=[
enum Reading {
    Idle = 3,
    Sample(Float64, String),
    Failed(Bool, Char)
}
fn reading(working: Bool) -> Reading {
    if (working) { return Reading.Sample(2.5, "ready") }
    return Reading.Failed(false, 'x')
}
fn show(value: Reading) {
    match (value) {
        Idle => { println("idle") }
        Sample(amount, label) => { println(amount); println(label) }
        Failed(retry, code) => { println(retry); println(code) }
    }
}
fn parse(working: Bool) -> Result<Char, Bool> {
    if (working) { return Ok('A') }
    return Err(false)
}
fn lift(working: Bool) -> Result<Option<Char>, Bool> {
    return Ok(Some(parse(working)?))
}
fn main() {
    show(Reading.Idle)
    show(reading(true))
    show(reading(false))
    const none: Option<String> = None
    const text: Option<String> = Some("text")
    match (none) {
        Some(item) => { println(item) }
        None => { println(text.value) }
    }
    println(lift(true).value.value)
    println(lift(false).error)
    const explicitNull: Option<String?> = Some(null)
    println(explicitNull.isSome)
    println(explicitNull.value ?? "null payload")
}
]=])
expect(check algebraic-values 0 "^$" "^$")
expect(run algebraic-values 0 "^idle\n2.5\nready\nfalse\nx\ntext\nA\nfalse\ntrue\nnull payload\n$" "^$")

file(WRITE "${work}/algebraic-managed.stl" [=[
fn main() {
    count: Int = 13
    const value: Option<Array<Int>> = Some([count])
    for (index in 0..180) { spare: Int[] = [index] }
    println(value.value[0])
}
]=])
expect(run algebraic-managed 0 "^13\n$" "^$")

file(WRITE "${work}/algebraic-managed-field.stl" [=[
enum Payload { Empty, Data(Option<Int[]>, String) }
class Holder { value: Payload = Payload.Empty }
fn churn() {
    for (index in 0..300) { const discarded = [index] }
}
fn main() {
    const record = Holder()
    churn()
    record.value = Payload.Data(Some([42, 60]), "kept")
    churn()
    match (record.value) {
        Empty => { println("missing") }
        Data(array, label) => { println(label); println(array.value[0]) }
    }
}
]=])
expect(run algebraic-managed-field 0 "^kept\n42\n$" "^$")

file(WRITE "${work}/algebraic-recursive.stl" [=[
enum Chain<T> {
    End,
    Link(Chain<Option<T>>)
}
fn main() { const end: Chain<Int> = Chain.End }
]=])
expect(check algebraic-recursive 0 "^$" "^$")
expect(build algebraic-recursive 1 "^$" "native code generation does not support type 'Chain<Int>'")

file(WRITE "${work}/generic-native.stl" [=[
fn identity<T>(value: T) -> T { return value }
fn choose<T>(remaining: Int, value: T) -> T {
    if (remaining == 0) { return identity(value) }
    return choose(remaining - 1, value)
}
fn first<T>(values: Array<T>) -> T { return values[0] }
fn same<T>(value: T) -> Bool { return value is Int }
fn main() {
    println(identity(7))
    println(choose(2, "native"))
    println(first([9, 3]))
    println(choose(2, 11))
    println(same(1))
    println(same("no"))
}
]=])
expect(run generic-native 0 "^7\nnative\n9\n11\ntrue\nfalse\n$" "^$")

file(WRITE "${work}/algebraic-generic-enum.stl" [=[
enum Transfer<T> {
    Empty,
    Done(Option<T>)
}
fn transfer<T>(value: T) -> Transfer<T> { return Transfer.Done(Some(value)) }
fn read(value: Transfer<String>) {
    match (value) {
        Transfer.Empty => { println("empty") }
        Done(item) => { println(item.value) }
    }
}
fn main() {
    read(transfer("text"))
    const empty: Transfer<String> = Transfer.Empty()
    read(empty)
    const count: Transfer<Int> = transfer(27)
    match (count) {
        Empty => { println("unexpected") }
        Done(item) => { println(item.value) }
    }
}
]=])
expect(check algebraic-generic-enum 0 "^$" "^$")
expect(run algebraic-generic-enum 0 "^text\nempty\n27\n$" "^$")

file(WRITE "${work}/function-values-native.stl" [=[
fn identity<T>(value: T) -> T { return value }
fn increment(value: Int) -> Int { return value + 1 }
fn apply(function: (Int) -> Int, value: Int) -> Int { return function(value) }
fn main() {
    const generic: (Int) -> Int = identity
    const stringIdentity: (String) -> String = identity
    println(apply(generic, 3))
    println(apply(increment, 8))
    println(stringIdentity("function"))
}
]=])
expect(run function-values-native 0 "^3\n9\nfunction\n$" "^$")

file(WRITE "${work}/algebraic-equality.stl" [=[
enum Payload<T> {
    Missing = 9,
    Named(T, Float64),
    Alternate(T)
}
fn name() -> String { return "same" }
fn main() {
    const first = Payload.Named("same", -0.0)
    const second = Payload.Named(name(), 0.0)
    println(first == second)
    println(first != Payload.Named("same", 2.0))
    println(first == Payload.Alternate("same"))
    const missing: Payload<String> = Payload.Missing
    println(missing == missing)
    const none: Option<String?> = None
    const nullValue: Option<String?> = Some(null)
    println(none != nullValue)
    println(nullValue == nullValue)
    const left: Result<Payload<String>, Bool> = Ok(first)
    const right: Result<Payload<String>, Bool> = Ok(second)
    const failure: Result<Payload<String>, Bool> = Err(false)
    println(left == right)
    println(left != failure)
    println(failure == failure)
}
]=])
expect(run algebraic-equality 0 "^true\ntrue\nfalse\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n$" "^$")

file(WRITE "${work}/algebraic-equality-nominal.stl" [=[
enum A { Named(String) }
enum B { Named(String) }
fn main() { println(A.Named("a") == B.Named("a")) }
]=])
expect(check algebraic-equality-nominal 1 "^$" "operand type: expected A, found B")

file(WRITE "${work}/default-native.stl" [=[
fn input() -> Int { println("argument"); return 4 }
fn compute(value: Int, doubled: Int = value * 2, combined: Int = doubled + value) -> Int {
    return combined
}
fn fallback<T>(value: T, alternate: T = value) -> T { return alternate }
fn echo(value: Int, result: Int = value + 1) { println(result) }
fn main() {
    println(compute(input()))
    println(compute(5, 3))
    println(compute(8, 3, 2))
    println(fallback("generic default"))
    echo(10)
}
]=])
expect(run default-native 0 "^argument\n12\n8\n2\ngeneric default\n11\n$" "^$")

file(WRITE "${work}/unbounded-generic.stl" [=[
fn expand<T>(value: T) { expand(Some(value)) }
fn main() { expand(1) }
]=])
expect(build unbounded-generic 1 "^$" "unbounded-generic.stl:1:.*generic specialization limit exceeded")

file(WRITE "${work}/generic-method-native.stl" [=[
class Helper {
    extra: Int = 2
    fn select<T>(value: T, alternate: T = value) -> T { return alternate }
    fn add(value: Int = 20) -> Int { return value + this.extra }
    static fn echo<T>(value: T) -> T { return value }
}
fn main() {
    const helper = Helper()
    println(helper.select("method"))
    println(helper.select(1, 42))
    println(helper.add())
    println(Helper.echo("static"))
}
]=])
expect(run generic-method-native 0 "^method\n42\n22\nstatic\n$" "^$")

file(WRITE "${work}/algebraic-managed-roots.stl" [=[
class Box {
    values: Int[]
    init(value: Int) { this.values = [value] }
    fn value() -> Int { return this.values[0] }
}
enum Packet {
    Empty,
    Forward(Option<Box>, Result<Int, Box>)
}
fn disturb() -> Int {
    for (index in 0..180) { garbage: Box = Box(index + 500) }
    return 0
}
fn delayed(option: Option<Box>, ignored: Int) -> Int {
    disturb()
    return option.value.value()
}
fn boxed(value: Int) -> Option<Box> { return Some(Box(value)) }
fn failure() -> Result<Int, Box> { return Err(Box(33)) }
fn propagate() -> Result<Option<Box>, Box> {
    return Ok(Some(Box(failure()?)))
}
fn main() {
    value: Option<Box> = boxed(11)
    disturb()
    println(value.value.value())
    println(delayed(boxed(22), disturb()))
    value = Some(Box(44))
    disturb()
    println(value.value.value())
    outcome: Result<Option<Box>, Box> = propagate()
    disturb()
    println(outcome.error.value())
    packet: Packet = Packet.Forward(value, failure())
    value = None
    outcome = Ok(Some(Box(55)))
    disturb()
    println(outcome.value.value.value())
    outcome = Ok(None)
    disturb()
    match (packet) {
        Empty => {}
        Forward(first, second) => { println(first.value.value()); println(second.error.value()) }
    }
}
]=])
expect(check algebraic-managed-roots 0 "^$" "^$")
expect(run algebraic-managed-roots 0 "^11\n22\n44\n33\n55\n44\n33\n$" "^$")

file(WRITE "${work}/generic-class-native.stl" [=[
class Box<T> {
    value: T
    init(value: T) { this.value = value }
    fn read() -> T { return this.value }
    fn replace(value: T) { this.value = value }
    fn publish<U>(value: U) -> U { return value }
    static fn echo(value: T) -> T { return value }
}
fn churn() {
    for (index in 0..100) { discarded: Box<Int> = Box(index) }
}
fn wrap<T>(value: T) -> Box<T> { return Box(value) }
fn main() {
    const number = Box(41)
    number.replace(42)
    const label: Box<String> = wrap("generic class")
    const nested = Box(label)
    churn()
    println(number.read())
    println(nested.read().read())
    println(label.publish(7))
    println(Box.echo("generic static"))
}
]=])
expect(run generic-class-native 0 "^42\ngeneric class\n7\ngeneric static\n$" "^$")

file(WRITE "${work}/generic-class-array-layout.stl" [=[
class Box<T> {
    value: T
    init(value: T) { this.value = value }
}
fn main() { const box = Box(["supported array"]); println(box.value[0]) }
]=])
expect(run generic-class-array-layout 0 "^supported array\n$" "^$")

file(WRITE "${work}/defer-native.stl" [=[
fn early() -> Int {
    value: Int = 4
    defer println(value)
    defer { value = 9; println("inner") }
    return value
}
fn main() {
    defer println("end")
    println(early())
    for (index in 1..5) {
        defer println(index)
        if (index == 1) { continue }
        if (index == 3) { break }
        println("body")
    }
    { defer println("block"); println("before") }
}
]=])
expect(run defer-native 0 "^inner\n9\n4\n1\nbody\n2\n3\nbefore\nblock\nend\n$" "^$")
file(WRITE "${work}/defer-transfer.stl" "fn main() { defer { return } }\n")
expect(check defer-transfer 1 "^$" "cannot return from a defer action")
file(WRITE "${work}/defer-propagate.stl" [=[
fn fail() -> Result<Int, String> { return Err("bad") }
fn run() -> Result<Int, String> {
    defer println("cleanup")
    return Ok(fail()?)
}
fn main() {}
]=])
expect(check defer-propagate 0 "^$" "^$")
expect(build defer-propagate 1 "^$" "Result propagation across an active defer")

file(WRITE "${work}/ffi-scalar.stl" [=[
extern "C" fn abs(value: Int32) -> Int32
extern "C" fn fabs(value: Float64) -> Float64
extern "C" fn putchar(value: Int32) -> Int32
fn magnitude(value: Int32) -> Int32 {
    unsafe { return abs(value) }
}
fn main() {
    println(magnitude(-17))
    unsafe {
        if (true) { println(fabs(-2.5)) }
        putchar(65)
        putchar(10)
    }
}
]=])
expect(check ffi-scalar 0 "^$" "^$")
expect(run ffi-scalar 0 "^17\n2.5\nA\n$" "^$")

file(WRITE "${work}/ffi-outside-unsafe.stl" [=[
extern "C" fn abs(value: Int32) -> Int32
fn main() {
    unsafe { println(abs(-1)) }
    println(abs(-2))
}
]=])
expect(check ffi-outside-unsafe 1 "^$" "C ABI call requires an unsafe block")

file(WRITE "${work}/ffi-signature.stl" [=[
class Box {}
extern "C" fn broken(value: Box) -> String
fn main() {}
]=])
expect(check ffi-signature 1 "^$" "C ABI parameter type.*C ABI result type")

file(WRITE "${work}/ffi-reference.stl" [=[
extern "C" fn abs(value: Int32) -> Int32
fn main() { unsafe { const reference = abs } }
]=])
expect(check ffi-reference 1 "^$" "C ABI functions require a direct call")

file(WRITE "${work}/typed-await.stl" [=[
fn side() -> Int { println("left"); return 2 }
async fn depth(level: Int) -> Int {
    if (level == 0) { return 0 }
    return 1 + await depth(level - 1)
}
async fn fetch(value: Option<Int[]>, fallback: Int) -> Option<Int[]> {
    for (index in 0..300) { const discarded = [index + fallback] }
    return value
}
async fn run() -> Unit { println("unit") }
async fn label() -> String { return "label" }
async fn main() -> Int {
    const n = side() + await depth(10000)
    println(n)
    const task = fetch(Some([42, n]), 2)
    const waste = await fetch(None, n)
    println(waste.isSome)
    println((await task).value[0])
    const more = await fetch(None, n)
    println((await task).value[1])
    if (false && (await fetch(None, 0)).isSome) { println("unexpected") }
    println(true ? await label() : "wrong")
    await run()
    return 0
}
]=])
expect(run typed-await 0 "^left\n10002\nfalse\n42\n10002\nlabel\nunit\n$" "^$")

file(WRITE "${work}/await-control.stl" [=[
async fn flag(value: Bool) -> Bool { return value }
async fn missing() -> Result<Int, String> { return Err("missing") }
async fn chain() -> Result<Int, String> { return Ok((await missing())? + 1) }
async fn fallback() -> String { println("fallback"); return "fallback" }
async fn defaultValue() -> Int { return 9 }
async fn apply(value: Int = await defaultValue()) -> Int { return value }
class Counter {
    value: Int = 8
    async fn read() -> Int { return this.value }
}
async fn main() {
    count: Int = 0
    const predicate: async (Bool) -> Bool = flag
    while (await predicate(count < 3)) { count = count + 1 }
    println(count)
    if (false && await flag(true)) { println("unexpected") }
    if (true || await flag(false)) { println("short circuit") }
    const some: String? = "some"
    const none: String? = null
    println(some ?? await fallback())
    println(none ?? await fallback())
    println((await chain()).error)
    println(await apply())
    println(await Counter().read())
}
]=])
expect(run await-control 0 "^3\nshort circuit\nsome\nfallback\nfallback\nmissing\n9\n8\n$" "^$")

file(WRITE "${work}/generic-aggregate-field.stl" [=[
enum Payload<T> { Empty, Data(T) }
class Holder { value: Payload<Option<Int[]>> = Payload.Empty() }
class Box<T> { value: T; init(value: T) { this.value = value } }
fn churn() { for (index in 0..300) { const discarded = [index] } }
fn main() {
    const record = Holder()
    churn()
    record.value = Payload.Data(Some([42, 60]))
    churn()
    const copy = Box(record.value)
    record.value = Payload.Empty()
    churn()
    match (copy.value) {
        Empty => { println("missing") }
        Data(array) => { println(array.value[0]) }
    }
}
]=])
expect(run generic-aggregate-field 0 "^42\n$" "^$")
expect(llvm generic-aggregate-field 0 "getelementptr [(]%st[.]class[0-9]+, ptr null, i32 0, i32 1, i32 1, i32 1[)]" "^$")
expect(llvm generic-aggregate-field 0 "call void @stalium_runtime_v1_gc_write_barrier[(]ptr %runtime" "^$")

include("${CMAKE_CURRENT_LIST_DIR}/native_patterns.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/native_closures.cmake")

file(WRITE "${work}/constructor-dispatch.stl" [=[
class Base {
    init() { println(this.read()) }
    fn read() -> Int { return 1 }
}
class Child : Base {
    values: Int[] = [42]
    init() { super() }
    fn read() -> Int { return this.values[0] }
}
fn main() { const child = Child(); println(child.read()) }
]=])
expect(run constructor-dispatch 0 "^1\n42\n$" "^$")

file(WRITE "${work}/dispatch-defaults.stl" [=[
class Base {
    protected fn baseValue() -> Int { return 40 }
    fn id(value: Int = this.baseValue(), offset: Int = value + 1) -> Int {
        return offset
    }
}
class Child : Base {
    protected fn baseValue() -> Int { return 41 }
    fn id(value: Int, offset: Int) -> Int { return offset }
}
interface Reader<T> { fn read<U>(value: T, other: U, n: Int = 42) -> Int }
class Concrete : Reader<Int> {
    fn read<U>(value: Int, other: U, n: Int) -> Int { return value + n }
}
async fn defaultValue() -> Int { return 42 }
interface AsyncReader { async fn read(value: Int = await defaultValue()) -> Int }
class AsyncConcrete : AsyncReader { async fn read(value: Int) -> Int { return value } }
fn through(value: Base) -> Int { return value.id() }
async fn main() {
    println(through(Child()))
    const reader: Reader<Int> = Concrete()
    println(reader.read(0, "text"))
    const future: AsyncReader = AsyncConcrete()
    println(await future.read())
}
]=])
expect(run dispatch-defaults 0 "^42\n42\n42\n$" "^$")

file(WRITE "${work}/dispatch-class-overload.stl" [=[
class Animal {}
class Dog : Animal {}
class Base {
    fn dine(meal: Animal) -> Int { return 13 }
    fn dine(meal: Dog) -> Int { return 42 }
}
class Derived : Base {
    fn dine(meal: Animal) -> Int { return 35 }
    fn dine(meal: Dog) -> Int { return 60 }
}
fn main() { const value: Base = Derived(); println(value.dine(Dog())) }
]=])
expect(run dispatch-class-overload 0 "^60\n$" "^$")

file(WRITE "${work}/dispatch-overload.stl" [=[
class Animal {}
class Dog : Animal {}
interface Eater<in T> { fn dine(meal: T) -> Int }
class Host : Eater<Animal> {
    fn dine(meal: Animal) -> Int { return 42 }
    fn dine(meal: Dog) -> Int { return 13 }
}
fn through(host: Eater<Dog>) -> Int { return host.dine(Dog()) }
fn main() { println(through(Host())) }
]=])
expect(run dispatch-overload 0 "^42\n$" "^$")

file(WRITE "${work}/dispatch-async-variant.stl" [=[
class Base { fn value() -> Int { return 1 } }
class Child : Base { fn value() -> Int { return 42 } }
interface Factory<out T> { async fn get() -> T }
class Source : Factory<Child> { async fn get() -> Child { return Child() } }
async fn main() {
    const source: Factory<Base> = Source()
    const item = await source.get()
    println(item.value())
}
]=])
expect(run dispatch-async-variant 0 "^42\n$" "^$")

file(WRITE "${work}/dispatch-interface-dual.stl" [=[
class Animal {}
class Dog : Animal {}
interface AnimalEater { fn dine(meal: Animal) -> Int }
interface DogEater { fn dine(meal: Dog) -> Int }
class Host : AnimalEater, DogEater {
    fn dine(meal: Animal) -> Int { return 1 }
    fn dine(meal: Dog) -> Int { return 42 }
}
fn main() { const object: DogEater = Host(); println(object.dine(Dog())) }
]=])
expect(run dispatch-interface-dual 0 "^42\n$" "^$")

file(WRITE "${work}/dispatch-interface-dual-variant.stl" [=[
class Animal {}
class Dog : Animal {}
interface Eater<in T> { fn dine(meal: T) -> Int }
interface Other { fn dine(meal: Dog) -> Int }
class Host : Other, Eater<Animal> {
    fn dine(meal: Dog) -> Int { return 1 }
    fn dine(meal: Animal) -> Int { return 42 }
}
fn main() { const object: Eater<Dog> = Host(); println(object.dine(Dog())) }
]=])
expect(run dispatch-interface-dual-variant 0 "^42\n$" "^$")

file(WRITE "${work}/dispatch-sibling-interface.stl" [=[
class Animal {}
class Dog : Animal {}
interface Eater<in T> { fn dine(meal: T) -> Int }
interface AnimalHost : Eater<Animal> {}
interface DogHost : Eater<Dog> {}
class Host : AnimalHost, DogHost {
    fn dine(meal: Animal) -> Int { return 1 }
    fn dine(meal: Dog) -> Int { return 42 }
}
fn main() { const object: Eater<Dog> = Host(); println(object.dine(Dog())) }
]=])
expect(run dispatch-sibling-interface 0 "^42\n$" "^$")

configure_file("${CMAKE_CURRENT_LIST_DIR}/../examples/native_features.stl"
  "${work}/native-features.stl" COPYONLY)
expect(run native-features 0 "^57\n$" "^$")
