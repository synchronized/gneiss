// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/meta/cap/identity_reference/model.h>
#include <caors/meta/registry_builder.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <caors/serialization/plan_set.h>

#include <iostream>
#include <memory>
#include <utility>

namespace {
namespace ser = caors::serialization;
namespace meta = caors::meta;
struct asset_domain {};
struct mesh {};
struct mesh_ref {
  caors::guid id{};
};
struct mesh_binding {
  static constexpr bool enabled = true;
  using domain_type = asset_domain;
  using target_type = mesh;
  using value_type = mesh_ref;
  static caors::guid read(const mesh_ref& ref) { return ref.id; }
  static bool write(mesh_ref& ref, caors::guid id) {
    ref.id = id;
    return true;
  }
};

struct scene_record {
  int revision{};
  mesh_ref geometry;
};

// 最小场景根。计划借用注册代，异步操作只能持有完整代。
struct generation {
  meta::registry_ref registry;
  ser::plan_set_ref plans;
  ser::data_schema schema;
};
using owner = std::shared_ptr<const generation>;

owner build_generation(bool register_reference) {
  meta::registry_builder types;
  using contract = meta::cap::identity_reference;
  if (register_reference &&
      types.type<mesh_ref>(caors::stable_type_id::literal("bc271deb-9444-4683-857a-8313deeed4be"))
          .capability<contract>(meta::cap::model<contract, mesh_binding>::make())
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
  return std::make_shared<const generation>(std::move(*registry), std::move(*plans),
                                            std::move(*schema));
}

constexpr auto unresolved = caors::guid::literal("898e3044-d439-433c-b029-a89356b1549b");
bool check_scan(const ser::plan& plan, ser::reader_node input) {
  auto hits = plan.scan_references(input);
  if (!hits || hits->size() != 1)
    return false;
  const auto& hit = hits->front();
  return hit.id == unresolved && hit.domain == caors::type_id_of<asset_domain>() &&
         hit.path.size() == 1 && hit.path.front() == "geometry" && hit.locate(input) &&
         !plan.scan_references(input, {.max_nodes = 1});
}

bool check_record(const generation& current) {
  auto root = current.plans.find(current.registry.resolve<scene_record>());
  if (!root)
    return false;
  const scene_record source{7, {unresolved}};
  auto text = ser::json::encode(*root, source);
  auto bytes = ser::messagepack::encode(*root, source);
  if (!text || !bytes)
    return false;
  scene_record a{}, b{};
  if (!ser::json::restore_into(*root, a, *text) ||
      !ser::messagepack::restore_into(*root, b, bytes->view()) || a.revision != 7 ||
      b.revision != 7 || a.geometry.id != unresolved || b.geometry.id != unresolved)
    return false;
  auto json = ser::json::open_reader(*root, *text);
  auto binary = ser::messagepack::open_reader(*root, bytes->view());
  if (!json || !binary || !check_scan(*root, (*json)->root()) ||
      !check_scan(*root, (*binary)->root()))
    return false;

  // 缺字段与显式空引用均不产生依赖，但作者文档必须能区分两种输入。
  auto absent = ser::json::open_reader(*root, R"({"revision":8})");
  auto empty_text = ser::json::encode(*root, scene_record{8, {}});
  if (!absent || !empty_text)
    return false;
  auto empty = ser::json::open_reader(*root, *empty_text);
  if (!empty || (*absent)->root().find("geometry") || !(*empty)->root().find("geometry"))
    return false;
  for (auto input : {(*absent)->root(), (*empty)->root()}) {
    auto hits = root->scan_references(input);
    if (!hits || !hits->empty())
      return false;
  }
  return !ser::json::restore_into(*root, a, "{}");
}
} // namespace

int main() {
  auto active = build_generation(true);
  if (!active) {
    std::cerr << "无法构建场景注册代\n";
    return 1;
  }
  auto operation = active;
  std::weak_ptr<const generation> old = active;
  if (auto candidate = build_generation(false))
    active = std::move(candidate);
  if (active != operation || !check_record(*active)) {
    std::cerr << "缺失引用能力时旧代失效或数据检查失败\n";
    return 2;
  }
  active = build_generation(true);
  if (!active || active->plans.find(operation->registry.resolve<scene_record>()) ||
      !check_record(*operation))
    return 3;
  operation.reset();
  if (!old.expired() || !check_record(*active))
    return 4;
  return 0;
}
