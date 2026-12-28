# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_application_test "${CMAKE_CURRENT_LIST_DIR}/application.cpp")
target_link_libraries(gneiss_application_test PRIVATE gneiss_application)
gneiss_compile_options(gneiss_application_test)
set_target_properties(gneiss_application_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_application_test COMMAND gneiss_application_test)
set_tests_properties(gneiss_application_test PROPERTIES TIMEOUT 10 LABELS "headless;caors;integration")
