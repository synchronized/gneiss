// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "cook.h"
#include "media_import.h"
#include <algorithm>
#include <array>
#include <bit>
#include <caors/serialization/json.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <iomanip>
#include <iostream>

namespace {
using namespace gneiss;
namespace tools = asset::tools;

std::string read_file(const char* path) {
  std::ifstream file(std::filesystem::path(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

// 此样本的楼梯装饰条位于两侧，按原始模型的三个横向截面识别。
// 沿用 OBJ 多级导入，让完整场景仍使用未改动的 GLB。
bool write_stairs(const tools::imported<mesh>& input, caors::guid id, std::filesystem::path path) {
  if (input.chunks.size() != 2 || input.chunks[0].usage != asset::semantic::positions_uv0_normal)
    return false;
  const auto vertices = input.chunks[0].bytes.view();
  const auto indices = input.chunks[1].bytes.view();
  if (vertices.size() != 32ull * input.descriptor.vertices ||
      indices.size() != 4ull * input.descriptor.indices || indices.size() % 12)
    return false;
  auto word = [](auto bytes, std::size_t offset) {
    std::uint32_t value{};
    for (unsigned i = 0; i < 4; ++i)
      value |= std::to_integer<std::uint32_t>(bytes[offset + i]) << (8 * i);
    return value;
  };
  std::ofstream obj(path, std::ios::binary);
  obj << std::setprecision(9);
  std::vector<bool> trim;
  for (std::size_t i = 0; i < vertices.size(); i += 32) {
    auto v = [&](unsigned j) { return std::bit_cast<float>(word(vertices, i + 4 * j)); };
    obj << "v " << v(0) << ' ' << v(1) << ' ' << v(2) << "\nvt " << v(3) << ' ' << 1.0 - v(4)
        << "\nvn " << v(5) << ' ' << v(6) << ' ' << v(7) << '\n';
    float x = std::abs(v(0));
    constexpr std::array planes{2.24f, 2.27f, 2.33f};
    trim.push_back(std::ranges::any_of(planes, [x](float p) { return std::abs(x - p) < 0.009f; }));
  }
  std::size_t coarse{};
  for (unsigned level : {0u, 1u}) {
    obj << "g lod" << level << '\n';
    for (std::size_t i = 0; i < indices.size(); i += 12) {
      std::array face{word(indices, i), word(indices, i + 4), word(indices, i + 8)};
      if (std::ranges::any_of(face, [&](auto j) { return j >= trim.size(); }))
        return false;
      if (level && std::ranges::all_of(face, [&](auto j) { return bool(trim[j]); }))
        continue;
      coarse += level;
      obj << "f";
      for (auto j : face)
        obj << ' ' << j + 1 << '/' << j + 1 << '/' << j + 1;
      obj << '\n';
    }
  }
  obj.close();
  path += ".meta";
  std::ofstream meta(path, std::ios::binary);
  meta << "GNMETA1 " << caors::guid::v5(id, "source").string() << " 1\n+ mesh " << id.string()
       << "\n";
  meta.close();
  return obj && meta && coarse == 144 && indices.size() / 12 == 358;
}

bool add_lods(const reflection_generation& generation, scene::graph& graph,
              const tools::media_outputs& group, const char* output) {
  auto plan = generation.plan<mesh_renderer_description>();
  if (!plan)
    return false;
  for (auto& node : graph) {
    if (node.name != "Bstairs")
      continue;
    for (auto& part : node.components) {
      if (part.type != mesh_renderer_description::component_type)
        continue;
      mesh_renderer_description desc{};
      if (!plan->restore_into(caors::meta::make_any_ref(plan->root_type(), desc), part.data))
        return false;
      auto source = group.meshes.find(desc.geometry.id());
      auto id = caors::guid::v5(desc.geometry.id(), "dungeon-lods");
      if (source == group.meshes.end() || !write_stairs(source->second, id, output))
        return false;
      desc.geometry = asset::ref<mesh>{id};
      auto captured = plan->capture(caors::meta::make_any_ref(plan->root_type(), desc));
      if (!captured)
        return false;
      part.data = std::move(*captured);
      return true;
    }
  }
  return false;
}

// 保留共同的根变换与作者地址，两个分区只引用原 GLB 中的资产。
bool write_zone(const scene::graph& graph, std::string_view name, const char* output,
                const char* id) {
  auto asset_id = caors::guid::parse(id);
  if (!asset_id || !*asset_id)
    return false;
  scene::prefab_asset zone;
  for (const auto& item : graph)
    if (!item.parent || item.name == name)
      zone.objects.push_back(item);
  if (zone.objects.size() != 2 || zone.objects.front().parent ||
      zone.objects.back().parent != zone.objects.front().address)
    return false;
  auto root = zone.objects.back().address;
  zone.objects.back().order = 0;
  for (const auto& item : graph)
    if (item.parent == root)
      zone.objects.push_back(item);
  if (zone.objects.size() != 25)
    return false;
  auto source = caors::guid::v5(*asset_id, "source");
  auto encoded = tools::prefab_source(source, *asset_id, std::move(zone));
  if (!encoded)
    return false;
  auto path = std::filesystem::path(output);
  std::ofstream json(path, std::ios::binary);
  path += ".meta";
  std::ofstream meta(path, std::ios::binary);
  json << encoded->json;
  meta << "GNMETA1 " << source.string() << " 1\n+ prefab " << asset_id->string() << "\n";
  json.close();
  meta.close();
  return json && meta;
}
}

int main(int argc, char** argv) {
  if (argc != 8)
    return 2;
  auto ids = tools::parse_identities(read_file(argv[2]));
  if (!ids)
    return 1;
  auto group = tools::import_glb(read_file(argv[1]), *ids);
  auto generation = build_generation();
  if (!group || (*group)->metadata != *ids || (*group)->prefabs.size() != 1 || !generation)
    return 1;
  auto plan = generation->plan<scene::prefab_asset>();
  auto value = caors::serialization::json::decode((*group)->prefabs.begin()->second);
  if (!plan || !value)
    return 1;
  auto restored = plan->construct(*value);
  auto* prefab = restored ? restored->try_cast<scene::prefab_asset>() : nullptr;
  if (!prefab || prefab->objects.size() != 49 ||
      !add_lods(*generation, prefab->objects, **group, argv[7]) ||
      !write_zone(prefab->objects, "ZoneA", argv[3], argv[4]) ||
      !write_zone(prefab->objects, "ZoneB", argv[5], argv[6])) {
    std::cerr << "地牢分区结构或输出无效\n";
    return 1;
  }
}
