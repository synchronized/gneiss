# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss_install_consumer LANGUAGES CXX)
enable_testing()
find_package(Gneiss CONFIG REQUIRED)
add_executable(consumer consumer.cpp)
target_link_libraries(consumer PRIVATE gneiss::engine)
if(MSVC)
  target_compile_options(consumer PRIVATE /utf-8 /W4 /WX)
endif()
get_target_property(runtime caors::caors TYPE)
if(WIN32 AND runtime STREQUAL "SHARED_LIBRARY")
  add_custom_command(TARGET consumer POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_FILE:caors::caors>" "$<TARGET_FILE_DIR:consumer>" VERBATIM)
endif()
add_test(NAME installed_host COMMAND consumer)
if(WIN32 AND TARGET Tracy::TracyClient)
  get_target_property(client Tracy::TracyClient TYPE)
  if(client STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET consumer POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:Tracy::TracyClient>" "$<TARGET_FILE_DIR:consumer>" VERBATIM)
  endif()
endif()
