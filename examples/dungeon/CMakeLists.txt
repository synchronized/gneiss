# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(sample "${CMAKE_CURRENT_SOURCE_DIR}/../crystals")
set(data "${gneiss_BINARY_DIR}/runtime/client/$<CONFIG>/dungeon")
set(entry "67235907-f36f-4120-927f-265fdb7bacf5")
add_executable(gneiss_dungeon_split split.cpp)
target_link_libraries(gneiss_dungeon_split PRIVATE gneiss_asset_tools)
gneiss_compile_options(gneiss_dungeon_split)
if(WIN32)
  add_custom_command(TARGET gneiss_dungeon_split POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_RUNTIME_DLLS:gneiss_dungeon_split> "$<TARGET_FILE_DIR:gneiss_dungeon_split>"
    COMMAND_EXPAND_LISTS VERBATIM)
endif()
set(glb "${CMAKE_CURRENT_SOURCE_DIR}/assets/dungeon.glb")
set(zone_a "94456fc1-4c21-4de9-8359-f67bbbc8da83")
set(zone_b "031f2396-24f6-4eff-bbb1-dceb11a07718")
set(a "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/a.json")
set(b "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/b.json")
set(stairs "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/stairs.obj")
add_custom_command(OUTPUT "${stairs}" "${stairs}.meta" "${a}" "${a}.meta" "${b}" "${b}.meta"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
  COMMAND gneiss_dungeon_split "${glb}" "${glb}.meta" "${a}" "${zone_a}" "${b}" "${zone_b}" "${stairs}"
  DEPENDS gneiss_dungeon_split "${glb}" "${glb}.meta" VERBATIM)
set(inputs "${stairs}" "${glb}" "${a}" "${b}"
  "${sample}/assets/textured.json" "${sample}/assets/textured.slang" "${sample}/assets/azure.ppm")
if(GNEISS_KNIGHT_SOURCE)
  set(gneiss_dungeon_inputs "${inputs}" PARENT_SCOPE)
endif()
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
# 七个原网格、多级楼梯、图集、材质、三个预制体和三个模板输入。每包一个资产。
set(outputs "${data}/assets.gnms" "${data}/manifest.txt")
foreach(i RANGE 0 15)
  list(APPEND outputs "${data}/part-${i}.gnpk")
endforeach()
add_custom_command(OUTPUT ${outputs}
  COMMAND "${CMAKE_COMMAND}" "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>"
    "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Dinputs=${inputs}" -Dcount=1 -Dparts=16
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${data}"
    -P "${sample}/cook.cmake"
  DEPENDS gneiss_client_assetc gneiss_assetc "${sample}/cook.cmake" ${inputs} ${metadata}
    "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_dungeon_demo DEPENDS gneiss_client ${outputs})
add_custom_target(gneiss_dungeon_run
  COMMAND gneiss_client --route "${data}" "${entry}"
  DEPENDS gneiss_dungeon_demo USES_TERMINAL VERBATIM)
add_custom_target(gneiss_dungeon_zones
  COMMAND gneiss_client --zones "${data}" "${zone_a}" "${zone_b}"
  DEPENDS gneiss_dungeon_demo USES_TERMINAL VERBATIM)
add_custom_target(gneiss_dungeon_views
  COMMAND gneiss_client --views "${data}" "${zone_a}" "${zone_b}"
  DEPENDS gneiss_dungeon_demo USES_TERMINAL VERBATIM)
add_custom_target(gneiss_dungeon_turnback
  COMMAND gneiss_client --turnback "${data}" "${zone_a}" "${zone_b}"
  DEPENDS gneiss_dungeon_demo USES_TERMINAL VERBATIM)
if(GNEISS_BUILD_TESTS)
  add_custom_target(gneiss_dungeon_test_data ALL DEPENDS ${outputs})
  add_test(NAME gneiss_dungeon_route COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Ddata=${data}" "-Dentry=${entry}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_dungeon.cmake")
  foreach(case IN ITEMS zones instances views)
    set(second "${zone_b}")
    if(case STREQUAL "instances")
      set(second "${zone_a}")
    endif()
    add_test(NAME gneiss_dungeon_${case} COMMAND "${CMAKE_COMMAND}"
      "-Dclient=$<TARGET_FILE:gneiss_client>" "-Ddata=${data}" "-Dentry=${zone_a}"
      "-Dcase=${case}" "-Dsecond=${second}" -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_dungeon.cmake")
  endforeach()
  set_tests_properties(gneiss_dungeon_route gneiss_dungeon_zones gneiss_dungeon_instances gneiss_dungeon_views
    PROPERTIES LABELS "gpu;window;integration" TIMEOUT 120 RESOURCE_LOCK dungeon_window)
endif()
