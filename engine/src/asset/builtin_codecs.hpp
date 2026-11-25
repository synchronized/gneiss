// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/asset/builtin_loaders.hpp>
namespace gneiss::asset::detail {
async::task<result<meta::any>> load_texture(load_context);
error register_material_source(const meta::registry_ref&);
}
