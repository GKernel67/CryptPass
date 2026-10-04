# Host build: portable core + simulator platform + unit tests.
#   cmake -S tests -B build/host && cmake --build build/host -j && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.16)
project(cryptpass_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CP_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
option(CP_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" ON)

if(CP_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

# ---- mbedTLS 3.6 (same major/minor as ESP-IDF v5.5) ----
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
if(DEFINED CP_MBEDTLS_DIR)
  set(_mbed ${CP_MBEDTLS_DIR})
elseif(DEFINED ENV{IDF_PATH} AND EXISTS "$ENV{IDF_PATH}/components/mbedtls/mbedtls/CMakeLists.txt")
  set(_mbed "$ENV{IDF_PATH}/components/mbedtls/mbedtls")
endif()
if(_mbed)
  message(STATUS "Using mbedTLS from ${_mbed}")
  add_subdirectory(${_mbed} ${CMAKE_BINARY_DIR}/mbedtls EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(mbedtls GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git GIT_TAG v3.6.4
                       GIT_SHALLOW TRUE GIT_SUBMODULES framework)
  FetchContent_MakeAvailable(mbedtls)
endif()

# ---- vendored libraries ----
add_subdirectory(${CP_ROOT}/firmware/components/argon2 ${CMAKE_BINARY_DIR}/argon2)
add_subdirectory(${CP_ROOT}/firmware/components/yxml ${CMAKE_BINARY_DIR}/yxml)
add_subdirectory(${CP_ROOT}/firmware/components/miniz ${CMAKE_BINARY_DIR}/miniz)
add_subdirectory(${CP_ROOT}/firmware/components/cryptpass_core ${CMAKE_BINARY_DIR}/cryptpass_core)

# ---- simulator platform (host implementation of cp/platform.h) ----
add_library(cp_sim STATIC ${CP_ROOT}/tools/simulator/sim_platform.c ${CP_ROOT}/tools/simulator/sim_script.c)
target_include_directories(cp_sim PUBLIC ${CP_ROOT}/tools/simulator)
target_link_libraries(cp_sim PUBLIC cryptpass_core miniz)

# ---- unit tests ----
file(GLOB CP_TESTS ${CMAKE_CURRENT_LIST_DIR}/unit/test_*.c)
enable_testing()
foreach(src ${CP_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(${name} ${src})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/unit)
  target_link_libraries(${name} PRIVATE cp_sim cryptpass_core)
  add_test(NAME ${name} COMMAND ${name} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
# The Raspberry Pi input layer is portable C: tested on the host against a simulated TCA8418.
target_include_directories(test_rpi_input PRIVATE ${CP_ROOT}/rpi/include)

# ---- simulator executable + interop helper ----
if(EXISTS ${CP_ROOT}/tools/simulator/sim_main.c)
  add_executable(cryptpass_sim ${CP_ROOT}/tools/simulator/sim_main.c)
  target_link_libraries(cryptpass_sim PRIVATE cp_sim cryptpass_core)
endif()
add_executable(kdbx_tool ${CP_ROOT}/tools/simulator/kdbx_tool.c)
target_link_libraries(kdbx_tool PRIVATE cp_sim cryptpass_core)
