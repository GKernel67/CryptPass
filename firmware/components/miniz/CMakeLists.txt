# miniz 3.1.2 (MIT) — used for host builds only. On ESP32-S3 the ROM copy of
# miniz (tinfl/tdefl, esp_rom/include/miniz.h) is used instead, so this is an
# empty component there (no sources, no include dirs => no header conflict).
if(ESP_PLATFORM)
  idf_component_register()
else()
  add_library(miniz STATIC ${CMAKE_CURRENT_LIST_DIR}/miniz.c ${CMAKE_CURRENT_LIST_DIR}/miniz_tdef.c
                           ${CMAKE_CURRENT_LIST_DIR}/miniz_tinfl.c)
  target_include_directories(miniz PUBLIC ${CMAKE_CURRENT_LIST_DIR})
  target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_APIS
                                          MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
endif()
