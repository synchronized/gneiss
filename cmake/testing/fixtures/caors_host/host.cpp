// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/memory/default_resource.h>
#include <caors/version.h>
#include <gneiss/resource/scene/scene_record.h>

#ifdef PROBE_PLUGIN
extern "C" const void* plugin_resource() noexcept;
#endif

int main() {
  static_assert(caors::k_version.major == 0 && caors::k_version.minor == 16);
  if (caors::get_version() != caors::k_version || !gneiss::build_generation())
    return 1;
#ifdef PROBE_PLUGIN
  if (plugin_resource() != &caors::default_resource())
    return 2;
#endif
  return 0;
}
