# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_simulation_clock "${CMAKE_CURRENT_LIST_DIR}/simulation_clock.cpp")
target_link_libraries(gneiss_simulation_clock PRIVATE gneiss::headers)
gneiss_compile_options(gneiss_simulation_clock NO_CAORS)
set_target_properties(gneiss_simulation_clock PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_simulation_clock COMMAND gneiss_simulation_clock)
set_tests_properties(gneiss_simulation_clock PROPERTIES TIMEOUT 10 LABELS "world;unit")

add_executable(gneiss_ecs_test "${CMAKE_CURRENT_LIST_DIR}/ecs.cpp")
target_link_libraries(gneiss_ecs_test PRIVATE gneiss_application)
gneiss_compile_options(gneiss_ecs_test)
set_target_properties(gneiss_ecs_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_ecs_test COMMAND gneiss_ecs_test)
set_tests_properties(gneiss_ecs_test PROPERTIES TIMEOUT 10 LABELS "world;caors;integration")

add_executable(gneiss_scene_instance_test "${CMAKE_CURRENT_LIST_DIR}/scene_instance.cpp")
target_link_libraries(gneiss_scene_instance_test PRIVATE gneiss_application)
gneiss_compile_options(gneiss_scene_instance_test)
set_target_properties(gneiss_scene_instance_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_scene_instance_test COMMAND gneiss_scene_instance_test)
set_tests_properties(gneiss_scene_instance_test PROPERTIES TIMEOUT 10 LABELS "scene;world;caors;integration")

add_executable(gneiss_world_shutdown "${CMAKE_CURRENT_LIST_DIR}/world_shutdown.cpp")
target_link_libraries(gneiss_world_shutdown PRIVATE gneiss_world)
gneiss_compile_options(gneiss_world_shutdown)
set_target_properties(gneiss_world_shutdown PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_world_shutdown COMMAND gneiss_world_shutdown)
set_tests_properties(gneiss_world_shutdown PROPERTIES TIMEOUT 10 LABELS "world;caors;integration")

if(NOT CMAKE_CROSSCOMPILING)
  add_executable(gneiss_profile_test "${CMAKE_CURRENT_LIST_DIR}/profile.cpp")
  target_link_libraries(gneiss_profile_test PRIVATE gneiss_application)
  gneiss_compile_options(gneiss_profile_test)
  set_target_properties(gneiss_profile_test PROPERTIES FOLDER "Tests")
  add_test(NAME gneiss_profile_test COMMAND gneiss_profile_test)
  set_tests_properties(gneiss_profile_test PROPERTIES TIMEOUT 15 LABELS "world;integration")
endif()
