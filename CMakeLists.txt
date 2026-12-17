# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()
option(GNEISS_BUILD_TESTS "构建当前产品的测试" ${PROJECT_IS_TOP_LEVEL})
include(cmake/dependencies/caors.cmake)
option(GNEISS_BUILD_ASSET_TOOLS "构建宿主端资产工具" ${PROJECT_IS_TOP_LEVEL})
option(GNEISS_AUDIO_DEVICE "启用原生 miniaudio 播放设备" OFF)
option(GNEISS_OFFLINE_AUDIO "启用宿主离线 PCM 混音" OFF)
include(cmake/products.cmake)
if(GNEISS_AUDIO_DEVICE)
  set(GNEISS_OFFLINE_AUDIO ON)
endif()
if(GNEISS_OFFLINE_AUDIO OR (GNEISS_BUILD_ASSET_TOOLS AND NOT CMAKE_CROSSCOMPILING))
  include(cmake/dependencies/miniaudio.cmake)
endif()
add_subdirectory(engine)

if(GNEISS_BUILD_ASSET_TOOLS AND NOT CMAKE_CROSSCOMPILING)
  add_subdirectory(tools/asset)
  add_subdirectory(tools/assetc)
endif()

include(cmake/testing/architecture.cmake)

if(NOT gneiss_backend STREQUAL "NONE")
  include(cmake/dependencies/granit.cmake)
  add_subdirectory(engine/src/function/rendering)
endif()

gneiss_check_architecture()

if(GNEISS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests/integration/caors)
  if(TARGET gneiss_rendering)
    add_subdirectory(tests/integration/rendering)
  endif()
  add_test(NAME gneiss_products
           COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/testing/check_products.cmake")
  add_test(NAME gneiss_isolation
           COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/testing/check_isolation.cmake")
endif()

if(PROJECT_IS_TOP_LEVEL)
  add_executable(gneiss_headless runtime/headless.cpp)
  target_link_libraries(gneiss_headless PRIVATE gneiss::engine)
  gneiss_compile_options(gneiss_headless)
  if(GNEISS_BUILD_TESTS)
    add_test(NAME gneiss_headless COMMAND gneiss_headless)
    set_tests_properties(gneiss_headless PROPERTIES TIMEOUT 10 LABELS "headless;integration")
  endif()
endif()
