# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(solo "${generated}/solo.glb")
set(glb "${generated}/knight.glb")
add_custom_command(OUTPUT "${solo}" "${solo}.meta" "${glb}" "${glb}.meta" "${generated}/tracks.h" "${generated}/binding.h"
  COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/prepare.py" "${GNEISS_KNIGHT_SOURCE}" "${generated}"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/assets/knight.glb.meta" "${glb}.meta"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/assets/solo.glb.meta" "${solo}.meta"
  DEPENDS layout.py assets/joints.json assets/solo.glb.meta prepare.py assets/knight.glb.meta "${GNEISS_KNIGHT_SOURCE}" VERBATIM)
add_custom_target(knight_inputs DEPENDS "${glb}" "${glb}.meta" "${generated}/tracks.h" "${generated}/binding.h")
add_executable(knight_bake bake.cpp)
target_compile_features(knight_bake PRIVATE cxx_std_20)
add_dependencies(knight_bake knight_inputs)
target_include_directories(knight_bake PRIVATE "${generated}")
target_link_libraries(knight_bake PRIVATE ozz_offline)
gneiss_compile_options(knight_bake)
add_custom_command(OUTPUT "${generated}/clips.h"
  COMMAND knight_bake "${generated}/clips.h" DEPENDS knight_bake VERBATIM)
add_library(knight_player STATIC player.cpp "${generated}/clips.h")
add_dependencies(knight_player knight_inputs)
target_include_directories(knight_player PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${generated}")
target_link_libraries(knight_player PRIVATE gneiss_animation)
gneiss_compile_options(knight_player)
target_link_libraries(gneiss_client PRIVATE knight_player)
target_compile_definitions(gneiss_client PRIVATE GNEISS_KNIGHT=1)
set(sample "${CMAKE_CURRENT_SOURCE_DIR}/../crystals")
set(data "${gneiss_BINARY_DIR}/runtime/client/$<CONFIG>/knight")
set(inputs "${glb}" "${sample}/assets/textured.json" "${sample}/assets/textured.slang" "${sample}/assets/azure.ppm")
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
set(outputs "${data}/assets.gnms" "${data}/manifest.txt" "${data}/part-0.gnpk")
add_custom_command(OUTPUT ${outputs}
  COMMAND "${CMAKE_COMMAND}" "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>"
    "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Dinputs=${inputs}" -Dcount=32
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${data}"
    -P "${sample}/cook.cmake"
  DEPENDS gneiss_client_assetc gneiss_assetc knight_inputs "${sample}/cook.cmake" ${inputs} ${metadata}
    "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_knight_data DEPENDS ${outputs})
set(entry "08c26a94-9b62-4f41-a2df-f2295eb2105c")
add_custom_target(gneiss_knight_run COMMAND gneiss_client --knight "${data}" "${entry}"
  DEPENDS gneiss_client gneiss_knight_data USES_TERMINAL VERBATIM)
if(GNEISS_BUILD_TESTS)
  add_executable(knight_export_pose export_pose.cpp)
  target_link_libraries(knight_export_pose PRIVATE knight_player)
  target_compile_features(knight_export_pose PRIVATE cxx_std_20)
  gneiss_compile_options(knight_export_pose)
  set_target_properties(knight_export_pose PROPERTIES FOLDER Tests)
  add_custom_command(OUTPUT "${generated}/walking_pose.h"
    COMMAND knight_export_pose "${generated}/walking_pose.h" DEPENDS knight_export_pose VERBATIM)
  add_custom_target(knight_gpu_inputs DEPENDS "${generated}/walking_pose.h" knight_inputs)
  add_custom_target(knight_test_data ALL DEPENDS gneiss_knight_data)
  add_test(NAME gneiss_knight_layout COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/check_layout.py")
  add_test(NAME gneiss_knight_window COMMAND gneiss_client --knight-test "${data}" "${entry}")
  set_tests_properties(gneiss_knight_window PROPERTIES LABELS "gpu;window;integration"
    PASS_REGULAR_EXPRESSION "KNIGHT_OK" TIMEOUT 120 RESOURCE_LOCK dungeon_window)
endif()

# 独立打包，两个实例使用同一单人预制体，保留单独的地牢和双骑士对照。
set(journey "${gneiss_BINARY_DIR}/runtime/client/$<CONFIG>/journey")
set(inputs ${gneiss_dungeon_inputs} "${solo}")
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
set(outputs "${journey}/assets.gnms" "${journey}/manifest.txt")
foreach(i RANGE 0 19)
  list(APPEND outputs "${journey}/part-${i}.gnpk")
endforeach()
add_custom_command(OUTPUT ${outputs}
  COMMAND "${CMAKE_COMMAND}" "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>"
    "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Dinputs=${inputs}" -Dcount=1 -Dparts=20
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${journey}"
    -P "${sample}/cook.cmake"
  DEPENDS gneiss_client_assetc gneiss_assetc gneiss_dungeon_demo knight_inputs "${sample}/cook.cmake"
    ${inputs} ${metadata} "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_journey_data DEPENDS ${outputs})
set(route --journey "${journey}" 94456fc1-4c21-4de9-8359-f67bbbc8da83 031f2396-24f6-4eff-bbb1-dceb11a07718)
add_custom_target(gneiss_journey_run COMMAND gneiss_client ${route}
  DEPENDS gneiss_journey_data USES_TERMINAL VERBATIM)
set(stress ${route})
list(POP_FRONT stress)
add_custom_target(gneiss_journey_stress COMMAND gneiss_client --journey-stress ${stress}
  DEPENDS gneiss_journey_data USES_TERMINAL VERBATIM)
if(GNEISS_BUILD_TESTS)
  add_dependencies(knight_test_data gneiss_journey_data)
  add_test(NAME gneiss_journey_window COMMAND gneiss_client ${route})
  set_tests_properties(gneiss_journey_window PROPERTIES LABELS "gpu;window;integration"
    PASS_REGULAR_EXPRESSION "JOURNEY_OK" TIMEOUT 120 RESOURCE_LOCK dungeon_window)
endif()
