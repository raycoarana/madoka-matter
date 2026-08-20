set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)
set(CMAKE_SYSROOT /sysroot)
# GCC resolves the last of -mcpu/-march when their implied architectures differ.
# Keep the explicit ARMv6 architecture last; the reverse order selects armv7-a.
set(ARMV6_FLAGS "-mcpu=arm1176jzf-s -march=armv6 -mfpu=vfp -mfloat-abi=hard -marm")
set(RASPBIAN_GCC "-B/sysroot/usr/lib/arm-linux-gnueabihf/ -B/sysroot/usr/lib/gcc/arm-linux-gnueabihf/14/")
set(CMAKE_C_FLAGS_INIT "${RASPBIAN_GCC} ${ARMV6_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${RASPBIAN_GCC} ${ARMV6_FLAGS}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--as-needed")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "/sysroot")
set(ENV{PKG_CONFIG_LIBDIR} "/sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig:/sysroot/usr/share/pkgconfig")
