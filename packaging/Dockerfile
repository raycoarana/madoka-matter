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
 && debootstrap --keyring=/tmp/raspbian.gpg --foreign --arch=armhf --variant=minbase --include=libsystemd-dev,libstdc++-14-dev trixie /sysroot https://archive.raspbian.org/raspbian

FROM debian:trixie-20250811-slim AS armv6
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends cmake ninja-build pkg-config g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user dpkg-dev fakeroot && rm -rf /var/lib/apt/lists/*
COPY --from=raspbian-sysroot /sysroot /sysroot
RUN find /sysroot/var/cache/apt/archives -name '*.deb' -exec dpkg-deb -x '{}' /sysroot ';'
WORKDIR /src
COPY . .
COPY packaging/armv6-toolchain.cmake /toolchain.cmake
RUN cmake -S . -B /arm -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_TOOLCHAIN_FILE=/toolchain.cmake && cmake --build /arm
CMD ["packaging/package-armv6.sh", "/arm", "/out"]
