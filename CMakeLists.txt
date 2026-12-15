# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()
option(GNEISS_BUILD_TESTS "构建无图形依赖的基础测试" ${PROJECT_IS_TOP_LEVEL})
include(cmake/dependencies/caors_pin.cmake)
find_package(caors ${gneiss_caors_version} EXACT CONFIG REQUIRED)
add_subdirectory(engine)

if(GNEISS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests/integration/caors)
  add_test(NAME gneiss_isolation
           COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/testing/check_isolation.cmake")
endif()

if(PROJECT_IS_TOP_LEVEL)
  add_executable(gneiss_headless runtime/headless.cpp)
  target_link_libraries(gneiss_headless PRIVATE gneiss_application)
  target_compile_options(gneiss_headless PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
  if(GNEISS_BUILD_TESTS)
    add_test(NAME gneiss_headless COMMAND gneiss_headless)
    set_tests_properties(gneiss_headless PROPERTIES TIMEOUT 10 LABELS "headless;integration")
  endif()
endif()
