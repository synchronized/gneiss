// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <gneiss/resource/scene/scene_record.h>
#include <iostream>
#include <type_traits>

namespace {
using namespace gneiss;
struct other {};
static_assert(!std::is_convertible_v<asset::ref<other>, asset::ref<mesh>>);
static_assert(!std::is_convertible_v<caors::guid, asset::ref<mesh>>);
static_assert(sizeof(asset::ref<mesh>) == sizeof(caors::guid));
static_assert(asset::ref<mesh>{}.empty());
namespace ser = caors::serialization;
constexpr auto unresolved = caors::guid::literal("898e3044-d439-433c-b029-a89356b1549b");
bool check_scan(const ser::plan& plan, ser::reader_node input) {
  auto hits = plan.scan_references(input);
  if (!hits || hits->size() != 1)
    return false;
  const auto& hit = hits->front();
  return hit.id == unresolved && hit.domain == caors::type_id_of<asset::domain>() &&
         hit.target_type == caors::type_id_of<mesh>() && hit.path.size() == 1 &&
         hit.path.front() == "geometry" && hit.locate(input) &&
         !plan.scan_references(input, {.max_nodes = 1});
}

bool check_record(const reflection_generation& current) {
  auto root = current.plans.find(current.registry.resolve<scene_record>());
  if (!root)
    return false;
  const scene_record source{7, asset::ref<mesh>{unresolved}};
  auto text = ser::json::encode(*root, source);
  auto bytes = ser::messagepack::encode(*root, source);
  if (!text || !bytes)
    return false;
  auto from_text = read_scene(current, std::string_view{*text});
  auto from_bytes = read_scene(current, bytes->view());
  if (!from_text || !from_bytes || from_text->geometry != reference_state::unresolved ||
      from_bytes->record.geometry.id() != unresolved ||
      from_bytes->geometry != reference_state::unresolved ||
      read_scene(current, R"({"revision":1,"unknown":2})") ||
      read_scene(current, bytes->view().first(bytes->view().size() - 1)))
    return false;
  scene_record a{}, b{};
  if (!ser::json::restore_into(*root, a, *text) ||
      !ser::messagepack::restore_into(*root, b, bytes->view()) || a.revision != 7 ||
      b.revision != 7 || a.geometry.id() != unresolved || b.geometry.id() != unresolved)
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
  auto binary_empty = ser::messagepack::encode(*root, scene_record{8, {}});
  if (!binary_empty)
    return false;
  auto nil = read_scene(current, binary_empty->view());
  if (!nil || !nil->record.geometry.empty() || nil->geometry != reference_state::empty ||
      read_scene(current, R"({"revision":8,"geometry":"invalid"})") ||
      read_scene(current, R"({"revision":"invalid"})"))
    return false;
  auto missing = read_scene(current, R"({"revision":8})");
  auto cleared = read_scene(current, std::string_view{*empty_text});
  return missing && missing->geometry == reference_state::missing && cleared &&
         cleared->geometry == reference_state::empty && !read_scene(current, "{}");
}
} // namespace

int main() {
  auto active = gneiss::build_generation();
  if (!active) {
    std::cerr << "无法构建场景注册代\n";
    return 1;
  }
  auto operation = active;
  std::weak_ptr<const gneiss::reflection_generation> old = active;
  if (auto candidate =
          gneiss::build_generation([](caors::meta::registry_builder&) { return false; }))
    active = std::move(candidate);
  if (active != operation || !check_record(*active)) {
    std::cerr << "项目注册失败时旧代失效或数据检查失败\n";
    return 2;
  }
  active = gneiss::build_generation();
  if (!active || active->plans.find(operation->registry.resolve<scene_record>()) ||
      !check_record(*operation))
    return 3;
  operation.reset();
  if (!old.expired() || !check_record(*active))
    return 4;
  return 0;
}
