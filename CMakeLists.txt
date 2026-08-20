cmake_minimum_required(VERSION 3.16)
project(madoka_bridge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(GNUInstallDirs)

add_library(madoka-core src/controller.cpp src/protocol.cpp src/state.cpp)
target_include_directories(madoka-core PUBLIC include)
target_compile_options(madoka-core PRIVATE -Wall -Wextra -Wpedantic)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
  add_executable(madoka-bridge src/bluez.cpp src/daemon.cpp)
  target_link_libraries(madoka-bridge PRIVATE madoka-core PkgConfig::SYSTEMD)
  add_executable(madokactl src/cli.cpp)
  target_link_libraries(madokactl PRIVATE madoka-core PkgConfig::SYSTEMD)
  install(TARGETS madoka-bridge madokactl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()


include(CTest)
if(BUILD_TESTING)
  add_executable(protocol-tests tests/protocol_test.cpp)
  target_link_libraries(protocol-tests PRIVATE madoka-core)
  add_test(NAME protocol COMMAND protocol-tests)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(bluez-integration-tests src/bluez.cpp tests/bluez_integration_test.cpp)
    target_link_libraries(bluez-integration-tests PRIVATE madoka-core PkgConfig::SYSTEMD)
    add_test(NAME bluez-integration
             COMMAND ${CMAKE_SOURCE_DIR}/tests/run_dbus_test.sh
                     $<TARGET_FILE:bluez-integration-tests>)
    set_tests_properties(bluez-integration PROPERTIES TIMEOUT 20)
  endif()
endif()
