# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss_caors_consumer LANGUAGES CXX)
enable_testing()

include(caors_pin.cmake)
find_package(caors ${gneiss_caors_version} EXACT CONFIG REQUIRED)
add_executable(caors_consumer main.cpp)
target_compile_features(caors_consumer PRIVATE cxx_std_20)
target_link_libraries(caors_consumer PRIVATE caors::caors)
add_test(NAME caors_consumer COMMAND caors_consumer)
