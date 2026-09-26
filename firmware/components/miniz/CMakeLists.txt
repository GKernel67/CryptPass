# miniz 3.1.2 (MIT) — used for host builds only. On ESP32-S3 the ROM copy of
# miniz (tinfl/tdefl) is used instead, see cryptpass_core/src/kdbx/gz.c.
add_library(miniz STATIC miniz.c miniz_tdef.c miniz_tinfl.c)
target_include_directories(miniz PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
