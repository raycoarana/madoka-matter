# Madoka Matter Bridge --- Technical Handoff

## 1. Project Goal

Build a lightweight, self-contained bridge that allows a Daikin Madoka
Bluetooth-controlled HVAC system to be controlled remotely through
Google Home.

The existing Daikin Madoka controller/app communicates locally over
Bluetooth Low Energy (BLE). The goal is to place a very small always-on
Raspberry Pi next to the Madoka controller and make the HVAC system
appear to Google Home as a native Matter climate/thermostat device.

The target Raspberry Pi is an early Raspberry Pi 1 with only 256 MB RAM.
It is already running AdGuard and must remain lightweight.

Home Assistant, Node.js, Python runtimes, Docker, development
toolchains, and similar heavyweight components must NOT be installed on
the Raspberry Pi.

The implementation is to be written entirely in C++.

------------------------------------------------------------------------

## 2. Final Architecture Decision

The agreed architecture is:

``` text
                    Internet
                       |
                 Google Home
                       |
                  Matter / IP
                       |
              +-----------------+
              | Raspberry Pi 1  |
              | ARMv6 / 256 MB  |
              |                 |
              | madoka-bridge   |
              |     C++         |
              |                 |
              | +-------------+ |
              | | Matter SDK  | |
              | | Thermostat  | |
              | +------+------+ |
              |        |        |
              | +------+------+ |
              | | HVAC state  | |
              | +------+------+ |
              |        |        |
              | +------+------+ |
              | | Madoka BLE  | |
              | +------+------+ |
              |        |        |
              | BlueZ / D-Bus   |
              +--------+--------+
                       |
                  USB Bluetooth
                       |
                      BLE
                       |
                Daikin Madoka
```

The Raspberry Pi acts as a protocol bridge:

-   Northbound: Matter over the local IP network.
-   Southbound: Bluetooth Low Energy to the Daikin Madoka controller.

Google Home should see the bridge as a normal Matter thermostat/climate
device.

------------------------------------------------------------------------

## 3. Technology Decisions

### Language

Use C++ for the entire application.

Do NOT introduce Go, Python, Node.js, Java, or other application
runtimes.

The reason for choosing C++ is:

-   lowest practical runtime overhead on a 256 MB system;
-   direct compatibility with the official Matter SDK;
-   no need for Go/CGo or IPC shims;
-   easier optimization of memory footprint;
-   one native application can contain the complete bridge.

### Matter

Use the official Matter SDK:

`project-chip/connectedhomeip`

Do not use experimental third-party Matter implementations.

The application should implement a Matter device/server endpoint
representing the HVAC system, preferably using the standard Matter
Thermostat device type and relevant clusters.

### Bluetooth

Use the Linux BlueZ stack already available on the Raspberry Pi.

Prefer communication with BlueZ through its D-Bus API rather than
implementing low-level Bluetooth/HCI handling unless there is a
compelling technical reason not to.

The USB Bluetooth 5.0 adapter connected to the Raspberry Pi will
communicate with the Madoka controller over BLE.

### Madoka protocol

Do NOT start by reverse-engineering the protocol from scratch.

Existing work already documents and implements the Daikin Madoka BRC1H
BLE protocol. Relevant prior art includes projects such as:

-   `blafois/Daikin-Madoka-BRC1H-BLE-Reverse`
-   `mduran80/pymadoka`
-   existing Home Assistant / ESPHome Madoka integrations

Use these implementations as protocol references, but implement the
production bridge itself in C++.

The exact Madoka model must ultimately be confirmed. Existing reverse
engineering primarily targets the BRC1H family.

------------------------------------------------------------------------

## 4. Raspberry Pi Constraints

The target is an early Raspberry Pi with:

-   ARM1176JZF-S CPU
-   ARMv6 architecture
-   256 MB RAM
-   Linux
-   existing AdGuard installation
-   USB Bluetooth 5.0 adapter

The Pi is a production/runtime target only.

### Strict deployment rule

NO development toolchain is to be installed on the Raspberry Pi.

Do not install:

-   GCC/G++
-   CMake
-   Ninja
-   Git
-   Docker
-   Matter SDK source/build environment
-   Python development tooling
-   Node.js
-   Go
-   package-building tools

The Raspberry Pi should receive only the finished installable artifact.

Desired installation workflow:

``` bash
scp madoka-bridge_<version>_armhf.deb pi:/tmp/

ssh pi

sudo apt install /tmp/madoka-bridge_<version>_armhf.deb
```

The Debian package should install and configure the runtime service.

------------------------------------------------------------------------

## 5. Build Environment

All compilation must happen outside the Raspberry Pi.

Use Docker as the reproducible build environment.

The Docker build environment should contain:

-   C/C++ cross compiler
-   ARMv6-compatible sysroot
-   Matter `connectedhomeip` source/dependencies
-   GN/Ninja and other Matter build requirements
-   Debian packaging tools
-   test/build tooling

Conceptual pipeline:

``` text
Source repository
       |
       v
Docker build environment
       |
       +-- Matter SDK
       +-- ARM cross compiler
       +-- ARMv6 sysroot
       +-- project sources
       |
       v
Cross compilation
       |
       v
ARMv6 executable
       |
       v
Debian packaging
       |
       v
madoka-bridge_X.Y.Z_armhf.deb
```

The host development machine may be x86-64 or ARM64 (for example macOS).
Docker should hide as much host-specific tooling as possible.

------------------------------------------------------------------------

## 6. Critical Technical Risk: Matter on ARMv6

This is the FIRST issue that must be solved.

The official `connectedhomeip` SDK supports Linux and has ARM/armhf
build infrastructure, but current official Raspberry Pi examples
primarily target modern 64-bit Raspberry Pi systems.

ARMv6 / Raspberry Pi 1 is not an officially validated Matter Linux
target.

Therefore, do NOT begin by implementing the full Madoka bridge.

First create an ARMv6 Matter feasibility spike.

### Spike objective

Cross-compile the smallest practical official Matter Linux device
example for ARMv6 and run it on the Raspberry Pi 1.

The resulting executable must be compatible with the Pi CPU.

Expected compiler characteristics include something equivalent to:

``` text
-march=armv6
-mcpu=arm1176jzf-s
-mfpu=vfp
```

Exact ABI/FPU flags must be matched to the Raspberry Pi OS/userspace
installed on the target.

Do NOT accidentally generate ARMv7 instructions.

### Spike acceptance criteria

The spike is successful only if all of the following work on the actual
Raspberry Pi:

1.  The ARMv6 binary starts successfully.
2.  No illegal-instruction errors occur.
3.  The Matter service initializes.
4.  The device advertises itself through mDNS/DNS-SD.
5.  The device can be commissioned into a Matter fabric.
6.  Google Home can discover/commission it, assuming the available
    Google Home hardware supports the required Matter controller
    functionality.
7.  A basic Matter command can be executed successfully.
8.  Idle RAM consumption is measured.
9.  RAM consumption remains acceptable alongside the existing AdGuard
    installation.
10. The process remains stable for an extended test period.

Do not assume that successful compilation alone validates ARMv6 support.

------------------------------------------------------------------------


## 6A. BLE Validation Findings on the Real Target

The Bluetooth path has now been validated on the actual Raspberry Pi / DietPi target.

### USB adapter

The USB Bluetooth adapter is detected as:

```text
0bda:8771 Realtek Semiconductor Corp. Bluetooth Radio
```

The kernel identifies it as an RTL8761BU-compatible adapter. The following firmware is loaded successfully:

```text
rtl_bt/rtl8761bu_fw.bin
rtl_bt/rtl8761bu_config.bin
```

The adapter is exposed by Linux as `hci0`.

### BlueZ

DietPi initially had no BlueZ userspace installed. Installing the Debian `bluez` package provided `bluetoothd` and `bluetoothctl`.

BlueZ recognizes the adapter correctly, including:

```text
Powered: yes
Roles: central
Roles: peripheral
```

The required BLE Central role is therefore confirmed working.

### Madoka discovery and pairing

The real Madoka unit is discoverable over BLE.

Before pairing it advertised:

```text
Name: AHWL
UUID: 2141e110-213a-11e6-b67b-9e71128cae77
Manufacturer ID: 0x0093
Manufacturer data: e0 00
```

After pairing it identifies as:

```text
UE878 RF MODULE
```

Pairing, bonding, and connection through BlueZ all succeed:

```text
Paired: yes
Bonded: yes
Connected: yes
```

The unit exposes:

```text
2141e100-213a-11e6-b67b-9e71128cae77
2141e110-213a-11e6-b67b-9e71128cae77
```

The AC Unit Management service exposes the expected GATT characteristics:

```text
2141e111-213a-11e6-b67b-9e71128cae77
    Flags: notify

2141e112-213a-11e6-b67b-9e71128cae77
    Flags: write-without-response
```

Observed ATT MTU:

```text
23 bytes
```

Therefore the practical ATT application payload is 20 bytes per packet.

### Consequence

The southbound transport path is now validated on the real target:

```text
C++ application
      |
      v
BlueZ D-Bus API
      |
      v
hci0 / RTL8761BU
      |
      v
BLE GATT
      |
      +-- e112 -> write-without-response
      |
      +-- e111 <- notify
      |
      v
Daikin Madoka
```

The remaining BLE work is protocol implementation and reliability, not hardware feasibility.

---

## 7. Google Home / Matter Controller Validation

The existing Google smart display is a first-generation Google Nest Hub.

Its exact current Matter capabilities must be verified before relying on
it as the Matter controller/border device.

Do not assume that first-generation Nest Hub hardware provides the same
Matter capabilities as later Nest Hub generations.

This validation can happen in parallel with the ARMv6 spike.

If the first-generation Nest Hub cannot commission/control the Matter
device, determine whether another existing Google Home device or a
low-cost Matter-capable Google device can provide the required
controller functionality.

This should not change the Raspberry Pi bridge architecture.

------------------------------------------------------------------------

## 8. Matter Transport

Matter communication between Google Home and the Raspberry Pi should use
IP networking.

The Madoka BLE adapter is independent from Matter transport.

Conceptually:

``` text
Google Home
     |
 Matter/IP
     |
Raspberry Pi
     |
 BlueZ
     |
 USB Bluetooth
     |
 BLE
     |
Madoka
```

Avoid using BLE for Matter commissioning if on-network commissioning is
viable.

Keeping Matter networking and Madoka BLE separate reduces Bluetooth
complexity and avoids unnecessary contention over the Bluetooth adapter.

------------------------------------------------------------------------

## 9. Application Architecture

After ARMv6 Matter feasibility has been proven, implement a single
native daemon.

Suggested internal structure:

``` text
src/
  main.cpp

  matter/
    MatterServer.*
    ThermostatEndpoint.*
    MatterStateAdapter.*

  climate/
    ClimateState.*
    ClimateController.*

  madoka/
    MadokaClient.*
    MadokaProtocol.*
    MadokaCodec.*
    MadokaState.*

  bluetooth/
    BluezClient.*
    GattClient.*

  config/
    Configuration.*

  platform/
    Logging.*
    Shutdown.*
```

The exact structure may change, but keep protocol concerns separated.

### Climate state

Create an internal representation independent of both Matter and Madoka.

For example:

``` text
ClimateState
    power
    currentTemperature
    targetTemperature
    hvacMode
    fanMode
    connectionState
```

The Matter endpoint and Madoka driver should both map to/from this
state.

Do not tightly couple Matter cluster callbacks directly to BLE packet
encoding.

Desired flow:

``` text
Matter command
      |
      v
ClimateController
      |
      v
MadokaClient
      |
      v
BLE write
```

And in the other direction:

``` text
Madoka BLE notification
      |
      v
MadokaClient
      |
      v
ClimateState
      |
      v
Matter attribute update
      |
      v
Google Home
```

------------------------------------------------------------------------

## 10. Initial Matter Functionality

Start with the minimum useful functionality.

Priority order:

1.  HVAC on/off
2.  target temperature
3.  current temperature
4.  cooling/heating mode
5.  current operating state
6.  fan mode/speed, if cleanly representable through Matter
7.  additional Madoka-specific functionality later

Do not attempt to expose every Madoka feature in the first version.

The primary real-world use case is remote control when nobody is
physically at home, particularly:

-   checking whether the HVAC is running;
-   turning it off remotely;
-   turning it on remotely;
-   changing the temperature.

------------------------------------------------------------------------

## 11. BLE / Madoka Development Strategy

Implement Madoka support incrementally.

Before integrating Matter, create a diagnostic CLI or test mode capable
of:

``` text
scan
pair/connect
read status
power on
power off
read target temperature
set target temperature
read operating mode
set operating mode
```

This is not intended to become a separate production application. It is
a development/testing interface to validate the C++ Madoka
implementation.

Use known reverse-engineered Madoka projects to determine:

-   BLE service UUIDs
-   characteristic UUIDs
-   authentication/pairing requirements
-   message framing
-   reads/writes
-   notifications
-   encoding of modes
-   encoding of temperature
-   state synchronization
-   reconnect behavior

Capture any protocol assumptions in project documentation and tests.

------------------------------------------------------------------------

## 12. Bluetooth Resilience

The bridge must be designed for unattended operation.

It should handle:

-   Madoka temporarily unavailable
-   Bluetooth adapter reset
-   BLE connection loss
-   Madoka reboot/power cycle
-   BlueZ restart
-   temporary D-Bus failure

The daemon must reconnect automatically.

Avoid aggressive reconnect loops.

Use bounded/exponential backoff.

Matter should expose sensible state when Madoka is unreachable rather
than crashing or hanging.

------------------------------------------------------------------------

## 13. Resource Constraints

Memory usage matters because the target has only 256 MB RAM and already
runs AdGuard.

After the initial Matter spike, establish a memory budget.

Measure at least:

``` text
RSS
PSS if available
virtual memory
thread count
file descriptor count
CPU while idle
CPU during Matter command
CPU during BLE reconnect
```

Avoid unnecessary:

-   dynamic allocations
-   large caches
-   heavyweight logging frameworks
-   embedded HTTP servers
-   databases
-   JSON frameworks if not required
-   background threads

Prefer simple native data structures and bounded memory use.

Do not prematurely micro-optimize protocol code, but treat unexpectedly
large Matter SDK memory consumption as a release blocker.

------------------------------------------------------------------------

## 14. Persistence

The bridge will need persistent Matter fabric/commissioning information.

Use the storage mechanisms recommended by the Matter SDK where possible.

Madoka pairing/bonding state may be maintained by BlueZ.

Application-specific persistent state should be minimal.

Do not introduce a database.

A small directory such as:

``` text
/var/lib/madoka-bridge/
```

is preferred.

Configuration should live under:

``` text
/etc/madoka-bridge/
```

------------------------------------------------------------------------

## 15. systemd Service

The Debian package should install a systemd unit.

Target behavior:

``` bash
systemctl enable madoka-bridge
systemctl start madoka-bridge
systemctl status madoka-bridge
journalctl -u madoka-bridge
```

The service should:

-   start after networking, D-Bus and Bluetooth are available;
-   restart automatically after unexpected failure;
-   shut down cleanly on SIGTERM;
-   avoid running as root if BlueZ/D-Bus permissions can be configured
    safely for a dedicated user.

Prefer a dedicated system account such as:

``` text
madoka-bridge
```

Apply reasonable systemd hardening once functionality is stable.

------------------------------------------------------------------------

## 16. Debian Package

Final deliverable:

``` text
madoka-bridge_<version>_armhf.deb
```

Expected contents:

``` text
/usr/bin/madoka-bridge

/etc/madoka-bridge/
    madoka-bridge.conf

/lib/systemd/system/
    madoka-bridge.service

/var/lib/madoka-bridge/
```

Declare only actual runtime dependencies.

Ideally the application itself should not require development libraries
on the target.

The package should perform only the minimum required
installation/configuration work.

------------------------------------------------------------------------

## 17. Repository / Build UX

A future AI coding agent should be able to clone the repository and run
something close to:

``` bash
./build.sh armv6
```

or:

``` bash
make package-armv6
```

and obtain:

``` text
dist/madoka-bridge_<version>_armhf.deb
```

without manually installing the ARM toolchain on the host.

Docker should make the build reproducible.

Useful targets would eventually include:

``` text
make build-native
make test
make build-armv6
make package-armv6
make clean
```

Do not over-engineer the build interface during the feasibility spike.

------------------------------------------------------------------------

## 18. Testing Strategy

### Host-side unit tests

Test protocol logic without Bluetooth hardware.

Examples:

-   Madoka packet decoding
-   Madoka packet encoding
-   temperature conversions
-   mode mapping
-   Matter-to-climate mapping
-   climate-to-Madoka mapping

Keep packet fixtures from known protocol exchanges where legally and
technically appropriate.

### Integration tests

On Linux with BlueZ:

-   BLE discovery
-   connection
-   GATT operations
-   reconnect behavior

### Hardware tests

Actual Raspberry Pi 1 + USB Bluetooth adapter + Madoka controller.

### Matter tests

At minimum:

-   commissioning
-   recommissioning/reset
-   attribute reads
-   command writes
-   state updates
-   service restart
-   network interruption
-   Google Home behavior

------------------------------------------------------------------------

## 19. Implementation Phases

### Phase 0 --- Environment discovery

Before building anything:

-   identify exact Raspberry Pi model/revision;
-   confirm CPU architecture;
-   inspect installed OS and version;
-   determine libc version;
-   determine whether userspace is hard-float armhf or another ABI;
-   inspect current free RAM;
-   inspect current BlueZ version;
-   identify USB Bluetooth adapter chipset;
-   verify BLE functionality;
-   identify exact Madoka controller model.

This information determines the correct cross-compilation sysroot and
ABI.

### Phase 1 --- ARMv6 Matter feasibility spike

Goal:

``` text
Official Matter SDK
       +
Linux example
       +
ARMv6 cross compilation
       |
       v
runs on Raspberry Pi 1
       |
       v
commissionable Matter device
```

Do not work on Madoka integration until this passes.

### Phase 2 --- C++ Madoka BLE proof of concept

Implement:

``` text
scan -> connect -> status -> on/off -> set temperature
```

No Matter integration required yet.

### Phase 3 --- Internal climate abstraction

Create the clean state/control layer between Matter and Madoka.

### Phase 4 --- Matter Thermostat endpoint

Replace the feasibility example endpoint with the required
HVAC/Thermostat representation.

Initially use simulated state.

Validate it with Google Home.

### Phase 5 --- Integration

Connect:

``` text
Matter <-> ClimateController <-> Madoka BLE
```

### Phase 6 --- Reliability

Add:

-   reconnect handling
-   error states
-   persistent commissioning
-   logging
-   clean shutdown
-   systemd behavior

### Phase 7 --- Packaging

Produce the `.deb`.

### Phase 8 --- Optimization

Measure actual Pi resource consumption and remove unnecessary Matter
features/build options where practical.

------------------------------------------------------------------------

## 20. Important Non-Goals

Do NOT introduce Home Assistant.

Do NOT introduce MQTT unless a future requirement provides a strong
reason.

Do NOT require a cloud service owned/operated by this project.

Do NOT install Docker on the Raspberry Pi.

Do NOT compile software on the Raspberry Pi.

Do NOT install a development toolchain on the Raspberry Pi.

Do NOT add Go merely as an application layer around the Matter C++ SDK.

Do NOT use Python/Node as production runtime dependencies.

Do NOT implement a custom Matter protocol stack.

Do NOT reverse-engineer Madoka from scratch before examining existing
work.

------------------------------------------------------------------------

## 21. First Task for the Implementing Agent

The first implementation task is NOT to create the complete application.

The first task is:

> Build a reproducible Docker-based cross-compilation environment
> capable of compiling an official `connectedhomeip` Linux Matter
> example for the exact Raspberry Pi 1 ARMv6 userspace/ABI, package or
> copy the resulting executable to the Pi, and prove that it can run and
> participate in Matter commissioning.

The agent should first gather the exact target platform information
required to construct the correct sysroot/toolchain.

It should then create the smallest possible proof of concept.

The spike should document every patch or deviation required to make
current `connectedhomeip` work on ARMv6.

If upstream Matter SDK code must be modified, keep those modifications
minimal, isolated, documented and reproducible.

------------------------------------------------------------------------


## 21A. Current Project Status

Completed validations:

```text
Raspberry Pi / DietPi detects USB Bluetooth adapter      DONE
RTL8761BU kernel driver / firmware                       DONE
Linux hci0 interface                                     DONE
BlueZ userspace                                          DONE
BLE Central role                                         DONE
Madoka BLE discovery                                     DONE
Madoka pairing                                           DONE
Madoka bonding                                           DONE
Madoka connection                                        DONE
Madoka service discovery                                 DONE
e111 notification characteristic                         DONE
e112 write-without-response characteristic               DONE
ATT MTU / 20-byte application payload confirmed          DONE
```

Still pending:

```text
Madoka protocol framing in native C++                    TODO
Read HVAC state from C++                                 TODO
Send power command from C++                              TODO
Send target temperature from C++                        TODO
Matter SDK ARMv6 feasibility                             TODO
Matter commissioning with Google Home                   TODO
Thermostat endpoint                                      TODO
Madoka <-> Matter state bridge                           TODO
systemd service                                          TODO
Debian package                                           TODO
resource optimization                                    TODO
```

The next practical milestone should be a small C++ executable that talks to the already paired Madoka and provides basic read/control commands from the shell.

---

## 22. Definition of Success

The project is complete when:

``` text
User outside home
       |
       v
Google Home
       |
       v
Matter command
       |
       v
Raspberry Pi 1
madoka-bridge
       |
       v
Bluetooth LE
       |
       v
Daikin Madoka
       |
       v
HVAC changes state
```

and state changes made locally through the Madoka controller are
reflected back into Google Home.

The Raspberry Pi must remain stable while continuing to run its existing
lightweight services, and deployment/upgrades must require only
installing a generated Debian package.

------------------------------------------------------------------------

## 23. Key Engineering Principle

Treat the Raspberry Pi as an embedded production appliance, not as a
development machine.

All complexity belongs in the reproducible Docker build environment.

The runtime target should contain only what is necessary to operate the
bridge.
