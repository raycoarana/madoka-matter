FROM debian:trixie-20250811-slim AS native-toolchain
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends build-essential clang-format cmake ninja-build pkg-config libsystemd-dev dbus-daemon && rm -rf /var/lib/apt/lists/*
WORKDIR /src
FROM native-toolchain AS tooling
ENTRYPOINT ["/bin/sh"]
FROM native-toolchain AS native
COPY . .
RUN tools/format.sh check && cmake -S . -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build /build && ctest --test-dir /build --output-on-failure && /build/madoka-bridge --version && /build/madokactl --version
FROM native AS test
CMD ["ctest", "--test-dir", "/build", "--output-on-failure"]
FROM debian:bookworm-20250811-slim AS raspbian-sysroot
RUN apt-get update && apt-get install -y --no-install-recommends debootstrap ca-certificates wget gnupg \
 && wget -qO /tmp/raspbian.key https://archive.raspbian.org/raspbian.public.key \
 && gpg --batch --dearmor -o /tmp/raspbian.gpg /tmp/raspbian.key \
 && debootstrap --keyring=/tmp/raspbian.gpg --foreign --arch=armhf --variant=minbase \
      --include=libavahi-client-dev,libdbus-1-dev,libglib2.0-dev,libssl-dev,libsystemd-dev,libstdc++-14-dev \
      trixie /sysroot https://archive.raspbian.org/raspbian

FROM debian:trixie-20250811-slim AS armv6-core
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends cmake ninja-build pkg-config g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user dpkg-dev fakeroot && rm -rf /var/lib/apt/lists/*
COPY --from=raspbian-sysroot /sysroot /sysroot
RUN find /sysroot/var/cache/apt/archives -name '*.deb' -exec dpkg-deb -x '{}' /sysroot ';'
WORKDIR /src
COPY . .
COPY packaging/armv6-toolchain.cmake /toolchain.cmake
RUN cmake -S . -B /arm -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_TOOLCHAIN_FILE=/toolchain.cmake && cmake --build /arm

FROM ubuntu:24.04 AS matter-source
ARG DEBIAN_FRONTEND=noninteractive
ARG MATTER_VERSION=v1.5.1.0
ARG MATTER_COMMIT=abcc720b48c5e59c0edcfe65c516f76ca9448aa3
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates git python3 && rm -rf /var/lib/apt/lists/*
RUN git config --global http.version HTTP/1.1 \
 && for attempt in 1 2 3 4 5; do \
      git clone --depth 1 --branch "$MATTER_VERSION" \
        https://github.com/project-chip/connectedhomeip.git /opt/connectedhomeip \
        && break; \
      rm -rf /opt/connectedhomeip; \
      test "$attempt" = 5 && exit 1; \
      sleep 5; \
    done \
 && test "$(git -C /opt/connectedhomeip rev-parse HEAD)" = "$MATTER_COMMIT"

FROM matter-source AS matter-armv6-build
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    binutils-arm-linux-gnueabihf build-essential curl g++-arm-linux-gnueabihf \
    libdbus-1-dev libgirepository1.0-dev libglib2.0-dev libssl-dev \
    ninja-build pkg-config \
    python3-dev python3-venv qemu-user unzip && rm -rf /var/lib/apt/lists/*
COPY --from=raspbian-sysroot /sysroot /sysroot
RUN find /sysroot/var/cache/apt/archives -name '*.deb' \
      -exec dpkg-deb -x '{}' /sysroot ';'
WORKDIR /opt/connectedhomeip
SHELL ["/bin/bash", "-c"]
RUN python3 scripts/checkout_submodules.py --shallow --platform linux
RUN bash scripts/bootstrap.sh
COPY matter/BUILD.gn examples/thermostat/linux/BUILD.gn
COPY matter/main.cpp examples/thermostat/linux/main.cpp
COPY include/madoka/matter_bridge.hpp examples/thermostat/linux/madoka/include/madoka/matter_bridge.hpp
COPY src/matter_bridge.cpp examples/thermostat/linux/madoka/matter_bridge.cpp
ENV PKG_CONFIG_SYSROOT_DIR=/sysroot
ENV PKG_CONFIG_LIBDIR=/sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig:/sysroot/usr/lib/pkgconfig:/sysroot/usr/share/pkgconfig
RUN find /sysroot -name openssl.pc -print \
 && pkg-config --modversion openssl
RUN . scripts/activate.sh \
 && export PKG_CONFIG_SYSROOT_DIR=/sysroot \
 && export PKG_CONFIG_LIBDIR=/sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig:/sysroot/usr/lib/pkgconfig:/sysroot/usr/share/pkgconfig \
 && gn gen --check --fail-on-unused-args --root=examples/thermostat/linux \
      /matter-out --args='target_os="linux" target_cpu="arm" \
      is_clang=false is_debug=false sysroot="/sysroot" \
      arm_use_thumb=false system_libdir="lib/arm-linux-gnueabihf" \
      target_cflags=["-mcpu=arm1176jzf-s","-march=armv6","-mfpu=vfp","-mfloat-abi=hard","-marm"] \
      target_ldflags=["-B/sysroot/usr/lib/arm-linux-gnueabihf/","-B/sysroot/usr/lib/gcc/arm-linux-gnueabihf/14/","-mcpu=arm1176jzf-s","-march=armv6","-mfpu=vfp","-mfloat-abi=hard","-marm"] \
      symbol_level=0 treat_warnings_as_errors=false \
      chip_build_tests=false \
      chip_config_network_layer_ble=false chip_enable_ble=false' \
 && ninja -C /matter-out
RUN ninja -C /matter-out -t commands thermostat-app | tail -1
RUN find /sysroot/usr/lib/gcc -maxdepth 4 -type f \
      \( -name 'crtbeginS.o' -o -name 'libgcc.a' \) -print \
 && arm-linux-gnueabihf-g++ \
      -B/sysroot/usr/lib/gcc/arm-linux-gnueabihf/14/ \
      -print-file-name=crtbeginS.o

FROM matter-armv6-build AS matter-armv6
RUN arm-linux-gnueabihf-readelf -h /matter-out/thermostat-app \
 && arm-linux-gnueabihf-readelf -A /matter-out/thermostat-app \
      | tee /matter-out/elf-attributes.txt \
 && grep -Eq 'Tag_CPU_arch: v6(KZ)?$' /matter-out/elf-attributes.txt \
 && grep -q 'Tag_ABI_VFP_args: VFP registers' /matter-out/elf-attributes.txt \
 && qemu-arm -cpu arm1176 -L /sysroot /matter-out/thermostat-app --help \
      > /matter-out/qemu-smoke.txt
COPY --chmod=0755 packaging/export-matter.sh /usr/local/bin/export-matter
CMD ["export-matter", "/matter-out", "/out"]

FROM armv6-core AS armv6
COPY --from=matter-armv6-build /matter-out/thermostat-app /matter/madoka-matter
CMD ["packaging/package-armv6.sh", "/arm", "/out", "/matter/madoka-matter"]
