# CryptPass portable core. Builds as an ESP-IDF component or as a plain CMake
# static library for host tests/simulator (see tests/CMakeLists.txt).
file(GLOB_RECURSE CP_CORE_SRCS ${CMAKE_CURRENT_LIST_DIR}/src/*.c)

set(CP_WARNINGS -Wall -Wextra -Wshadow -Wno-unused-parameter -Wformat=2 -Wstrict-prototypes)

if(ESP_PLATFORM)
  idf_component_register(
    SRCS ${CP_CORE_SRCS}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS src src/kdbx src/ui
    REQUIRES mbedtls argon2 yxml esp_rom)
  target_compile_options(${COMPONENT_LIB} PRIVATE ${CP_WARNINGS} -Werror)
else()
  add_library(cryptpass_core STATIC ${CP_CORE_SRCS})
  target_include_directories(cryptpass_core PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include
                             PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src ${CMAKE_CURRENT_LIST_DIR}/src/kdbx
                                     ${CMAKE_CURRENT_LIST_DIR}/src/ui)
  target_link_libraries(cryptpass_core PUBLIC mbedcrypto argon2 yxml miniz)
  target_compile_options(cryptpass_core PRIVATE ${CP_WARNINGS} -Werror)
endif()
