# Stalium

**面向系统软件与通用应用的现代编程语言。**

[简体中文](README.zh-CN.md) · [English](README.md) · [中文手册](docs/LANGUAGE_GUIDE.zh-CN.md)

Stalium 是一门静态强类型的通用编程语言，面向系统软件和通用应用开发。源码使用 `.stl` 扩展名，由 `staliumc` 检查、编译和运行。当前语言基线为 **0.1.0**，编译器和运行时以 C++20 实现，原生后端使用 LLVM。

**平台支持**　macOS ARM64、Linux x86-64 和 Windows x64 支持原生构建与运行。Windows 使用 LLVM Clang 和 MSVC x64 工具链。 [发布验证](PROGRESS.md) · [版本兼容政策](docs/COMPATIBILITY.md)

### 下载 Stalium

按平台下载 **0.1.0 预览版**。每个 ZIP 内含 `staliumc`、配套运行时库和示例程序。 [发布说明与 SHA-256 校验文件](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1)

要体验原生集合、动态分派、闭包、模式匹配、移动 GC 和原生并发，请构建当前源码。

| 平台 | 下载 | 原生编译所需工具 |
| --- | --- | --- |
| macOS ARM64（Apple 芯片） | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-macos-arm64.zip) | macOS 26 或更新版本，以及 Xcode Command Line Tools |
| Linux x86-64 | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-linux-x64.zip) | Clang 和 C++ 链接工具及库。此包在 Ubuntu 24.04 上构建 |
| Windows x64 | [ZIP](https://github.com/stalyx-meow/Stalium/releases/download/v0.1.0-preview.1/stalium-windows-x64.zip) | LLVM Clang、Visual Studio x64 C++ 构建工具和 Windows SDK |

解压后，把 `bin` 和 `lib` 留在同一目录下。在 macOS 或 Linux 上运行 `./bin/staliumc run examples/hello.stl`。在 Windows 上，打开 x64 Native Tools Command Prompt，确认能从 `PATH` 找到 `clang.exe`，再运行 `bin\staliumc.exe run examples\hello.stl`。

### 快速上手

准备 C++20 编译器、CMake 3.25 或更新版本及 Ninja。原生运行还需要主机 Clang。 [构建与离线依赖](cmake/README.md)

在仓库根目录构建。

```sh
cmake --preset release
cmake --build --preset release
```

将示例保存为 `main.stl`。

```stalium
fn sum(values: Int[]) -> Int {
    total: Int = 0
    for (value in values) {
        total += value
    }
    return total
}

fn main() {
    const values = [10, 20, 12]
    println(sum(values))
}
```

在 macOS 或 Linux 上检查并运行程序。程序会输出 `42`。

```sh
build/release/compiler/staliumc check main.stl
build/release/compiler/staliumc run main.stl
```

在 Windows x64 上，安装 Visual Studio 2022 的 C++ 构建工具、Windows SDK 和
LLVM Clang。打开 **x64 Native Tools Command Prompt for VS 2022**，在仓库根目录
构建编译器，再生成并运行示例程序。

```bat
cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON
cmake --build --preset release
build\release\compiler\staliumc.exe build main.stl
main.exe
```

### 已实现

| 领域 | 当前可用功能 |
| --- | --- |
| 类型与控制流 | 基本类型、局部类型推断、`const`、`use` 和 `use distinct`、可空引用、函数重载、默认参数、条件、循环、原生闭包，以及支持嵌套模式和守卫的穷尽匹配 |
| 泛型与对象 | 泛型函数、方法、可原生实例化的泛型类和载荷枚举。类支持继承布局、字段读写，以及通过类和接口引用进行动态分派。类型检查覆盖接口约束、型变和关联类型 |
| 集合与结果 | 原生 `Array<T>`、`Map<K, V>` 和 `Set<T>` 支持后端可表示的类型，数组和 Map 支持索引写入，也支持 `Option<T>`、`Result<T, E>` 和 `?` 错误传播 |
| 模块 | 多文件编译、分组导入、导入别名和 `public` 可见性 |
| 运行时 | 精确分代 GC，年轻代复制搬迁，老年代后台标记和回收。支持惰性任务、结构化任务组、协作取消、工作窃取、隔离的原生线程、普通文件字节读取和定时器 |
| 清理与互操作 | `defer` 支持正常退出、`return`、`break` 和 `continue`。`unsafe` 块支持直接调用已链接的标量 C ABI 函数 |
| 开发工具 | `tokens`、`parse`、`check`、HIR/MIR/LLVM IR 输出、`build`、`run`、`test`，以及原生源码行号元数据 |

### 待实现

| 领域 | 后续工作 |
| --- | --- |
| 运行时与系统能力 | 可挂起的工作线程回调、更多可跨线程传递的类型、共享堆同步、套接字和通用描述符就绪事件 |
| 错误处理与互操作 | 异常解栈、跨活动 `defer` 的 `Result` 错误传播、原始指针和更完整的 C ABI 类型支持 |
| 标准库与工具 | 文件、时间、网络等标准库模块，格式化器、LSP、完整调试器集成、包管理和增量构建 |
| 平台 | 更多目标平台的验证 |

[中文手册](docs/LANGUAGE_GUIDE.zh-CN.md) · [路线图](ROADMAP.md) · [开放问题](docs/OPEN_ISSUES.md)

### 项目资料

- [语言规范](docs/LANGUAGE_SPEC.md) · [语法参考](docs/SYNTAX.md)
- [编译器架构](docs/COMPILER_ARCHITECTURE.md) · [任务清单](TASKS.md)
- [验收标准](docs/ACCEPTANCE_CRITERIA.md) · [持续集成](https://github.com/stalyx-meow/Stalium/actions)

由 Stalyx 设计，按 [MIT 许可证](https://github.com/stalyx-meow/Stalium/blob/main/LICENSE) 发布。
