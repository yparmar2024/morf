# Development

Morf uses C++17 and CMake. Downloaded dependencies are configured automatically.

Always pass a bounded job count (such as `--parallel 8`, matching your core count, or `CMAKE_BUILD_PARALLEL_LEVEL=8`). With `Unix Makefiles`, bare `--parallel` passes an unbounded `-j` to `make` and stalls cold builds.

For a fast local edit-compile loop without Catch2, use a separate `Debug` build with tests disabled:

```sh
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build-debug --parallel 8
```

If you keep `BUILD_TESTING=ON` in a build directory, use `--target morf` when iterating on the app to skip building or relinking the test binaries:

```sh
cmake --build build --parallel 8 --target morf
```

`CMAKE_POLICY_VERSION_MINIMUM` allows the existing Raylib dependency to configure
with CMake 4; older CMake versions may report it as unused.

## Formatting

Install clang-format (CI currently uses Homebrew's version, 23). The checked-in
`.clang-format` defines four-space indentation, indented namespaces, attached
braces, and a 120-column limit. Quoted includes precede system includes; both
groups are alphabetically ordered, including the matching source header.

```sh
cmake -S . -B build -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build --target format
cmake --build build --target format-check
```

Use the same formatter version as CI, which prints its version in the job log.
Reconfigure CMake after installing tools so their targets become available.
Formatting includes Morf's C++ files in `cli/`, `core/`, `gui/`, and `support/`.

## Static analysis

Cppcheck 2.7 or newer checks Morf's sources for errors, warnings, and portability issues.
Use a Makefile or Ninja generator with `CMAKE_EXPORT_COMPILE_COMMANDS` enabled
to get the `cppcheck` target. The target fails on reported findings and filters
the compilation database to Morf's source files. An older Cppcheck installation
produces a configure warning and leaves the target unavailable.

```sh
cmake --build build --target cppcheck
```

On macOS, install the tools with `brew install clang-format cppcheck`. An ordinary
build does not require either tool.

## Tests

Core tests use Catch2, fetched at a pinned commit when `BUILD_TESTING` is enabled
(the default). Configure with `-DBUILD_TESTING=OFF` to build without the test dependency.
Keep a separate `Release` build directory for running the full test suite (which matches
CI and enables `--timings`/`--benchmark`), since compiling Catch2 adds ~106 translation
units on cold builds:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build --parallel 8
cd build
ctest --output-on-failure --parallel 2
```

Experimental opt-in CMake flags (not enabled by default): scoping `set(CMAKE_UNITY_BUILD ON)`
to Catch2 via `-DCMAKE_PROJECT_Catch2_INCLUDE=<file>` (global `-DCMAKE_UNITY_BUILD=ON` fails
on `glfw` Objective-C sources and `morfCore`) and disabling Raylib's unused audio backend via
`-DCUSTOMIZE_BUILD=ON -DUSE_AUDIO=OFF -DSUPPORT_MODULE_RAUDIO=OFF` reduce cold test builds
further while still passing `ctest`.

The CLI tests require Git 2.32 or newer for `GIT_CONFIG_GLOBAL` isolation and run
the built executable from separate temporary Git repositories with isolated Git
configuration. They exercise headless commands, Git driver
registration, and deterministic LFS smudge responses. GUI clicks and rendering
are outside this initial suite. Fixtures in `tests/fixtures/` are small models
authored for this project; the material fixture supports later OBJ keyword work.

## Continuous integration

GitHub Actions builds on Ubuntu and macOS and runs formatting and Cppcheck on
macOS for pull requests and pushes to `main`, `refactor/**`, and `chore/**`.
The build jobs also run the core and CLI tests through CTest.

Performance/style suggestions are deferred; this first pass gates correctness
and portability without requiring algorithm or optimization changes.

## Phase timing

Use `morf diff --timings <base> <target>` for an interactive startup report or
`morf diff --benchmark <base> <target>` for processing without a viewer.
The same flags work with `merge`; benchmark mode never saves merged output.
Reports are available in Release builds and are disabled by default.
