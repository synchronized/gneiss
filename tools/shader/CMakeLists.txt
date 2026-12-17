# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

if(gneiss_offline AND GRANIT_SHADER_TOOLCHAIN_MODE MATCHES "^(auto|download)$")
  message(FATAL_ERROR "离线构建请使用 system 模式并指定 GRANIT_SHADER_TOOLCHAIN_ROOT")
endif()
caors_cache_source(granit_source NAME granit MARKER src/shader_tools/CMakeLists.txt)
add_subdirectory("${granit_source}/src/shader_tools" granit-tools EXCLUDE_FROM_ALL)

if(NOT GRANIT_TINT_EXECUTABLE)
  message(FATAL_ERROR "跨平台 Shader 构建需要 Tint")
endif()
find_program(gneiss_validator spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(gneiss_shaderc main.cpp)
target_link_libraries(gneiss_shaderc PRIVATE granit::shader_tools)
gneiss_compile_options(gneiss_shaderc)
configure_file(cook.py cook.py COPYONLY)
configure_file("${granit_source}/src/shader_tools/translate.py" translate.py COPYONLY)
if(WIN32)
  add_custom_command(TARGET gneiss_shaderc POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin/dxcompiler.dll" "$<TARGET_FILE_DIR:gneiss_shaderc>" VERBATIM)
endif()

if(GNEISS_BUILD_TESTS)
  find_program(gneiss_slang slangc HINTS "$ENV{VULKAN_SDK}/Bin")
  if(gneiss_slang)
    set(build_cases "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/tools/shader/build_cases.py"
        --cooker "${CMAKE_CURRENT_BINARY_DIR}/cook.py"
        --compiler "$<TARGET_FILE:gneiss_shaderc>" --validator "${gneiss_validator}"
        --tint "${GRANIT_TINT_EXECUTABLE}" --slang "${gneiss_slang}"
        --output "${PROJECT_BINARY_DIR}/shader-cases")
    add_custom_target(gneiss_shader_cases COMMAND ${build_cases} DEPENDS gneiss_shaderc VERBATIM)
    set_target_properties(gneiss_shader_cases PROPERTIES FOLDER Tests)
    add_test(NAME gneiss_shader_cases COMMAND ${build_cases})
    set_tests_properties(gneiss_shader_cases PROPERTIES LABELS "asset;shader;integration" TIMEOUT 120)
  endif()
endif()
