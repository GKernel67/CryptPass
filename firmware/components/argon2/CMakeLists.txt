# PHC Argon2 reference implementation (CC0 / Apache-2.0), portable "ref" backend.
# Threading disabled: KDBX parallelism > 1 is computed sequentially (same result).
set(ARGON2_SRCS
  ${CMAKE_CURRENT_LIST_DIR}/src/argon2.c
  ${CMAKE_CURRENT_LIST_DIR}/src/core.c
  ${CMAKE_CURRENT_LIST_DIR}/src/encoding.c
  ${CMAKE_CURRENT_LIST_DIR}/src/ref.c
  ${CMAKE_CURRENT_LIST_DIR}/src/thread.c
  ${CMAKE_CURRENT_LIST_DIR}/src/blake2/blake2b.c)
if(ESP_PLATFORM)
  idf_component_register(SRCS ${ARGON2_SRCS} INCLUDE_DIRS include PRIV_INCLUDE_DIRS src)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE ARGON2_NO_THREADS)
  target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function -Wno-type-limits)
else()
  add_library(argon2 STATIC ${ARGON2_SRCS})
  target_include_directories(argon2 PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)
  target_compile_definitions(argon2 PRIVATE ARGON2_NO_THREADS)
endif()
