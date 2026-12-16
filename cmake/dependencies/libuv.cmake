# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

function(gneiss_native_io)
  caors_declare_dependency(libuv DEFAULTS VERSION 1.52.1 VERSION_RANGE "1.52.1...<2"
    URL "https://dist.libuv.org/dist/v1.52.1/libuv-v1.52.1.tar.gz"
    SHA256 "66d511b9e6e334c0e62279eb234fbfb2b3110b1479c09b95b44c7afca8cff9e7")
  caors_resolve_dependency(libuv PREFIX selected VERSION_RANGE "1.52.1...<2")
  if(NOT TARGET uv_a)
    caors_add_dependency(libuv OPTIONS LIBUV_BUILD_SHARED OFF LIBUV_BUILD_TESTS OFF LIBUV_BUILD_BENCH OFF)
  endif()
  target_sources(gneiss_io PRIVATE src/infrastructure/io/native.cpp)
  target_link_libraries(gneiss_io PRIVATE uv_a)
  target_compile_definitions(gneiss_io PRIVATE NOMINMAX)
  target_compile_definitions(gneiss_io PUBLIC GNEISS_NATIVE_IO=1)
endfunction()
