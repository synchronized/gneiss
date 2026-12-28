# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(gneiss_caors_integration LANGUAGES CXX)
  enable_testing()
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()

set(root "${CMAKE_CURRENT_LIST_DIR}/../../..")
include("${root}/cmake/dependencies/caors.cmake")
if(NOT TARGET gneiss_foundation)
  add_subdirectory("${root}/engine" engine)
endif()
add_subdirectory("${root}/cmake/testing/fixtures/caors_consumer" consumer)

include("${root}/tests/engine/scene/tests.cmake")
include("${root}/tests/engine/application/tests.cmake")
include("${root}/tests/engine/asset/tests.cmake")
include("${root}/tests/engine/io/tests.cmake")
include("${root}/tests/tools/asset/tests.cmake")
include("${root}/tests/engine/headers/tests.cmake")
