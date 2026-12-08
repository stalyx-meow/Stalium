# Build and developer tools

The 0.1.0 preview has prebuilt archives for macOS ARM64, Linux x64, and
Windows x64. Use the release tag to build the exact source used for the
archives. [Downloads and checksums](https://github.com/stalyx-meow/Stalium/releases/tag/v0.1.0-preview.1) · [Preview source](https://github.com/stalyx-meow/Stalium/tree/v0.1.0-preview.1)

Use a C++20 compiler, CMake 3.25 or later, and Ninja. The dev preset builds
and tests with the optional LLVM SDK disabled. CMake discovers host Clang
for native build and run. Set
`STALIUM_NATIVE_CLANG` to select another compatible driver.
The external clang backend is the default. To use the in-process LLVM SDK
for object emission, configure against LLVM 21.1:

```sh
cmake -S . -B build/llvm-dev -G Ninja -DSTALIUM_ENABLE_LLVM=ON \
  -DLLVM_DIR=/path/to/llvm/lib/cmake/llvm
cmake --build build/llvm-dev
ctest --test-dir build/llvm-dev --output-on-failure
```

The SDK adapter validates textual IR and emits an object through LLVM C++.
Clang still links native objects with the Stalium runtime. Add the installation
prefixes of LLVM's CMake dependencies to `CMAKE_PREFIX_PATH` if needed.
The macOS ARM64 validation used the [Homebrew LLVM 21 bottle](https://formulae.brew.sh/formula/llvm%4021).
[LLVM 21.1.8 release assets](https://github.com/llvm/llvm-project/releases/tag/llvmorg-21.1.8)
provide upstream distributions.

## Windows x64

Install the Visual Studio 2022 C++ build tools, Windows SDK, and LLVM Clang.
Open **x64 Native Tools Command Prompt for VS 2022** so the MSVC linker can
find the x64 runtime and Windows SDK libraries. Use that environment for
configuration and for `staliumc.exe build`, `run`, and `test`.

```bat
cmake --preset release -DSTALIUM_REQUIRE_NATIVE=ON
cmake --build --preset release
ctest --preset release --output-on-failure
build\release\compiler\staliumc.exe build main.stl -o "my program.exe"
"my program.exe"
```

The driver emits x64 COFF through Clang and links a PE executable against
the matching Stalium runtime library. The linked program can be run directly.
Release builds use the MSVC and Universal C Runtime supplied through the
x64 Visual C++ Redistributable and Windows. The in-process LLVM SDK
configuration currently requires a POSIX host.

With tests enabled, CMake looks for a GoogleTest 1.17-compatible CMake package.
If one is unavailable, it downloads GoogleTest 1.17.0 and verifies the archive's
SHA-256. GoogleTest uses the BSD 3-Clause license. For offline testing, point
`-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/path/to/googletest-1.17.0` at an unpacked
source distribution or use `CMAKE_PREFIX_PATH` to supply an installed package.
A compiler-only build can use `-DSTALIUM_BUILD_TESTS=OFF`.

Run `cmake --build --preset dev --target format-check` and
`cmake --build --preset dev --target lint`. If CMake cannot discover the
tools, set `STALIUM_CLANG_FORMAT` and `STALIUM_CLANG_TIDY` to their paths.
`STALIUM_ENABLE_CLANG_TIDY=ON` also runs clang-tidy during first-party
production builds.

Clang-tidy 21.1.6 with the macOS 26.5 SDK emits a `__has_feature` diagnostic
when `modernize-use-trailing-return-type` is enabled. `.clang-tidy` disables
this style check so the lint target can use the same SDK as the build.

## Release checks

Run `cmake --preset release`, `cmake --build --preset release`, and
`ctest --preset release`. The Release preset uses the pinned GoogleTest
archive even when another GoogleTest installation is present. The offline
source override is intended for the unpacked copy of that same release.

On a native host, use a fresh scratch path outside the source tree to compare
two independent Release builds.

```sh
work=$(mktemp -d)
cmake -DWORK="$work" -P cmake/VerifyReproducibleRelease.cmake
```

The verifier copies the build inputs into two source trees, configures empty
build directories, executes both test suites and installs each toolchain.
It compares the SHA-256 of the installed compiler and runtime archive, plus
the sample LLVM IR and native executable. Use the same compiler, linker, SDK,
dependency contents and environment for both builds.

Use `cmake --install build/release --prefix /path/to/stalium` to install the
compiler under `bin` and its matching runtime archive under `lib`. Keep both
directories together when moving the installation on the same host. The
native driver still invokes the host Clang selected at configure time.

To reproduce a portable CI package, configure the Release preset with
`-DSTALIUM_REQUIRE_NATIVE=ON -DSTALIUM_PORTABLE_TOOLCHAIN=ON`. After building,
run the packaging script with the platform name from the CI matrix
(`macos-arm64`, `linux-x64`, or `windows-x64`).

```sh
cmake -DBUILD_DIR=build/release -DPACKAGE_DIR=build/dist -DPLATFORM=linux-x64 -P cmake/PackageRelease.cmake
```

The packaged compiler finds its matching runtime relative to its executable
and resolves external build tools through the receiving system's `PATH`.
The packaging script extracts the ZIP, compiles and runs the bundled example,
and writes an SHA-256 checksum.

The preview release CI workflow runs native build, execution and conformance on
macOS ARM64, Linux x64, and Windows x64. The Windows job also runs the
generated `.exe` directly. The macOS job compares clean builds and verifies
formatting, and the Linux job runs clang-tidy.
