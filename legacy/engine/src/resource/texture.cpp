// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/resource/texture.hpp>
#include "resource/texture/detail/texture_resource_access.hpp"

namespace gneiss {
texture::texture(rid value) noexcept : asset_object(runtime_type_of<texture>()), rid_(value) {}
texture::~texture() = default;
rid resource_handle(const ref<const texture>& value) noexcept {
  return value ? detail::texture_resource_access::handle(*value) : null_rid;
}
} // namespace gneiss
