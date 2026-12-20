# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_cache_source(granit_source NAME granit MARKER src/shader_tools/CMakeLists.txt)
if(NOT TARGET granit::shader_tools)
  add_subdirectory("${granit_source}/src/shader_tools" granit-tools EXCLUDE_FROM_ALL)
endif()

find_program(GRANIT_TINT_EXECUTABLE tint HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin" REQUIRED)
find_program(gneiss_validator spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(gneiss_shaderc main.cpp)
target_link_libraries(gneiss_shaderc PRIVATE granit::shader_tools)
gneiss_compile_options(gneiss_shaderc)
configure_file(cook.py cook.py COPYONLY)
configure_file("${granit_source}/src/shader_tools/validate.py" validate.py COPYONLY)
if(WIN32)
  add_custom_command(TARGET gneiss_shaderc POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_RUNTIME_DLLS:gneiss_shaderc> "$<TARGET_FILE_DIR:gneiss_shaderc>"
    COMMAND_EXPAND_LISTS VERBATIM)
endif()

if(GNEISS_BUILD_TESTS)
  find_program(gneiss_slang slangc HINTS "$ENV{VULKAN_SDK}/Bin")
  find_program(gneiss_dxc dxc HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin" "$ENV{VULKAN_SDK}/Bin")
  if(gneiss_slang AND gneiss_dxc)
    set(build_cases "${Python3_EXECUTABLE}" "${gneiss_SOURCE_DIR}/tests/tools/shader/build_cases.py"
        --cooker "${CMAKE_CURRENT_BINARY_DIR}/cook.py"
        --compiler "$<TARGET_FILE:gneiss_shaderc>" --validator "${gneiss_validator}"
        --tint "${GRANIT_TINT_EXECUTABLE}" --slang "${gneiss_slang}" --dxc "${gneiss_dxc}"
        --output "${gneiss_BINARY_DIR}/shader-cases")
    add_custom_target(gneiss_shader_cases COMMAND ${build_cases} DEPENDS gneiss_shaderc VERBATIM)
    set_target_properties(gneiss_shader_cases PROPERTIES FOLDER Tests)
    add_test(NAME gneiss_shader_cases COMMAND ${build_cases})
    set_tests_properties(gneiss_shader_cases PROPERTIES LABELS "asset;shader;integration" TIMEOUT 120)
  else()
    message(STATUS "未找到 slangc 或 dxc，未注册 Shader 对照测试")
  endif()
endif()
