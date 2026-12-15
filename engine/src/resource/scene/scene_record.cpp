// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "resource/scene/scene_record.hpp"
#include <caors/meta/cap/identity_reference/model.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <utility>

namespace gneiss {
namespace ser = caors::serialization;
namespace meta = caors::meta;
namespace {
template <class T> struct asset_binding {
  static constexpr bool enabled = true;
  using domain_type = asset::domain;
  using target_type = T;
  using value_type = asset::ref<T>;
  static caors::guid read(const asset::ref<T>& ref) { return ref.id(); }
  static bool write(asset::ref<T>& ref, caors::guid id) {
    ref = asset::ref<T>{id};
    return true;
  }
};

std::optional<decoded_scene> decode(const ser::plan& plan, ser::reader_node root) {
  const auto count = root.size();
  if (!count || !root.find("revision"))
    return {};
  const bool has_geometry = bool(root.find("geometry"));
  if (*count != (has_geometry ? 2u : 1u))
    return {};
  auto hits = plan.scan_references(root);
  if (!hits || hits->size() > 1)
    return {};
  scene_record record{};
  // 在同一个只读输入上完成扫描、定位和恢复，避免二次解析。
  if (!plan.restore_into(meta::make_any_ref(plan.root_type(), record), root))
    return {};
  if (!hits->empty()) {
    const auto& ref = hits->front();
    if (!has_geometry || ref.domain != caors::type_id_of<asset::domain>() ||
        ref.target_type != caors::type_id_of<mesh>() || ref.id != record.geometry.id() ||
        !ref.locate(root))
      return {};
    return decoded_scene{record, reference_state::unresolved};
  }
  if (!record.geometry.empty())
    return {};
  return decoded_scene{record, has_geometry ? reference_state::empty : reference_state::missing};
}
} // namespace

std::optional<decoded_scene> read_scene(const reflection_generation& current,
                                        std::string_view text) {
  auto plan = current.scene_plan();
  if (!plan)
    return {};
  auto reader = ser::json::open_reader(*plan, text);
  if (!reader)
    return {};
  return decode(*plan, (*reader)->root());
}

std::optional<decoded_scene> read_scene(const reflection_generation& current,
                                        std::span<const std::byte> bytes) {
  auto plan = current.scene_plan();
  if (!plan)
    return {};
  auto reader = ser::messagepack::open_reader(*plan, bytes);
  if (!reader)
    return {};
  return decode(*plan, (*reader)->root());
}

generation_ptr build_generation(register_project extend) {
  meta::registry_builder types;
  using contract = meta::cap::identity_reference;
  if (types
          .type<asset::ref<mesh>>(
              caors::stable_type_id::literal("bc271deb-9444-4683-857a-8313deeed4be"))
          .capability<contract>(meta::cap::model<contract, asset_binding<mesh>>::make())
          .commit()
          .failed()) {
    return {};
  }
  if (types
          .type<scene_record>(
              caors::stable_type_id::literal("b46a50da-fbd7-46a2-8f3c-3a327e0f1705"))
          .property<&scene_record::revision>("revision")(ser::field{.required = true})
          .property<&scene_record::geometry>("geometry")(ser::field{})
          .metadata(ser::record{})
          .commit()
          .failed()) {
    return {};
  }
  if (extend && !extend(types))
    return {};
  auto registry = types.build();
  if (!registry)
    return {};
  ser::plan_set_builder builder{*registry};
  if (builder
          .add_root<scene_record>(ser::plan_operation::capture | ser::plan_operation::restore_into)
          .failed())
    return {};
  auto plans = builder.build();
  if (!plans)
    return {};
  auto root = plans->find(registry->resolve<scene_record>());
  if (!root)
    return {};
  auto schema = root->export_schema();
  if (!schema)
    return {};
  return std::make_shared<const reflection_generation>(std::move(*registry), std::move(*plans),
                                                       std::move(*schema));
}

} // namespace gneiss
