# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(gneiss_caors_integration LANGUAGES CXX)
  enable_testing()
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()

set(root "${CMAKE_CURRENT_LIST_DIR}/../../..")
include("${root}/cmake/dependencies/caors_pin.cmake")
find_package(caors ${gneiss_caors_version} EXACT CONFIG REQUIRED)
if(NOT TARGET gneiss_foundation)
  add_subdirectory("${root}/engine" engine)
endif()
add_subdirectory("${root}/cmake/testing/fixtures/caors_consumer" consumer)

add_executable(gneiss_simulation_clock simulation_clock.cpp)
target_compile_features(gneiss_simulation_clock PRIVATE cxx_std_20)
target_compile_options(gneiss_simulation_clock PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
target_include_directories(gneiss_simulation_clock PRIVATE "${root}/engine/src")
set_target_properties(gneiss_simulation_clock PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_simulation_clock COMMAND gneiss_simulation_clock)
set_tests_properties(gneiss_simulation_clock PROPERTIES TIMEOUT 10 LABELS "world;unit")

add_executable(gneiss_world_shutdown world_shutdown.cpp)
target_link_libraries(gneiss_world_shutdown PRIVATE gneiss_foundation)
target_compile_options(gneiss_world_shutdown PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
set_target_properties(gneiss_world_shutdown PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_world_shutdown COMMAND gneiss_world_shutdown)
set_tests_properties(gneiss_world_shutdown PROPERTIES TIMEOUT 10 LABELS "world;caors;integration")

add_executable(gneiss_application_test application.cpp)
target_link_libraries(gneiss_application_test PRIVATE gneiss_application)
target_compile_options(gneiss_application_test PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
set_target_properties(gneiss_application_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_application_test COMMAND gneiss_application_test)
set_tests_properties(gneiss_application_test PROPERTIES TIMEOUT 10 LABELS "headless;caors;integration")
