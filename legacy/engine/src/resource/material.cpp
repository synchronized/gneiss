// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/resource/material.hpp>
#include "resource/material/detail/material_resource_access.hpp"

#include <utility>

namespace gneiss {
material::material(rid value) noexcept : asset_object(runtime_type_of<material>()), rid_(value) {}
material::~material() = default;
rid resource_handle(const ref<const material>& value) noexcept {
  return value ? detail::material_resource_access::handle(*value) : null_rid;
}
} // namespace gneiss
