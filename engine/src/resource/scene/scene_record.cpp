// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/integration/math_type_declaration.h>
#include <caors/meta/cap/identity_reference/model.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <gneiss/resource/media/material.h>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/physics/material_io.h>
#include <gneiss/resource/scene/graph.h>
#include <gneiss/resource/scene/scene_record.h>
#include <utility>
#include <vector>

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
  auto plan = current.plan<scene_record>();
  if (!plan)
    return {};
  auto reader = ser::json::open_reader(*plan, text);
  if (!reader)
    return {};
  return decode(*plan, (*reader)->root());
}

std::optional<decoded_scene> read_scene(const reflection_generation& current,
                                        std::span<const std::byte> bytes) {
  auto plan = current.plan<scene_record>();
  if (!plan)
    return {};
  auto reader = ser::messagepack::open_reader(*plan, bytes);
  if (!reader)
    return {};
  return decode(*plan, (*reader)->root());
}

namespace {
std::optional<scene_record> build_scene(const reflection_generation& generation,
                                        std::span<const std::byte> bytes, scene_format format) {
  if (bytes.empty())
    return {};
  auto decoded =
      format == scene_format::messagepack
          ? read_scene(generation, bytes)
          : read_scene(generation,
                       std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  if (!decoded)
    return {};
  return decoded->record;
}
}
generation_ptr build_generation(register_project extend, register_project runtime) {
  meta::registry_builder types;
  if (types
          .type<asset::domain>(
              caors::stable_type_id::literal("8053b04e-d0cf-482e-87cd-b8719644b6ad"))
          .commit()
          .failed())
    return {};
  using contract = meta::cap::identity_reference;
  auto reference = [&]<class T>(caors::stable_type_id id) {
    return !types.type<asset::ref<T>>(id)
                .template capability<contract>(meta::cap::model<contract, asset_binding<T>>::make())
                .commit()
                .failed();
  };
  if (!reference.operator()<mesh>(
          caors::stable_type_id::literal("bc271deb-9444-4683-857a-8313deeed4be")) ||
      !reference.operator()<material>(
          caors::stable_type_id::literal("4e138ee6-aeca-47f4-952d-c611e08803d0")) ||
      !reference.operator()<texture>(
          caors::stable_type_id::literal("fd235c47-02ec-4cd0-a133-31a6359ac13c")))
    return {};
  if (types
          .type<scene_record>(
              caors::stable_type_id::literal("b46a50da-fbd7-46a2-8f3c-3a327e0f1705"))
          .property<&scene_record::revision>("revision")(ser::field{.required = true})
          .property<&scene_record::geometry>("geometry")(ser::field{})
          .capability<asset::loader>({asset::loader_ops::reflected<scene_record, build_scene>()})
          .metadata(ser::record{})
          .commit()
          .failed()) {
    return {};
  }
  using mesh_data = mesh_renderer_description;
  if (types.type<mesh_data>(mesh_data::schema)
          .property<&mesh_data::geometry>("geometry")(ser::field{.required = true})
          .property<&mesh_data::surface>("surface")(ser::field{.required = true})
          .property<&mesh_data::additional_surfaces>("additional_surfaces")(ser::field{})
          .metadata(ser::record{})
          .commit()
          .failed())
    return {};
  if (!scene::register_graphs(types) || !register_material(types) || !register_media(types))
    return {};
  if (!(runtime ? runtime(types) : scene::register_transforms(types)))
    return {};
  if (extend && !extend(types))
    return {};
  auto registry = types.build();
  if (!registry)
    return {};
  ser::plan_set_builder builder{*registry};
  // 从冻结注册表收集引擎与项目的加载器，同一份根列表用于生成计划和校验目录。
  const auto operations = ser::plan_operation::capture | ser::plan_operation::restore_into;
  std::vector<caors::stable_type_id> roots;
  for (auto type : registry->types()) {
    auto loader = type.capability<asset::loader>();
    if (!loader.valid())
      continue;
    auto requested =
        loader.operations().is_document() ? ser::plan_operation::construct : operations;
    if (builder.add_root(type, requested).failed())
      return {};
    roots.push_back(type.stable_id());
  }
  auto components = ecs::component_catalog::derive(*registry, builder);
  if (!components)
    return {};
  if (!runtime && (builder.add_root<caors::transform>(operations).failed() ||
                   builder.add_root<mesh_data>(operations).failed()))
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
  decltype(reflection_generation::description_schemas) descriptions;
  auto collect = [&](meta::type description) {
    auto id = description.stable_id();
    if (descriptions.contains(id))
      return true;
    auto plan = plans->find(description);
    if (!plan)
      return false;
    auto snapshot = plan->export_schema();
    return snapshot && descriptions.emplace(id, *snapshot).second;
  };
  for (const auto& entry : components->entries())
    if (entry.ops.persistent() && !collect(entry.description))
      return {};
  // 离线工具不装配 ECS 适配器，仍须能保存和迁移变换与网格描述。
  if (!runtime &&
      (!collect(registry->resolve<caors::transform>()) || !collect(registry->resolve<mesh_data>())))
    return {};
  auto loaders = asset::catalog::build(*registry, *plans, roots);
  if (!loaders)
    return {};
  return std::make_shared<const reflection_generation>(std::move(*registry), std::move(*plans),
                                                       std::move(*schema), std::move(descriptions),
                                                       std::move(*loaders), std::move(*components));
}

} // namespace gneiss
