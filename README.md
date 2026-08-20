# madoka-bridge 0.1.0

Lightweight C++17 system service and CLI for a Daikin Madoka BLE controller. The daemon uses
BlueZ directly through `libsystemd`'s sd-bus API, keeps the selected controller connected,
polls its state, and exposes discovery, pairing, status, power, target temperature, and
operation mode over the system bus.

## Usage

```text
madokactl scan [--timeout SECONDS]
madokactl pair ADDRESS [--yes]
madokactl unpair
madokactl status [--refresh]
madokactl power on|off
madokactl temperature CELSIUS
madokactl mode fan|dry|auto|cool|heat|ventilation
```

Add the global `--json` option for stable machine-readable output. Pairing and all mutation
commands require root privileges. Scanning and cached status are available to local users.

## Development

All development commands run in Docker, so the host only needs Docker and a
POSIX-compatible shell:

```text
./build.sh native          Build the native binaries
./build.sh test            Check formatting, build, and run the test suite
./build.sh format          Format all C++ source and header files in place
./build.sh lint            Check C++ formatting without changing files
./build.sh package-armv6   Cross-compile, test, and package for ARMv6 armhf
```

Run `./build.sh format` before finishing any code change. Then run
`./build.sh lint` and the tests relevant to the change; for normal C++ changes,
`./build.sh test` performs both the formatting check and the complete native
test suite. Packaging changes should additionally be verified with
`./build.sh package-armv6`.

Formatting is defined by `.clang-format` and is executed inside the project's
Docker tooling image, avoiding host-specific formatter versions. The format
check is part of the native/test build and fails when committed sources are not
formatted.

The native test suite includes protocol/controller unit tests and an end-to-end
BlueZ integration test. The integration test starts an isolated D-Bus daemon and
a fake `org.bluez` service; it covers filtered discovery, pairing-agent scope and
cleanup, GATT connection, out-of-order fragmented notifications, serialized
transactions, request timeout recovery, reconnection, and unpairing without
requiring Bluetooth hardware.

The implementation refers to the Madoka UUID/protocol research in [Daikin-Madoka-BRC1H-BLE-Reverse](https://github.com/blafois/Daikin-Madoka-BRC1H-BLE-Reverse) and the MIT-licensed [PyMadoka](https://github.com/mduran80/pymadoka). No source code from either project is included.

Copyright 2026. Licensed under the MIT License; see `LICENSE`.
