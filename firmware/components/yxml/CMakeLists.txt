# yxml (MIT, Yoran Heling) — small streaming XML tokenizer.
if(ESP_PLATFORM)
  idf_component_register(SRCS yxml.c INCLUDE_DIRS .)
else()
  add_library(yxml STATIC ${CMAKE_CURRENT_LIST_DIR}/yxml.c)
  target_include_directories(yxml PUBLIC ${CMAKE_CURRENT_LIST_DIR})
endif()
