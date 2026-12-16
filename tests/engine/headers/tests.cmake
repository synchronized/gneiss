# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 每个原生头独占翻译单元，防止依赖其他头的包含顺序或预编译头。
file(GLOB_RECURSE headers CONFIGURE_DEPENDS RELATIVE "${root}/engine/include"
     "${root}/engine/include/gneiss/*.h")
add_library(gneiss_header_checks OBJECT)
list(APPEND headers gneiss/config.h)
foreach(header IN LISTS headers)
  set(unit "${CMAKE_CURRENT_BINARY_DIR}/headers/${header}.cpp")
  file(GENERATE OUTPUT "${unit}" CONTENT "#include <${header}>\n")
  target_sources(gneiss_header_checks PRIVATE "${unit}")
endforeach()
target_link_libraries(gneiss_header_checks PRIVATE gneiss::engine)
gneiss_compile_options(gneiss_header_checks)
set_target_properties(gneiss_header_checks PROPERTIES FOLDER "Tests"
  UNITY_BUILD OFF DISABLE_PRECOMPILE_HEADERS ON)

add_executable(gneiss_header_consumer "${CMAKE_CURRENT_LIST_DIR}/consumer.cpp")
target_link_libraries(gneiss_header_consumer PRIVATE gneiss::engine)
gneiss_compile_options(gneiss_header_consumer)
add_dependencies(gneiss_header_consumer gneiss_header_checks)
set_target_properties(gneiss_header_consumer PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_header_consumer COMMAND gneiss_header_consumer)
set_tests_properties(gneiss_header_consumer PROPERTIES TIMEOUT 10 LABELS "headers;consumer")
