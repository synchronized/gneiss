# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(sample "${CMAKE_CURRENT_SOURCE_DIR}/../crystals")
set(data "${gneiss_BINARY_DIR}/runtime/client/$<CONFIG>/dungeon")
set(entry "67235907-f36f-4120-927f-265fdb7bacf5")
set(inputs "${CMAKE_CURRENT_SOURCE_DIR}/assets/dungeon.glb"
  "${sample}/assets/textured.json" "${sample}/assets/textured.slang" "${sample}/assets/azure.ppm")
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
set(outputs "${data}/assets.gnms" "${data}/part-0.gnpk" "${data}/manifest.txt")
add_custom_command(OUTPUT ${outputs}
  COMMAND "${CMAKE_COMMAND}" "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>"
    "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Dinputs=${inputs}" -Dcount=32
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${data}"
    -P "${sample}/cook.cmake"
  DEPENDS gneiss_client_assetc gneiss_assetc "${sample}/cook.cmake" ${inputs} ${metadata}
    "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_dungeon_demo DEPENDS gneiss_client ${outputs})
add_custom_target(gneiss_dungeon_run
  COMMAND gneiss_client --route "${data}" "${entry}"
  DEPENDS gneiss_dungeon_demo USES_TERMINAL VERBATIM)
if(GNEISS_BUILD_TESTS)
  add_custom_target(gneiss_dungeon_test_data ALL DEPENDS ${outputs})
  add_test(NAME gneiss_dungeon_route COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Ddata=${data}" "-Dentry=${entry}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_dungeon.cmake")
  set_tests_properties(gneiss_dungeon_route PROPERTIES LABELS "gpu;window;integration" TIMEOUT 120)
endif()
