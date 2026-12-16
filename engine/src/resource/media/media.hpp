// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/reflection/generation.hpp"
#include <caors/meta/registry_builder.h>
#include <gneiss/resource/audio/clip.hpp>
#include <gneiss/resource/media/layout.hpp>
namespace gneiss {
[[nodiscard]] bool register_media(caors::meta::registry_builder& types);
}
