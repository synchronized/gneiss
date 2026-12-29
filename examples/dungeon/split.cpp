// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "cook.h"
#include "media_import.h"
#include <caors/serialization/json.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace gneiss;
namespace tools = asset::tools;

std::string read_file(const char* path) {
  std::ifstream file(std::filesystem::path(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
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
  if (argc != 7)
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
      !write_zone(prefab->objects, "ZoneA", argv[3], argv[4]) ||
      !write_zone(prefab->objects, "ZoneB", argv[5], argv[6])) {
    std::cerr << "地牢分区结构或输出无效\n";
    return 1;
  }
}
