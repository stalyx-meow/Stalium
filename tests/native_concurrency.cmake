set(work "${CMAKE_CURRENT_BINARY_DIR}/native-concurrency-cli")
file(MAKE_DIRECTORY "${work}")

function(expect command program status output diagnostic)
  execute_process(COMMAND "${COMPILER}" "${command}" "${work}/${program}.stl"
    WORKING_DIRECTORY "${work}" RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err
    TIMEOUT 15)
  if(NOT result STREQUAL status OR NOT out MATCHES "${output}" OR NOT err MATCHES "${diagnostic}")
    message(FATAL_ERROR "${command} ${program}: exit ${result}, stdout=[${out}], stderr=[${err}]")
  endif()
endfunction()

file(WRITE "${work}/structured-concurrency.stl" [=[
fn twice(value: Int) -> Int { return value * 2 }
fn runJobs(group: TaskGroup) -> Int {
    const first = spawnTask(group, twice, 21)
    const second = spawnTask(group, (value: Int) => value + 1, 19)
    return joinTask(group, first).value + joinTask(group, second).value
}
fn main() {
    println(withTaskGroup(runJobs))
    const thread = startThread(twice, 21)
    println(joinThread(thread).value)
    println(joinThread(thread).value)
}
]=])
expect(run structured-concurrency 0 "^62\n42\n42\n$" "^$")

file(WRITE "${work}/cooperative-cancellation.stl" [=[
fn job(value: Int) -> Int {
    while (!isCancelled()) {}
    return value
}
fn scope(group: TaskGroup) -> Int {
    const child = spawnTask(group, job, 42)
    println(cancelTasks(group))
    return joinTask(group, child).value
}
fn main() { println(withTaskGroup(scope)); println(isCancelled()) }
]=])
expect(run cooperative-cancellation 0 "^true\n42\nfalse\n$" "^$")

file(WRITE "${work}/unsafe-thread-capture.stl" [=[
fn main() {
    const delta = 10
    const handle = startThread((value: Int) => value + delta, 30)
}
]=])
expect(check unsafe-thread-capture 1 "^$" "capture-free")

file(WRITE "${work}/async-io-fixture.txt" "*x")
file(WRITE "${work}/async-io.stl" [=[
async fn main() {
    const first = asyncReadByte("async-io-fixture.txt", 0)
    println(await asyncSleep(1))
    println(await first)
    println(await first)
    println(await asyncReadByte("async-io-fixture.txt", 2))
    println(await asyncReadByte("async-io-missing.txt", 0))
}
]=])
expect(run async-io 0 "^0\n42\n42\n-1\n-2\n$" "^$")

file(WRITE "${work}/worker-async-io.stl" [=[
async fn read(offset: Int) -> Int { return await asyncReadByte("async-io-fixture.txt", offset) }
fn readOnWorker(offset: Int) -> Int { return blockOn(read(offset)) }
fn scope(group: TaskGroup) -> Int {
    const first = spawnTask(group, readOnWorker, 0)
    const second = spawnTask(group, readOnWorker, 1)
    return joinTask(group, first).value + joinTask(group, second).value
}
fn main() { println(withTaskGroup(scope)) }
]=])
expect(run worker-async-io 0 "^162\n$" "^$")

file(WRITE "${work}/group-captures.stl" [=[
class Box { number: Int = 42 }
fn churnAndRead(box: Box) -> Int {
    for (index in 0..400) { const discarded = [index] }
    return box.number
}
fn main() {
    const box = Box()
    println(withTaskGroup((group: TaskGroup) => churnAndRead(box)))
    println(box.number)
}
]=])
expect(run group-captures 0 "^42\n42\n$" "^$")

file(WRITE "${work}/expired-group.stl" [=[
fn save(handles: TaskGroup[], group: TaskGroup) -> Int { handles[0] = group; return 1 }
fn main() {
    handles: TaskGroup[] = []
    withTaskGroup((outer: TaskGroup) => verifyExpired([outer]))
}
fn verifyExpired(handles: TaskGroup[]) -> Int {
    withTaskGroup((group: TaskGroup) => save(handles, group))
    println(cancelTasks(handles[0]))
    return 0
}
]=])
expect(run expired-group 0 "^false\n$" "^$")

configure_file("${CMAKE_CURRENT_LIST_DIR}/../examples/gc_concurrency.stl"
  "${work}/gc-concurrency.stl" COPYONLY)
expect(run gc-concurrency 0 "^42\n42\n42\n0\n$" "^$")
