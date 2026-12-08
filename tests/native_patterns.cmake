file(WRITE "${work}/match-nested-guards.stl" [=[
enum Event<T> { Entry(Option<T>, Bool), Empty }
fn read(value: Event<Int>) -> Event<Int> { println("subject"); return value }
fn allow(value: Int) -> Bool { println(value); return value > 3 }
fn inspect(value: Event<Int>) -> Int {
    match (read(value)) {
        Event.Entry(Option.Some(number), true) if (allow(number)) => return number
        Entry(Some(2), true) => return 20
        Entry(Some(_), true) => return 30
        Entry(Some(_), false) => return 40
        Entry(Option.None, _) => return 50
        Empty => return 60
    }
}
fn main() {
    println(inspect(Event.Entry(Some(42), true)))
    println(inspect(Event.Entry(Some(2), true)))
    println(inspect(Event.Entry(Some(5), false)))
    println(inspect(Event.Entry(None, false)))
}
]=])
expect(run match-nested-guards 0 "^subject\n42\n42\nsubject\n2\n20\nsubject\n40\nsubject\n50\n$" "^$")

file(WRITE "${work}/match-nested-literals.stl" [=[
enum Mood { Happy, Sad }
enum Signal { Data(String?, Int8, Float32, Mood, Char), End }
fn pick(item: Signal) -> Int {
    match (item) {
        Data(null, -42, -2.5, Mood.Happy, 'x') => return 1
        Data(name, n, x, Mood.Sad, char) if (n == -1) => return 2
        Data(_, _, _, _, _) => return 3
        End => return 4
    }
}
fn main() {
    println(pick(Signal.Data(null, -42, -2.5, Mood.Happy, 'x')))
    println(pick(Signal.Data("I", -1, 0.0, Mood.Sad, 'x')))
    println(pick(Signal.Data(null, -1, 0.0, Mood.Happy, 'x')))
}
]=])
expect(run match-nested-literals 0 "^1\n2\n3\n$" "^$")

file(WRITE "${work}/match-guarded-fallback.stl" [=[
fn reject() -> Bool { println("test"); return false }
fn main() {
    match (true) {
        _ if (reject()) => println("wrong")
        true => println("fallback")
        false => println("false")
    }
}
]=])
expect(run match-guarded-fallback 0 "^test\nfallback\n$" "^$")

file(WRITE "${work}/match-generic-guard.stl" [=[
fn select<T>(input: Option<T>, fallback: T, enabled: Bool) -> T {
    match (input) {
        Some(value) if (enabled) => return value
        _ => return fallback
    }
}
fn main() {
    println(select(Some("present"), "fallback", true))
    println(select(Some(42), 10, false))
}
]=])
expect(run match-generic-guard 0 "^present\n10\n$" "^$")

file(WRITE "${work}/match-guard-await.stl" [=[
async fn decide(value: String) -> Bool { return value == "ok" }
async fn inspect(value: Option<String>) -> Int {
    match (value) {
        Some(text) if (await decide(text)) => { println(text); return 10 }
        Some(text) => { println(text); return 20 }
        None => return 30
    }
}
async fn main() {
    println(await inspect(Some("ok")))
    println(await inspect(Some("other")))
}
]=])
expect(run match-guard-await 0 "^ok\n10\nother\n20\n$" "^$")

file(WRITE "${work}/match-guard-coverage.stl" [=[
fn check(value: Option<Bool>) {
    match (value) {
        Some(true) => {}
        Some(false) if (true) => {}
        None => {}
    }
}
fn main() {}
]=])
expect(check match-guard-coverage 1 "^$" "non-exhaustive match.*Some")

file(WRITE "${work}/match-nested-subsumed.stl" [=[
enum Item { Pair(Bool, Bool), Empty }
fn main() {
    match (Item.Empty) {
        Pair(true, _) => {}
        Pair(true, false) => {}
        Pair(false, _) => {}
        Empty => {}
    }
}
]=])
expect(check match-nested-subsumed 1 "^$" "duplicate match pattern or unreachable match arm")

file(WRITE "${work}/match-invalid-guard.stl" [=[
fn main() { match (true) { _ if (42) => {}, _ => {} } }
]=])
expect(check match-invalid-guard 1 "^$" "match guard type: expected Bool, found Int")

file(WRITE "${work}/match-guard-parens.stl" [=[
fn main() { match (true) { _ if true => {}, _ => {} } }
]=])
expect(check match-guard-parens 1 "^$" "expected '\\('")

file(WRITE "${work}/match-nested-literal-type.stl" [=[
fn main() {
    const value: Option<Int> = Some(42)
    match (value) { Some("wrong") => {}, _ => {} }
}
]=])
expect(check match-nested-literal-type 1 "^$" "pattern literal type: expected Int, found String")
