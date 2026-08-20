#!/bin/sh
set -eu
build=${1:?}; out=${2:?}; version=0.1.0
root=$(mktemp -d); trap 'rm -rf "$root"' EXIT
mkdir -p "$root/DEBIAN" "$root/usr/bin" "$root/lib/systemd/system" "$root/usr/share/dbus-1/system.d" "$root/etc/madoka-bridge" "$root/var/lib/madoka-bridge" "$root/usr/share/doc/madoka-bridge"
install -m755 "$build/madoka-bridge" "$build/madokactl" "$root/usr/bin/"
install -m644 packaging/madoka-bridge.service "$root/lib/systemd/system/"
install -m644 packaging/org.madoka.Bridge1.conf "$root/usr/share/dbus-1/system.d/"
install -m644 packaging/madoka-bridge.conf "$root/etc/madoka-bridge/"
install -m644 README.md LICENSE "$root/usr/share/doc/madoka-bridge/"
install -m755 packaging/postinst packaging/prerm "$root/DEBIAN/"
printf '%s\n' 'Package: madoka-bridge' "Version: $version" 'Architecture: armhf' 'Maintainer: madoka-bridge contributors' 'Depends: bluez, dbus, libc6 (>= 2.41), libstdc++6 (>= 14.2), libsystemd0 (>= 257)' 'Description: Lightweight Daikin Madoka BLE bridge' > "$root/DEBIAN/control"
for exe in "$root/usr/bin/madoka-bridge" "$root/usr/bin/madokactl"; do arm-linux-gnueabihf-readelf -A "$exe" | grep -Eq 'Tag_CPU_arch: v6(KZ)?$'; arm-linux-gnueabihf-readelf -A "$exe" | grep -q 'Tag_ABI_VFP_args: VFP registers'; qemu-arm -cpu arm1176 -L /sysroot "$exe" --version; done
find "$root" -print0 | xargs -0 touch -h -d '@0'; mkdir -p "$out"; export SOURCE_DATE_EPOCH=0
fakeroot dpkg-deb --root-owner-group --build "$root" "$out/madoka-bridge_${version}_armhf.deb"
