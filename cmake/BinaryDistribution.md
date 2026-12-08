# Stalium binary preview

Keep `bin` and `lib` together after extracting the archive. The distribution
includes `staliumc`, its matching runtime library, and `examples/hello.stl`.

On macOS, install the Xcode Command Line Tools. On Linux, install Clang and
the host C++ linker and libraries. The Linux package is built on Ubuntu 24.04.
From the extracted `Stalium` directory on either platform, run:

```sh
./bin/staliumc --version
./bin/staliumc run examples/hello.stl
```

On Windows x64, install LLVM Clang and the Visual Studio C++ build tools with
a Windows SDK. Open an x64 Native Tools Command Prompt with `clang.exe` on
`PATH`, then run the following from the extracted `Stalium` directory:

```bat
bin\staliumc.exe --version
bin\staliumc.exe build examples\hello.stl -o hello.exe
hello.exe
```

[Language manual](https://github.com/stalyx-meow/Stalium/blob/windows-x64-native/docs/LANGUAGE_GUIDE.md) · [中文手册](https://github.com/stalyx-meow/Stalium/blob/windows-x64-native/docs/LANGUAGE_GUIDE.zh-CN.md)
