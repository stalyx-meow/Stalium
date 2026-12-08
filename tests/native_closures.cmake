file(WRITE "${work}/closures.stl" [=[
class Box { label: String = "kept" }
class Callback {
    apply: (Int) -> String
    init(callback: (Int) -> String) { this.apply = callback }
}
fn buildClosure(box: Box, base: Int) -> (Int) -> String {
    return (value: Int) => value > base ? box.label : "small"
}
fn addOne(value: Int) -> Int { return value + 1 }
fn select(flag: Bool, base: Int) -> (Int) -> Int {
    return flag ? ((value: Int) => base + value) : addOne
}
fn generic<T>(value: T) -> () -> T { return () => value }
fn nested(value: Int) -> () -> () -> Int { return () => () => value }
fn main() {
    count: Int = 10
    const snapshot = (value: Int) => count + value
    count = 100
    println(snapshot(2))
    println(select(false, 40)(5))
    println(select(true, 40)(2))
    println(generic("generic")())
    println(nested(55)()())
    const saved = Callback(buildClosure(Box(), 5))
    const missing: ((Int) -> Int)? = null
    const present: ((Int) -> String)? = saved.apply
    for (index in 0..300) { const spare = Box() }
    println((present ?? buildClosure(Box(), 100))(7))
    println(saved.apply(2))
    println((missing ?? addOne)(7))
}
]=])
expect(run closures 0 "^12\n6\n42\ngeneric\n55\nkept\nsmall\n8\n$" "^$")

file(WRITE "${work}/closure-scope.stl" [=[
fn main() {
    const read = () => missing
}
]=])
expect(check closure-scope 1 "^$" "unknown name 'missing'")

file(WRITE "${work}/closure-variance.stl" [=[
class Base { fn read() -> Int { return 42 } }
class Derived : Base {}
fn get(value: Base) -> Derived { return Derived() }
fn main() {
    const original: (Base) -> Derived = (value: Base) => get(value)
    const adapted: (Derived) -> Base = original
    const named: (Derived) -> Base = get
    println(adapted(Derived()).read())
    println(named(Derived()).read())
}
]=])
expect(run closure-variance 0 "^42\n42\n$" "^$")

file(WRITE "${work}/closure-receiver-capture.stl" [=[
class Base {
    fn value() -> Int { return 1 }
    fn delayed() -> () -> Int { return () => this.value() }
}
class Child : Base {
    number: Int = 42
    fn value() -> Int { return this.number }
    fn delayedBase() -> () -> Int { return () => super.value() }
}
fn main() {
    const call = Child().delayed()
    const base = Child().delayedBase()
    for (i in 0..500) { const unused = Child() }
    println(call())
    println(base())
}
]=])
expect(run closure-receiver-capture 0 "^42\n1\n$" "^$")
