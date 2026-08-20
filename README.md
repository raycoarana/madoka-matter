# Madoka Matter Bridge

Madoka Matter Bridge exposes a Daikin Madoka BRC1H controller as a Matter
thermostat. It runs continuously on Linux, communicates with the controller over
Bluetooth LE through BlueZ, and makes its live state and controls available to
Matter ecosystems such as Google Home.

Version 0.1.0 supports:

- Controller discovery and secure pairing.
- Power, operating mode, and target-temperature control.
- Indoor temperature and current HVAC state reporting.
- Persistent Matter commissioning across restarts and upgrades.
- Automatic Bluetooth reconnection and state refresh.

The supported target is Raspberry Pi Model B Rev 1 running Raspbian 13/Trixie
with ARMv6 hard-float/VFP.

## Build and install

Only Docker and a POSIX-compatible shell are required on the development host:

```sh
./build.sh package-armv6
```

The reproducible package is written to:

```text
dist/madoka-bridge_0.1.0_armhf.deb
```

Copy it to the Raspberry Pi and install it:

```sh
scp -O dist/madoka-bridge_0.1.0_armhf.deb root@192.168.1.30:/tmp/
ssh root@192.168.1.30 \
  'apt install --reinstall /tmp/madoka-bridge_0.1.0_armhf.deb'
```

Installation creates the required unprivileged service accounts and state
directories, then enables and starts the bridge. With no Madoka controller
configured, it remains idle.

## Configure the controller

Find nearby compatible controllers:

```sh
madokactl scan --timeout 30
```

Pair the selected address and confirm the displayed code on the Madoka:

```sh
sudo madokactl pair B8:E3:EE:31:85:55
```

Confirm that the bridge is receiving state:

```sh
madokactl status --refresh
```

The command-line utility is an administrative interface for initial setup and
diagnostics; normal operation happens through Matter.

## Commission with Matter

The service uses test vendor ID `0xFFF1`, product ID `0x8001`, discriminator
`3840`, and passcode `20202021`. Create a matching test integration in the
controller ecosystem, then add the advertised Matter thermostat using the setup
payload printed in the service journal:

```sh
journalctl -u madoka-matter -b | grep -E 'SetupQRCode|Manual pairing code'
```

After commissioning, changes made in Matter are applied to the physical Madoka
and verified by reading the controller back. Changes made on the controller are
reported to Matter automatically.

## Configuration and state

The network interface and commissioning defaults are configured in:

```text
/etc/madoka-bridge/madoka-matter.conf
```

Set `MATTER_INTERFACE` to the interface that owns the Raspberry Pi's LAN address
if it is not `eth0`, then restart the bridge:

```sh
sudo systemctl restart madoka-matter
```

Persistent state is stored under:

```text
/var/lib/madoka-bridge/       Selected Bluetooth controller
/var/lib/madoka-matter/       Matter fabric and commissioning state
```

Package upgrades and service restarts preserve both directories. Deleting the
Matter KVS requires commissioning the device again.

## Operation and diagnostics

Check the complete bridge:

```sh
systemctl status madoka-bridge madoka-matter
journalctl -u madoka-bridge -u madoka-matter -b
```

The package uses two isolated internal processes: one owns Bluetooth and Madoka
state, while the other owns the Matter fabric and endpoint. This prevents a
BlueZ or controller reconnect from restarting the commissioned Matter node.

## Development

All toolchains run in Docker:

```text
./build.sh native          Build and test host binaries
./build.sh test            Check formatting and run all native tests
./build.sh format          Format all C++ source and header files
./build.sh lint            Check formatting without modifying files
./build.sh matter          Cross-build and QEMU-test the Matter endpoint
./build.sh package-armv6   Build and verify the ARMv6 Debian package
```

The Matter SDK is pinned to release `v1.5.1.0`, commit
`abcc720b48c5e59c0edcfe65c516f76ca9448aa3`. Cross-builds use an extracted
Raspbian Trixie sysroot and fail unless the resulting executables identify as
ARMv6 VFP hard-float and run on a QEMU ARM1176 CPU.

Before completing a code change, run `./build.sh format`, `./build.sh lint`, and
`./build.sh test`. Run the Matter and package builds when their corresponding
sources or packaging change.

The test suite covers protocol framing and decoding, temperature conversion,
controller operations, filtered BlueZ discovery, pairing-agent isolation, GATT
transactions, timeout recovery, reconnection, and Matter state mapping.

Protocol behavior is based on the published
[Daikin Madoka reverse-engineering documentation](https://github.com/blafois/Daikin-Madoka-BRC1H-BLE-Reverse)
and the MIT-licensed [PyMadoka implementation](https://github.com/mduran80/pymadoka).

Copyright 2026. Licensed under the MIT License; see `LICENSE`.
