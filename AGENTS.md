# Repository instructions

This project uses a Docker-based toolchain. Do not require compilers,
formatters, cross-compilers, or build dependencies to be installed directly on
the host.

## Commands

- `./build.sh native` builds the native C++ binaries.
- `./build.sh test` checks formatting, builds the project, and runs all native
  tests.
- `./build.sh format` formats every C++ source and header in place.
- `./build.sh lint` checks formatting without modifying files.
- `./build.sh package-matter` builds and verifies the complete reproducible
  ARMv6 armhf Matter bridge Debian package in `dist/`.

## Required end-of-task checks

Before ending any task that changes code:

1. Always run `./build.sh format`.
2. Run `./build.sh lint` to ensure no formatting drift remains.
3. Run `./build.sh test` for C++ or build-system changes.
4. Run `./build.sh package-matter` when Matter endpoint, packaging,
   cross-compilation, dependency, or toolchain files change.

Do not manually reformat C++ contrary to `.clang-format`, and do not bypass the
format check in the build or test pipeline.
