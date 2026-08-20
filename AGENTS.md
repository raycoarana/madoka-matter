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
- `./build.sh package-armv6` builds and verifies the reproducible ARMv6 armhf
  Debian package in `dist/`.
- `./build.sh matter` builds the integrated Matter thermostat for ARMv6 and
  runs its ELF and QEMU checks.

## Required end-of-task checks

Before ending any task that changes code:

1. Always run `./build.sh format`.
2. Run `./build.sh lint` to ensure no formatting drift remains.
3. Run `./build.sh test` for C++ or build-system changes.
4. Run `./build.sh package-armv6` as well when packaging, cross-compilation,
   dependency, or toolchain files change.
5. Run `./build.sh matter` when Matter SDK, Matter cross-compilation, or
   Matter endpoint files change.

Do not manually reformat C++ contrary to `.clang-format`, and do not bypass the
format check in the build or test pipeline.
