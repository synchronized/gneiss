// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_SCENE_RECORD_HPP_
#define GNEISS_SCENE_RECORD_HPP_

#include <caors/meta/registry_builder.h>
#include <caors/serialization/plan_set.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <gneiss/resource/media/media.h>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace gneiss {
using scene_format = asset::encoding;
struct scene_record {
  int revision{};
  asset::ref<mesh> geometry;
};

using register_project = bool (*)(caors::meta::registry_builder&);
[[nodiscard]] generation_ptr build_generation(register_project extend = nullptr,
                                              register_project runtime = nullptr);

enum class reference_state { missing, empty, unresolved };
struct decoded_scene {
  scene_record record;
  reference_state geometry;
};

// 本运行时配置拒绝未知字段，不回写作者文档。结果不借用输入或触发加载。
[[nodiscard]] std::optional<decoded_scene> read_scene(const reflection_generation&,
                                                      std::string_view json);
[[nodiscard]] std::optional<decoded_scene> read_scene(const reflection_generation&,
                                                      std::span<const std::byte> bytes);
} // namespace gneiss
#endif
