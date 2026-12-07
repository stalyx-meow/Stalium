# Release Gates Implementation Plan

**Goal** Complete the release checks for the current supported language baseline.

**Architecture** CTest runs source-level fixtures and version checks. The release workflow uses the same presets as local developers. A CMake script builds twice from separate source and build trees and compares the native sample artifacts.

**Tech stack** C++20, CMake, Ninja, GoogleTest, LLVM, GitHub Actions.

**Specification** `docs/ACCEPTANCE_CRITERIA.md`, `TASKS.md` and `ROADMAP.md`.

1. ST-090 adds a CTest conformance suite with explicit profiles for front-end checks and native runs. Validate accepted programs, source diagnostics and an integrated native program, alongside the existing unit and regression suites.
2. ST-091 configures macOS ARM64, Linux x64 and Windows x64 jobs. Require native tests on POSIX and check the Windows front end explicitly. Validate the workflow and record actual hosted results once a repository is available.
3. ST-092 pins the release test dependency, adds a release test preset, and checks a native executable and its output from two isolated builds using the same tools and inputs.
4. ST-093 documents the source and package version contract and exposes the versions through `staliumc --version`. Validate the CLI version against CMake's configured release version.
