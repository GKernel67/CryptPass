# CryptPass bare-metal "OS" for Raspberry Pi 2B / 3B / 3B+ / Zero 2 W (32-bit).
#
#   cmake -S rpi -B build/rpi            (uses rpi/cmake/arm-none-eabi.cmake)
#   cmake --build build/rpi -j          -> build/rpi/kernel7.img
#
# See docs/RASPBERRY_PI.md.
cmake_minimum_required(VERSION 3.16)
if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/cmake/arm-none-eabi.cmake)
endif()
project(cryptpass_rpi C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CP_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_C_FLAGS_RELEASE "-O2")

set(RPI_KDF_TARGET_MS 1500 CACHE STRING "Argon2 calibration target for new vaults (ms)")
set(RPI_STATUS_LED_GPIO -1 CACHE STRING "GPIO driving an 'unlocked' LED (-1 = none)")

# Platform limits for the whole build (core + platform): the Pi has 1 GB RAM.
add_compile_definitions(
  CP_MAX_KDF_MEMORY=268435456u       # open KeePass/KeePassXC files with up to 256 MiB Argon2
  CP_KDF_DEFAULT_MEMORY=33554432u    # new vaults: 32 MiB Argon2
  CP_MAX_ARENA_BYTES=8388608u
  MBEDTLS_CONFIG_FILE="mbedtls_config_rpi.h")
include_directories(${CMAKE_CURRENT_LIST_DIR}/include)

# ---- mbedTLS 3.6 (sources only; compiled with our config) ----
if(DEFINED CP_MBEDTLS_DIR)
  set(_mbed ${CP_MBEDTLS_DIR})
elseif(DEFINED ENV{IDF_PATH} AND EXISTS "$ENV{IDF_PATH}/components/mbedtls/mbedtls/library/aes.c")
  set(_mbed "$ENV{IDF_PATH}/components/mbedtls/mbedtls")
elseif(EXISTS ${CP_ROOT}/build/host/_deps/mbedtls-src/library/aes.c)
  set(_mbed ${CP_ROOT}/build/host/_deps/mbedtls-src)
else()
  include(FetchContent)
  FetchContent_Declare(mbedtls_src GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git GIT_TAG v3.6.4
                       GIT_SHALLOW TRUE GIT_SUBMODULES framework)
  FetchContent_Populate(mbedtls_src)
  set(_mbed ${mbedtls_src_SOURCE_DIR})
endif()
message(STATUS "Using mbedTLS sources from ${_mbed}")
file(GLOB MBED_SRCS ${_mbed}/library/*.c)
add_library(mbedcrypto STATIC ${MBED_SRCS})
target_include_directories(mbedcrypto PUBLIC ${_mbed}/include ${CMAKE_CURRENT_LIST_DIR}/include
                           PRIVATE ${_mbed}/library)
target_compile_options(mbedcrypto PRIVATE -w)

# ---- portable core + vendored libraries (same sources as the ESP32 build) ----
add_subdirectory(${CP_ROOT}/firmware/components/argon2 ${CMAKE_BINARY_DIR}/argon2)
add_subdirectory(${CP_ROOT}/firmware/components/yxml ${CMAKE_BINARY_DIR}/yxml)
add_subdirectory(${CP_ROOT}/firmware/components/miniz ${CMAKE_BINARY_DIR}/miniz)
add_subdirectory(${CP_ROOT}/firmware/components/cryptpass_core ${CMAKE_BINARY_DIR}/cryptpass_core)
target_compile_options(argon2 PRIVATE -O2 -Wno-unused-function -Wno-type-limits)

# ---- kernel ----
add_executable(kernel7.elf
  src/boot.S src/main.c src/platform_rpi.c src/syscalls.c src/mmu.c src/timer_gpio.c src/uart.c
  src/mbox.c src/fb.c src/rng.c src/emmc.c src/storage.c src/i2c.c src/input.c)
target_compile_definitions(kernel7.elf PRIVATE RPI_KDF_TARGET_MS=${RPI_KDF_TARGET_MS}
                           RPI_STATUS_LED_GPIO=${RPI_STATUS_LED_GPIO})
target_compile_options(kernel7.elf PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wshadow -Werror -Wno-unused-parameter>)
target_link_libraries(kernel7.elf PRIVATE cryptpass_core -Wl,--whole-archive -Wl,--no-whole-archive c m gcc nosys)
target_link_options(kernel7.elf PRIVATE -T${CMAKE_CURRENT_LIST_DIR}/src/link.ld -Wl,-Map=${CMAKE_BINARY_DIR}/kernel7.map)
set_target_properties(kernel7.elf PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/link.ld)
add_custom_command(TARGET kernel7.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary kernel7.elf kernel7.img
  COMMAND ${CMAKE_SIZE} kernel7.elf
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  COMMENT "kernel7.img")
