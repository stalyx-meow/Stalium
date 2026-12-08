# Stalium 语言手册

[English](LANGUAGE_GUIDE.md) · [版本兼容政策](COMPATIBILITY.md)

本手册面向 Stalium 0.1 的使用者，从第一个程序讲到模块、异步任务与原生互操作。macOS ARM64、Linux x86-64 和 Windows x64 支持原生构建与执行。在 Windows 上，`staliumc.exe build main.stl` 会生成 `main.exe`。 [Windows 构建环境](../cmake/README.md#windows-x64)

| 从这里开始 | 语言专题 | 参考 |
| --- | --- | --- |
| [构建和运行](#getting-started) | [绑定、类型和函数](#values-and-types) | [命令行工具](#command-line-tools) |
| [第一个程序](#first-program) | [表达式与控制流](#functions-and-control-flow) | [内置 API](#built-in-api) |
| [多文件模块](#modules) | [集合与可空类型](#collections-and-nullability) | [实现范围](#implementation-status) |
| | [类、接口与枚举](#nominal-types) | [语言规范与内部资料](#specifications) |
| | [错误、清理与 C ABI](#errors-and-cleanup) | |
| | [异步任务](#asynchronous-tasks) | |

<a id="getting-started"></a>
## 构建和运行

0.1.0 预览版提供 macOS ARM64、Linux x86-64 和 Windows x64 的预编译包。要运行本手册中的原生集合、动态分派、闭包和模式匹配新功能，请构建当前源码。 [下载和校验文件](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1) · [预览版源码](https://github.com/stalyx-meow/Stalium/tree/v0.1.0-preview.1)

在仓库根目录运行以下命令。构建需要 C++20 编译器、CMake 3.25 或更新版本，以及 Ninja。原生构建使用主机 Clang 处理 LLVM IR 并链接运行时。启用 LLVM 21.1 SDK 后也可以在编译器进程内生成目标文件。Release 配置使用锁定版本的 GoogleTest。 [构建和离线依赖说明](../cmake/README.md)

```sh
cmake --preset release
cmake --build --preset release
ctest --preset release --output-on-failure
cmake --install build/release --prefix "$PWD/build/install"
export PATH="$PWD/build/install/bin:$PATH"
staliumc --version
```

`--version` 显示编译器版本、语言版本和源码包兼容线。本手册对应 `0.1.0` 和包兼容线 `0.1`。移动安装时，请将 `bin` 和 `lib` 目录放在一起。

<a id="command-line-tools"></a>
## 命令行工具

| 命令 | 行为 |
| --- | --- |
| `staliumc --version` | 显示编译器版本、语言版本及包兼容线 |
| `staliumc tokens program.stl` | 输出 token 类型、原文和半开字节区间，并保留文档注释 |
| `staliumc parse program.stl` | 验证词法和语法，成功时无输出 |
| `staliumc check program.stl` | 检查源码、名称和类型，成功时无输出 |
| `staliumc hir program.stl` | 输出类型检查后的 HIR，保留泛型模板 |
| `staliumc mir program.stl` | 输出通过验证的具体 MIR，包括基本块、分支和返回 |
| `staliumc llvm program.stl` | 输出 LLVM IR 及 DWARF 行号所需的源码位置 |
| `staliumc build program.stl -o program` | 生成原生可执行文件。省略 `-o` 时，Windows 使用 `.exe` 扩展名。macOS 和 Linux 移除源码扩展名，无扩展名时追加 `.out` |
| `staliumc test path` | 运行指定测试文件，或递归发现目录中的 `*.test.stl` 文件 |
| `staliumc run program.stl` | 在临时目录中构建和执行，返回程序的退出状态 |

诊断的行号和列号从 1 开始，列按 UTF-8 字节计数。Token 的字节偏移从 0 开始。输入或命令用法错误返回 `2`，编译错误返回 `1`。

<a id="first-program"></a>
## 第一个程序

将下面的代码保存为 `hello.stl`。

```stalium
fn main() {
    println("Hello, Stalium!")
}
```

```sh
staliumc check hello.stl
staliumc run hello.stl
staliumc build hello.stl -o hello
./hello
```

`check` 成功时无输出。`run` 和生成的可执行文件都会打印 `Hello, Stalium!`。

### 从一个完整程序认识语言

将下面的程序保存为 `tour.stl`。它演示循环、集合、可空值、结果类型和模式匹配。

<!-- stalium-test: start -->
```stalium
use Count = Int
use distinct UserId = Int

/** 将前 limit 个非负整数相加。 */
fn sum(limit: Count) -> Count {
    total: Count = 0
    index: Count = 0
    while (index < limit) {
        total = total + index
        index = index + 1
    }
    return total
}

fn main() {
    const label = "Stalium"
    println(label)
    println(sum(5))
    println('\u{4F60}')
    println(12.5 / 2.0)
    println(true && !false)
    const left = sum(5)
    const values: Int[] = [left, 20, 30]
    println(values[1])
    println(values.length)
    sumOfValues: Int = 0
    for (value in values) {
        sumOfValues = sumOfValues + value
    }
    println(sumOfValues)
    const name: String? = null
    println(name ?? "default")
    const scores: Map<String, Int> = {"one": left, "two": 2}
    println(scores["one"])
    const labels = Set {"compiler", "runtime"}
    println(labels.contains("compiler"))
    const ready: Option<Int> = Some(40)
    println(ready.value)
    const outcome: Result<Int, String> = Ok(2)
    println(outcome.isOk)
    const id: UserId = 7 as UserId
    println(id as Int)
    match (outcome) {
        Ok(value) => println(value ** 3)
        Err(message) => println(message)
    }
}
```
<!-- stalium-test: end -->

```sh
staliumc run tour.stl
```

```text
Stalium
10
你
6.25
true
20
3
60
default
10
true
40
true
7
8
```

## 源码、注释和字面量

源码采用 UTF-8，标识符区分大小写。标识符首字符可以是 ASCII 字母或下划线，后续字符还可以使用数字。普通局部变量名采用 `camelCase`，类型名采用 `PascalCase`。`let` 可作为标识符。

行注释以 `//` 开头。块注释用 `/* ... */` 包围，并允许嵌套。`/** ... */` 由词法器保留为文档注释 token，解析器跳过它来读取声明和表达式。

| 字面量 | 写法 | 类型或规则 |
| --- | --- | --- |
| 整数 | `42`、`0x2A`、`0b101010`、`0o52`、`1_000` | `Int`，下划线只能位于两个同一部分的数字之间 |
| 浮点数 | `6.25`、`1.25e1`、`2E+3` | `Float64`，有小数点时两侧都需要数字 |
| 布尔值 | `true`、`false` | `Bool` |
| 字符 | `'你'`、`'\u{1F642}'` | `Char`，解码后必须恰好有一个 Unicode 标量 |
| 字符串 | `"你好"`、`"A\0B"` | `String`，保留解码后的 UTF-8 字节和长度 |

引号内部支持 `\\`、`\"`、`\'`、`\n`、`\r`、`\t`、`\0` 和 `\u{HEX}`。`HEX` 为 1 至 6 个十六进制数字，必须表示有效的 Unicode 标量。普通字符串和字符字面量都需要在同一行闭合。

<a id="values-and-types"></a>
## 绑定、类型和函数

- `total: Int = 0` 声明一个可重新赋值的局部变量。声明需要初始化值。
- `const total = 0` 根据初始化值推断类型，并禁止重新赋值。`const total: Int = 0` 可以显式写出类型。
- `use distinct UserId = Int` 声明独立名义类型。可以用 `7 as UserId`
  构造值，再以 `id as Int` 转回底层类型。可以包装原生编译器支持的可存储类型，
  包括整数数组、集合、有类型参数的原生 Option 和 Result、无载荷枚举以及其他
  distinct 类型。每次转换跨越一层。底层类型支持等值比较时，同一 distinct 类型
  的值也可以比较是否相等。访问集合元素、解包载荷和打印都需要先转回底层类型。
- `use Count = Int` 声明透明别名，与目标类型具有相同身份。别名可以引用同一文件中后面声明的别名。循环别名会产生诊断。
- `fn add(a: Int, b: Int) -> Int { return a + b }` 声明函数。省略返回类型表示 `Unit`。带默认值的参数排在末尾。同步自由函数的缺省实参在调用时从左到右求值，默认表达式可以使用前面的参数。
- `(Int) -> Int` 表示函数值类型，可以绑定匹配的自由函数并通过 `f(1)` 间接调用，例如 `const f: (Int) -> Int = identity`。Lambda 支持原生编译。`(value: Int) => value + offset` 在创建时按值捕获 `offset`。捕获对象或集合时保存其引用。闭包可以作为参数传递或作为结果返回。
- 局部绑定的作用域为所在块。内部块可以声明同名绑定，同一作用域内重复声明会产生诊断。
- 原生程序入口是无参数的 `main`，返回 `Unit` 或 `Int`。返回 `Unit` 表示成功退出。`Int` 的低 32 位交给宿主 C 入口，调用端可见的状态位数由操作系统决定。

| 类型 | 当前行为 |
| --- | --- |
| `Int`、`Int64` | macOS ARM64 上同为有符号 64 位整数 |
| `Int8`、`Int16`、`Int32`、`UInt8`、`UInt16`、`UInt32`、`UInt64` | 固定宽度整数，字面量按类型上下文检查范围 |
| `Float32` | IEEE 754 单精度 |
| `Float64` | IEEE 754 双精度，支持算术、余数和比较 |
| `Bool` | 用于条件、短路逻辑和等值比较 |
| `Char` | 单个 Unicode 标量，大小比较按码点值排序 |
| `String` | 当前支持静态字面量，以及作为参数、局部变量和返回值传递 |
| `Array<T>` 或 `T[]` | 支持索引读写与顺序遍历的定长数组 |
| `Map<K, V>` | 支持索引读取、插入或更新的键值映射 |
| `Set<T>` | 支持去重和成员查询的集合 |
| `String?`、`T[]?`、可空 Map 和 Set | 可空引用，可用 `??` 转为非空值 |
| `Unit` | 无结果类型，可作为函数返回类型 |
| `Never` | 函数不会正常返回，可标注永久循环的函数 |

整数与浮点表达式需要匹配的操作数类型。`println` 接受数值、布尔值、字符或字符串，写入标准输出并追加一个换行。

<a id="functions-and-control-flow"></a>
## 表达式与控制流

下表从高到低列出当前可生成原生代码的表达式。

| 优先级 | 操作 | 说明 |
| --- | --- | --- |
| 最高 | 调用 `f(x)`、括号 `(x)` | 调用参数从左到右求值 |
| 一元 | `+`、`-`、`!`、`~` | `!` 作用于 `Bool`，`~` 对 `Int` 按位取反 |
| 乘方 | `**` | 两侧均为 `Int`，从右向左结合。负指数会触发陷阱 |
| 转换 | `as` | 显式转换 distinct 值及其底层类型 |
| 乘除 | `*`、`/`、`%` | 数字操作数类型需一致 |
| 加减 | `+`、`-` | 数字操作数类型需一致 |
| 移位 | `<<`、`>>` | 两侧为相同的整数类型。有符号右移保留符号，移位量超出类型位宽范围时触发陷阱 |
| 顺序比较 | `<`、`<=`、`>`、`>=` | 数字、字符。比较不可链式使用 |
| 等值比较 | `==`、`!=` | 数字、字符、布尔值、字符串 |
| 按位与 | `&` | 两侧为相同的整数类型 |
| 按位异或 | `^` | 两侧为相同的整数类型 |
| 按位或 | `\|` | 两侧为相同的整数类型 |
| 逻辑与 | `&&` | 左侧为假时跳过右侧 |
| 逻辑或 | `\|\|` | 左侧为真时跳过右侧 |
| 空值回退 | `??` | 左侧为空时才求值右侧，结果类型为左侧的非空类型 |
| 整数区间 | `..`、`..=` | 原生编译器支持将其直接用作 `for` 的遍历对象 |

字符串等值比较按长度和 UTF-8 字节判断。整数加减乘和取负按类型位宽回绕。`Int` 的乘方也按 64 位回绕，`0 ** 0` 为 `1`。一元取负比乘方优先，所以 `-2 ** 2` 为 `4`。整数除法向零截断。整数除数为零会触发运行时陷阱。浮点运算按 IEEE 754 处理无穷大、NaN 和带符号的零。NaN 参与的顺序比较和 `==` 为假，`!=` 为真。

`if`、`else if` 和 `while` 的条件必须是 `Bool`，并用括号包围。
`for` 头部也必须用括号包围。循环体必须用花括号包围。`loop` 无条件重复，`break` 退出最内层循环，`continue` 开始最内层循环的下一次迭代。

`for (index in 0..3)` 依次访问 `0`、`1`、`2`。`for (index in 0..=3)`
还会访问 `3`。编译器按从左到右的顺序各求值一次上下界。下界大于上界时循环体不执行。

普通语句由换行、分号或当前块的右花括号结束。若 `return` 带返回值，表达式应从同一行开始。二元运算符前的换行会结束当前表达式。赋值是语句。

条件表达式写作 `ready ? first : second`，只求值选中的分支。条件问号前留空格，
Result 传播的问号紧贴表达式，例如 `operation()?`。复合赋值包括 `count += 1`
和 `name ??= "default"`。
`is` 和 `as` 的目标可以写复合类型。泛型参数和可空后缀紧贴类型，
例如 `value is Array<Int>?`。可对转换结果加括号后使用传播运算符，例如
`(value as T)?`。

<a id="collections-and-nullability"></a>
## 复合类型、声明与集合

`T[]` 在语法树中等价于 `Array<T>`。例如 `Int[][]` 表示
`Array<Array<Int>>`。解析器还识别 `String?`、`Map<String, Int>`、
`Set<Int>`、`(Int, Bool) -> String` 和 `async (Request) -> Response`。
连续的 `>>` 在类型参数中可以关闭两层泛型，在表达式中仍表示右移。

数组字面量形如 `[1, 2, 3]`，允许末尾逗号。元素按源码顺序求值，每次求值都创建独立的定长数组。具有原生存储布局的类型可以作为元素，包括嵌套集合与受 GC 管理的对象。`values[0]` 读取首项，`values[0] = 4` 写入首项，`values.length` 返回项数。负索引和越界索引会触发运行时陷阱。
空字面量 `[]` 需要类型上下文，例如 `const empty: Int[] = []`。
`for (value in values)` 从左到右遍历数组，遍历表达式只求值一次。
循环体内可以使用 `break` 和 `continue`。

Map 的值可以使用具有原生存储布局的类型。Map 的键和 Set 的元素支持标量、字符串，以及所有载荷都可判等的代数值。字面量从左到右求值，重复键以后面的值为准，重复 Set 元素会合并。两个集合都支持 `.length` 和 `.contains(key)`。空字面量需要对应的类型上下文。`map[key] = value` 插入或覆盖，`map[key] += 1` 更新已有值。键缺失时，读取或复合赋值会触发陷阱。复合赋值只求值一次接收者和索引。`const` 绑定允许通过引用写入集合。

`const name: String? = null` 声明可空字符串。非空值可赋给同类型的可空
绑定。纯 `null` 需要类型上下文。使用 `value ?? fallback` 取出非空值或按需算出回退值。
`value?.member` 在接收者为空时跳过成员读取。引用成员保留一层可空性，值成员返回
`Option<T>`，例如可空数组的 `items?.length` 返回 `Option<Int>`。

## 枚举、Option、Result 与重载

无载荷枚举可以定义独立的值类型。例如 `enum State { Ready, Done }`
声明两个枚举值，使用 `State.Ready` 访问。比较只适用于同一种枚举。
可显式指定有符号整数标签。标签或成员名称重复会产生诊断。

`Option<T>` 使用 `Some(value)` 或有类型上下文的 `None`。
`Result<T, E>` 使用 `Ok(value)` 或 `Err(problem)`。载荷支持标量、模块中的
字符串、受支持的托管引用和嵌套代数值。原生等值比较只比较活动分支及其载荷。
局部变量、临时值和堆对象字段中的托管载荷会被 GC 追踪。递归值布局仍有限制。
用 `.isSome` / `.isOk` 检查分支，再读取 `.value` 或 Result 的
`.error`。读取无效分支会触发运行时陷阱。返回同一 Result 类型的
函数内可以写 `operation()?`，成功时获得成功载荷。失败时将错误返回给调用方，
两个 Result 的错误类型必须一致。
`None` 与可空引用使用的 `null` 具有不同类型。

`match (value) { ... }` 是一条语句。匹配对象必须用括号包围，且只求值一次。
类型检查支持 `Bool`、无载荷枚举、载荷枚举和泛型枚举，以及 `Option<T>` 与 `Result<T, E>`。
布尔分支写 `true` 或 `false`。枚举分支可写 `Ready` 或 `State.Ready`。
载荷模式 `Some(value)`、`Ok(value)` 和 `Err(message)` 只在所在分支内绑定变量。
`Some(_)` 只匹配分支并丢弃载荷。单独的 `_` 匹配所有剩余值。
分支体可以是单条简单语句或花括号块，嵌套控制语句放在花括号内。分支必须覆盖全部可能值，重复模式和不可达分支会报错。
构造器载荷可使用 `Some(Ok(value))` 等嵌套模式。`Some(value) if (value > 0)` 在模式匹配并绑定变量后求值。守卫为假时继续尝试下一分支，穷尽性只由无守卫的分支保证。

### 泛型和接口约束

`fn identity<T>(value: T) -> T { return value }` 会从调用参数推断 `T`。
编译器为每一组实际使用的类型实参生成一个具体函数，在递归和重复调用时复用它。
泛型函数和方法可以使用后端支持的类型布局进行实例化。
`T: Display + Clone` 要求类型满足所有列出的接口。泛型类、接口和枚举的类型
由声明及类型实参共同确定，透明别名共享目标类型的身份。
`out T` 表示协变，`in T` 表示逆变，省略标记表示不变。
接口可以用 `use Item` 声明关联类型，实现类用 `use Item = String` 提供具体类型。
检查器校验继承、关联类型约束、成员可见性以及方法签名。

<a id="errors-and-cleanup"></a>
### 异常、清理与指针语法

`try { ... } catch (problem: Error) { ... }` 使用带括号的捕获参数。
`catch { ... }` 捕获其余情况，并放在其他捕获分支之后。
`finally { ... }` 可以跟在捕获分支后，也可以直接跟在 `try` 块后。
使用 `throw expression` 抛出异常。
`defer release()` 和 `defer { release() }` 分别表示延迟表达式和代码块。
离开作用域时按后进先出顺序执行，覆盖正常退出、`return`、`break` 和 `continue`。
返回值先求值，再运行延迟操作。活动 `defer` 中的 Result 错误传播仍有限制。

用 `extern "C" fn abs(value: Int32) -> Int32` 声明外部标量函数，并在
`unsafe { ... }` 中直接调用。当前支持 32 位和 64 位整数及浮点参数和返回值，
也支持 `Unit` 返回值。异常解栈和原始指针解引用仍在开发。

同名函数可按参数类型或数量重载。编译器先比较参数是否匹配，完全匹配
优先于相应的可空转换。两个候选互有优劣或同样匹配时会报歧义。
返回类型不参与重载区分。跨模块调用只考虑公开的重载。

<a id="nominal-types"></a>
### Class、Interface 与载荷枚举声明

`staliumc check` 可以检查 Class 和 Interface 的声明及继承契约。
一个 Class 可以继承一个 Class 并实现多个 Interface。Interface 可以继承多个
Interface。重复基类型、继承循环、签名不兼容和未实现的必需方法会报错。若多个
Interface 提供同一个方法，从同一祖先继承的实现只计一次，更具体的实现优先，
其余冲突需要显式声明解决。载荷枚举声明会检查成员名称、标签和载荷类型。
当前可以原生构建符合布局要求的类，包括使用受支持字段类型实例化的泛型类。
基类初始化期间，`this` 上的方法调用按正在初始化的基类分派。省略的实参取自接收者静态类型选中的声明，补齐实参后再进行动态分派。

综合示例把捕获接口引用的闭包存入集合，并使用继承字段、索引写入和带守卫的嵌套匹配。运行 `build/dev/compiler/staliumc run examples/native_features.stl` 会输出 `57`。 [示例源码](../examples/native_features.stl)
可以构造实例、读取和更新字段，
以及通过基类和接口引用动态调用实际类型的方法。`super.method()` 直接调用基类实现。派生类构造器可以用 `super(参数)` 开头来初始化基类。类赋值复制引用，多个变量可以引用同一对象。
含受支持载荷的枚举也可以原生构造、比较和匹配。

以下示例把具体类、泛型函数和泛型枚举接在一起，运行结果为 `42` 和 `ready`。

<!-- stalium-native-types-test: start -->
```stalium
class Counter {
    value: Int = 0
    init(value: Int) { this.value = value }
    fn read() -> Int { return this.value }
}

enum Message<T> {
    Value(T),
    Empty,
}

fn identity<T>(value: T) -> T { return value }

fn main() {
    const counter = identity(Counter(42))
    const item: Message<String> = Message.Value(identity("ready"))
    println(counter.read())
    match (item) {
        Message.Value(text) => println(text),
        Message.Empty => println("empty"),
    }
}
```
<!-- stalium-native-types-test: end -->

### 仅验证语法的示例

以下示例用于展示声明语法，可交给 `staliumc parse`。其中的导入模块需要另行提供。

<!-- stalium-parse-test: start -->
```stalium
module app.demo
import app.network.{Client, Request as HttpRequest}

use Matrix = Int[][]
use Callback = async (HttpRequest) -> String?
use distinct Score = Int

interface Display {
    fn display() -> String
}

class Box<T: Display> : Display {
    value: T

    init(value: T) {
        this.value = value
    }

    fn display() -> String {
        return this.value.display()
    }
}

enum Result<T, E> { Ok(T), Err(E) }

fn collections() {
    const lookup: Map<String, Int> = {"one": 1, "two": 2,}
    const tags: Set<String> = Set {"compiler", "runtime"}
    const groups: Int[][] = [[1, 2], [3]]
    if (true) {
        println(1)
    }
}
```
<!-- stalium-parse-test: end -->

`{key: value}` 只有在表达式位置才表示 Map。语句开头的花括号引入块，
如果要在该位置写 Map 字面量，可以加括号。控制流头部的括号将表达式与后续语句块区分开。

<a id="modules"></a>
## 多文件模块

从入口源码所在目录查找导入。入口文件如果声明了与文件路径匹配的
`module`，编译器按该路径推导项目根目录。`import lib.math` 指向根目录
下的 `lib/math.stl`，导入后的限定名为 `math`。限定名也可通过 `as`
修改。若完整路径没有对应文件，编译器会尝试把最后一段当作模块成员。

在 `lib/math.stl` 中定义公开函数或透明类型别名，入口文件即可使用
`import lib.math.{twice as double, Count}` 或
`import lib.math as math`，并调用 `math.twice(21)`。跨模块访问要求
声明标记为 `public`。只有入口文件中的 `main` 作为程序入口。
所有导入文件会一起检查，诊断指向各自的源文件。

将下面的代码保存为 `lib/math.stl`。

```stalium
module lib.math
public fn twice(value: Int) -> Int { return value * 2 }
```

在项目根目录创建 `main.stl`。

```stalium
import lib.math.{twice as double}

fn main() {
    println(double(21))
}
```

运行 `staliumc run main.stl` 会打印 `42`。

<a id="asynchronous-tasks"></a>
## 惰性任务

`async fn` 调用返回惰性的 `Task<T>`，其中 `T` 是函数返回类型。参数在创建时按值
保存，第一次 `await` 时执行函数体，后续等待复用结果。原生任务支持当前后端可表示
的参数和返回类型，包括 `Unit`、托管引用及代数值。`await` 可以出现在表达式中，
例如 `println(1 + await pending)`，求值顺序和短路规则保持一致。运行时会追踪
待执行任务的参数、挂起帧和缓存结果中的托管引用。

```stalium
async fn increment(value: Int) -> Int {
    return value + 1
}

async fn main() -> Int {
    const pending: Task<Int> = increment(41)
    println(await pending)
    return 0
}
```

### 任务组、线程和异步 I/O

`withTaskGroup` 打开任务组，作用域返回前等待全部子任务。用 `spawnTask(group, entry, argument)` 调度子任务，`joinTask(group, child)` 返回 `Option<Int>`。`cancelTasks(group)` 发出协作取消请求，子任务可以用 `isCancelled()` 检查。任务组体可以捕获本地值。

`startThread(entry, argument)` 创建独立的系统线程，`joinThread` 等待并读取结果。工作任务和原生线程都接受直接传入的无捕获 `(Int) -> Int` 函数或 Lambda，每个任务使用自己的运行时和堆。

`await asyncReadByte(path, offset)` 从普通文件按字节偏移读取，返回 `0` 到 `255`，到达文件尾返回 `-1`。`await asyncSleep(milliseconds)` 等待定时器并返回 `0`。两者遇到无效参数、失败或取消时返回 `-2`。同步函数可以用 `blockOn(task)` 等待 `Task<Int>`。文件读取和定时器由各自的服务处理，等待 I/O 的工作线程会停到操作完成或收到取消。 [并发模型](CONCURRENCY.md) · [可运行示例](../examples/gc_concurrency.stl)

<a id="built-in-api"></a>
## 内置 API

| 操作 | 结果与失败行为 |
| --- | --- |
| `println(value)` | 向标准输出写入数值、布尔值、字符或字符串，并追加换行 |
| `items.length`、`map.length`、`set.length` | 用 `Int` 返回元素或条目数 |
| `items[index]` | 用从零开始的 `Int` 索引取值，越界时触发陷阱 |
| `map[key]` | 取键对应的值，键缺失时触发陷阱 |
| `map.contains(key)`、`set.contains(element)` | 返回 `Bool`，表示是否存在对应键或元素 |
| `Some(value)`、`None` | 构造 `Option<T>` |
| `Ok(value)`、`Err(error)` | 构造 `Result<T, E>` |
| `option.isSome`、`result.isOk` | 返回 `Bool`，表示当前变体 |
| `option.value`、`result.value`、`result.error` | 读取活动载荷，变体不匹配时触发陷阱 |

<a id="implementation-status"></a>
## 实现范围

显式移动捕获和按引用捕获、更广的跨线程值类型、可挂起的工作线程回调、
通用文件和套接字 API、完整标准库及开发工具链仍在开发。

<a id="specifications"></a>
## 语言规范与内部资料

- [语言设计基线和示例](LANGUAGE_SPEC.md)
- [完整语法参考](SYNTAX.md)
- [内存与资源生命周期](MEMORY_MODEL.md)
- [并发模型](CONCURRENCY.md)
- [ABI 与构建契约](ABI.md)
- [标准库设计](STANDARD_LIBRARY.md)
- [设计决策与实现约定](DECISIONS.md)
- [开放问题](OPEN_ISSUES.md)
