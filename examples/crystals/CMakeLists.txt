# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(sample "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(data "${gneiss_BINARY_DIR}/runtime/client/$<CONFIG>/scene")
set(inputs)
foreach(file IN ITEMS scene.json crystal.obj faceted.glb surface.slang surface.json azure.json amber.json rose.json sky.ppm azure.ppm textured.json textured.slang
    mapped.json mapped.slang albedo.png orm.ppm normal.ppm emission.ppm)
  list(APPEND inputs "${sample}/${file}")
endforeach()
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
add_custom_command(OUTPUT "${data}/assets.gnms" "${data}/part-0.gnpk" "${data}/manifest.txt"
  COMMAND "${CMAKE_COMMAND}" "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>"
    "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Dinputs=${inputs}"
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${data}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cook.cmake"
  DEPENDS gneiss_client_assetc gneiss_assetc cook.cmake ${inputs} ${metadata} "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_client_scene DEPENDS "${data}/assets.gnms" "${data}/part-0.gnpk" "${data}/manifest.txt")
add_custom_target(gneiss_client_demo DEPENDS gneiss_client gneiss_client_scene)
if(GNEISS_BUILD_TESTS)
  add_test(NAME gneiss_project_schema COMMAND "${CMAKE_COMMAND}"
    "-Dexporter=$<TARGET_FILE:gneiss_client_assetc>" "-Dtool=$<TARGET_FILE:gneiss_assetc>"
    "-Dinputs=${inputs}" "-Ddata=${data}" "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_project_schema.cmake")
  set_tests_properties(gneiss_project_schema PROPERTIES LABELS "asset;integration;tools" TIMEOUT 60)
  add_custom_target(gneiss_client_test_data ALL DEPENDS gneiss_client_scene)
  add_test(NAME gneiss_client_present COMMAND gneiss_client --smoke)
  add_test(NAME gneiss_client_prefab COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Dfixtures=$<TARGET_FILE:gneiss_cook_test>"
    "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dsample=${sample}"
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_client_prefab.cmake")
  add_test(NAME gneiss_client_invalid_scene COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Dscene=${data}"
    "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dsample=${sample}"
    "-Dinputs=${inputs}" "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_client_failure.cmake")
  set_tests_properties(gneiss_client_present gneiss_client_prefab gneiss_client_invalid_scene PROPERTIES LABELS "gpu;window;integration"
    TIMEOUT 60)
endif()
