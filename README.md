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
./build.sh package-matter
```

The reproducible package is written to:

```text
dist/madoka-bridge_0.1.0_armhf.deb
```

### DietPi installation example

Set `DIETPI_IP` to the DietPi device's IP address. This example uses DietPi's
root SSH account:

```sh
DIETPI_IP=dietpi-ip-address

ssh "root@${DIETPI_IP}" \
  'dd of=/tmp/madoka-bridge_0.1.0_armhf.deb' \
  < dist/madoka-bridge_0.1.0_armhf.deb

ssh "root@${DIETPI_IP}" \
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

Pair the selected address reported by the scan and confirm the displayed code
on the Madoka:

```sh
sudo madokactl pair MADOKA_BLUETOOTH_ADDRESS
```

Confirm that the bridge is receiving state:

```sh
madokactl status --refresh
```

The command-line utility is an administrative interface for initial setup and
diagnostics; normal operation happens through Matter.

## Commission with Google Home

This section describes development commissioning with the Google Home app. The
bridge currently uses test vendor ID `0xFFF1` and product ID `0x8001`; test IDs
are not suitable for a released consumer product.

### Prerequisites

- A Google Account for the
  [Google Home Developer Console](https://console.home.google.com/).
- The Google Home app signed in with the same account.
- A Matter-capable Google Home hub in the same Home structure and on the same
  LAN as the DietPi device.
- The bridge installed and both services running.

### Create the Google Home integration

1. Open the
   [Google Home Developer Console](https://console.home.google.com/) and create
   a project.
2. Select **Add integration**, choose **Matter**, and continue to **Setup**.
3. Enter a product name such as `Madoka Matter Bridge`.
4. Select **Thermostat** as the device type.
5. Select **Test VID** and choose `0xFFF1`.
6. Enter Product ID `0x8001`.
7. Save the integration. If the VID or PID is changed later, restart the Google
   Home hub so it receives the updated project configuration.

Google requires the commissioning account to be a member of the Developer
Console project when a development device uses a test VID/PID. See Google's
[project setup](https://developers.home.google.com/matter/project/create),
[Matter integration](https://developers.home.google.com/matter/integration/create),
and [pairing restrictions](https://developers.home.google.com/matter/integration/pair)
documentation for the current requirements.

### Obtain the commissioning code

Installation generates a unique Matter passcode and discriminator and stores
them in `/etc/madoka-bridge/madoka-matter.conf`. The Matter SDK derives the QR
payload and manual pairing code and prints them when the service starts:

```sh
sudo journalctl -u madoka-matter -b \
  | grep -E 'SetupQRCode|qrcode.html|Manual pairing code'
```

Open the logged `qrcode.html` URL on another screen to display the QR code, or
use the logged manual pairing code.

### Add the bridge in Google Home

1. Open the Google Home app and select **Add**.
2. Select **Set up device**, then **New device**.
3. Choose the Home containing the Matter-capable hub.
4. Select **Matter-enabled device** if the bridge is not found automatically.
5. Scan the generated QR code. Alternatively, select **Use setup code** and
   enter the manual pairing code from the journal.
6. Complete the room and device-name prompts.

Google's current app flow is documented in
[Pair a Matter device](https://developers.home.google.com/matter/integration/pair).
After commissioning, Google Home changes are applied to the physical Madoka and
verified by reading the controller back. Changes made on the controller are
reported to Google Home automatically.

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
./build.sh package-matter  Build and verify the complete ARMv6 Debian package
```

The Matter SDK is pinned to release `v1.5.1.0`, commit
`abcc720b48c5e59c0edcfe65c516f76ca9448aa3`. Cross-builds use an extracted
Raspbian Trixie sysroot and fail unless the resulting executables identify as
ARMv6 VFP hard-float and run on a QEMU ARM1176 CPU.

Before completing a code change, run `./build.sh format`, `./build.sh lint`, and
`./build.sh test`. Run `./build.sh package-matter` when Matter, cross-compilation,
or packaging sources change.

The test suite covers protocol framing and decoding, temperature conversion,
controller operations, filtered BlueZ discovery, pairing-agent isolation, GATT
transactions, timeout recovery, reconnection, and Matter state mapping.

Protocol behavior is based on the published
[Daikin Madoka reverse-engineering documentation](https://github.com/blafois/Daikin-Madoka-BRC1H-BLE-Reverse)
and the MIT-licensed [PyMadoka implementation](https://github.com/mduran80/pymadoka).

Copyright 2026. Licensed under the MIT License; see `LICENSE`.
