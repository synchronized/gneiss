// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/memory/default_resource.h>

// 仅供宿主验证运行库身份，不移交资源所有权。
extern "C"
#ifdef _WIN32
    __declspec(dllexport)
#endif
    const void* plugin_resource() noexcept {
  return &caors::default_resource();
}
