// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/meta/registry_builder.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <gneiss/resource/audio/clip.h>
#include <gneiss/resource/media/layout.h>
namespace gneiss {
[[nodiscard]] bool register_media(caors::meta::registry_builder& types);
}
