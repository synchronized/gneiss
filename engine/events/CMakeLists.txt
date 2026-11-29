# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_library(gneiss_events INTERFACE)
add_library(gneiss::events ALIAS gneiss_events)
target_include_directories(gneiss_events INTERFACE
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_compile_features(gneiss_events INTERFACE cxx_std_20)
target_link_libraries(gneiss_events INTERFACE EnTT::EnTT)
