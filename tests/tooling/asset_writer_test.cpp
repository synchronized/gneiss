// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/async_application.hpp"
#include "../support/value_result.hpp"
#include <gneiss/engine/core/base/rid.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/resource/asset_file.hpp>
#include <gneiss/engine/resource/material/material_description.hpp>
#include <gneiss/engine/resource/texture/texture_description.hpp>
#include <gneiss/tooling/import/asset_writer.hpp>
#include <gneiss/tooling/import/gltf_importer.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/scene/world.hpp>
#include <iterator>
#include <string>

#include <string_view>

namespace {

[[nodiscard]] std::string read_file(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

} // namespace

int main() { // NOLINT(bugprone-exception-escape)
  namespace asset_import = gneiss::tooling;
  const auto types = gneiss::create_engine_registry();
  if (!types)
    return 1;
  gneiss::serialization::read_context reader{*types};
  gneiss::serialization::write_context writer{*types};
  const auto source = std::filesystem::path{GNEISS_TEST_GLTF_ROOT} / "static_triangle.gltf";
  const auto imported = gneiss::tooling::inspect_gltf(source);
  if (imported.result != gneiss::tooling::inspect_result::success) {
    return 1;
  }
  const auto root = std::filesystem::temp_directory_path() / "gneiss-asset-writer-test";
  const auto first = root / "first";
  const auto second = root / "second";
  const auto multi = root / "multi";
  std::filesystem::remove_all(root);
  if (!gneiss::tooling::write_assets(*types, imported.data, first).success ||
      !gneiss::tooling::write_assets(*types, imported.data, second).success) {
    return 2;
  }
  constexpr std::array files = {
      "models/mesh-0-primitive-0.gneiss-mesh", "materials/material-0.material.json",
      "textures/image-0.texture.json", "textures/image-0.png", "scenes/scene.scene.json"};
  for (const auto* file : files) {
    if (read_file(first / file) != read_file(second / file) || read_file(first / file).empty()) {
      return 3;
    }
  }
  {
    std::ofstream stale(first / "stale.asset", std::ios::binary);
    stale << "旧导入残留";
  }
  if (!gneiss::tooling::write_assets(*types, imported.data, first).success ||
      std::filesystem::exists(first / "stale.asset")) {
    return 4;
  }
  const auto preserved_scene = read_file(first / "scenes/scene.scene.json");
  auto invalid_data = imported.data;
  invalid_data.nodes[0].mesh_index = invalid_data.meshes.size();
  if (gneiss::tooling::write_assets(*types, invalid_data, first).success ||
      gneiss::tooling::write_assets({}, imported.data, first).success ||
      read_file(first / "scenes/scene.scene.json") != preserved_scene ||
      std::filesystem::exists(root / "first.gneiss-staging") ||
      std::filesystem::exists(root / "first.gneiss-backup")) {
    return 5;
  }
  // 在创建 Application 前验证共享 codec，覆盖字符串转义与纹理用途。
  {
    auto escaped = imported.data;
    escaped.nodes[0].name = "节点\"名称\n测试";
    constexpr std::string_view prefix = "asset://quoted\"/";
    const auto output = root / "escaped";
    if (!asset_import::write_assets(*types, escaped, output, prefix).success)
      return 30;
    auto scene_text = read_file(output / "scenes/scene.scene.json");
    auto scene_data = gneiss::asset_file::deserialize<gneiss::scene_description>(
        reader, std::as_bytes(std::span(scene_text.data(), scene_text.size())));
    if (!scene_data || scene_data->objects.empty() ||
        scene_data->objects[0].name != escaped.nodes[0].name ||
        !scene_data->objects[0].components.get<gneiss::mesh_component_description>())
      return 31;
    auto text = read_file(output / "textures/image-0.texture.json");
    const auto* begin = reinterpret_cast<const std::byte*>(text.data());
    auto texture = gneiss::asset_file::deserialize<gneiss::texture_description>(
        reader, std::span{begin, text.size()});
    if (!texture || texture->uri != std::string(prefix) + "textures/image-0.png")
      return 32;
    texture->usage = gneiss::texture_usage::normal;
    if (gneiss::asset_file::serialize_bytes(writer, *texture))
      return 33;
    texture->color_space = gneiss::texture_color_space::linear;
    auto encoded = gneiss::asset_file::serialize_bytes(writer, *texture);
    if (!encoded)
      return 34;
    auto decoded = gneiss::asset_file::deserialize<gneiss::texture_description>(reader, *encoded);
    if (!decoded || decoded->usage != gneiss::texture_usage::normal)
      return 35;
    for (
        const std::string_view invalid :
        {R"({"format":"gneiss.texture","version":2,"source":"asset://x","color_space":1,"usage":"default"})",
         R"({"format":"gneiss.texture","version":2,"source":"asset://x","color_space":"unknown","usage":"default"})",
         R"({"format":"gneiss.texture","version":2,"source":"asset://x","color_space":"srgb"})",
         R"({"format":"gneiss.texture","version":2,"source":"asset://x","color_space":"srgb","usage":"unknown"})"}) {
      const auto bytes = std::as_bytes(std::span(invalid.data(), invalid.size()));
      if (gneiss::asset_file::deserialize<gneiss::texture_description>(reader, bytes))
        return 36;
    }
    texture->usage = static_cast<gneiss::texture_usage>(99);
    if (gneiss::asset_file::serialize_bytes(writer, *texture))
      return 37;
  }
  if (gneiss::meta::is_frozen())
    return 38;
  const auto asset_root = first.generic_string();
  gneiss::app::configuration description;
  description.executor = &gneiss::test_support::application_tasks();
  description.asset_root = asset_root;
  std::shared_ptr<gneiss::app::application> application;
  auto world = gneiss::create_native(*types);
  if (!world)
    return 8;
  gneiss::scene_instance scene = {};
  constexpr std::string_view scene_uri = "asset://scenes/scene.scene.json";
  if (gneiss::test_support::assign_value(gneiss::app::application::create(description, *types),
                                         application) != gneiss::error::success ||
      gneiss::test_support::load_scene(*application, **world, scene_uri, &scene) !=
          gneiss::error::success ||
      (*world)->entity_count() != 1U) {
    return 6;
  }
  scene.unload();
  application->request_exit();
  if (scene.is_valid() || (*world)->entity_count() != 0U || application->run().failed())
    return 6;

  auto multi_data = imported.data;
  auto second_primitive = multi_data.meshes[0].primitives[0];
  second_primitive.material_index.reset();
  multi_data.meshes[0].primitives.push_back(std::move(second_primitive));
  if (!gneiss::tooling::write_assets(*types, multi_data, multi).success ||
      !std::filesystem::exists(multi / "models/mesh-0-primitive-1.gneiss-mesh") ||
      !std::filesystem::exists(multi / "materials/default.material.json")) {
    return 7;
  }
  const auto multi_asset_root = multi.generic_string();
  description.asset_root = multi_asset_root;
  application.reset();
  scene = gneiss::scene_instance{};
  if (gneiss::test_support::assign_value(gneiss::app::application::create(description, *types),
                                         application) != gneiss::error::success ||
      gneiss::test_support::load_scene(*application, **world, scene_uri, &scene) !=
          gneiss::error::success ||
      (*world)->entity_count() != 3U) {
    return 8;
  }
  scene.unload();
  application->request_exit();
  if (scene.is_valid() || (*world)->entity_count() != 0U || application->run().failed())
    return 8;
  const auto pbr = gneiss::tooling::inspect_gltf(std::filesystem::path{GNEISS_TEST_GLTF_ROOT} /
                                                 "pbr_triangle.gltf");
  const auto pbr_output = root / "pbr";
  if (pbr.result != gneiss::tooling::inspect_result::success ||
      pbr.data.materials[0].texture_indices() !=
          std::array<std::optional<std::size_t>, 5>{0U, 0U, 0U, 0U, 0U} ||
      pbr.data.materials[0].normal_scale != -0.5F ||
      pbr.data.materials[0].occlusion_strength != 0.25F ||
      pbr.data.materials[0].emissive != std::array<float, 3>{0.1F, 0.2F, 0.3F} ||
      !gneiss::tooling::write_assets(*types, pbr.data, pbr_output).success) {
    return 9;
  }
  const auto color_image = read_file(pbr_output / "textures/image-0.png");
  const auto normal_text = read_file(pbr_output / "textures/image-0-normal.texture.json");
  const auto* normal_begin = reinterpret_cast<const std::byte*>(normal_text.data());
  const auto normal = gneiss::asset_file::deserialize<gneiss::texture_description>(
      reader, std::span{normal_begin, normal_text.size()});
  if (color_image.empty() || read_file(pbr_output / "textures/image-0-linear.png") != color_image ||
      read_file(pbr_output / "textures/image-0-normal.png") != color_image ||
      read_file(pbr_output / "textures/image-0.texture.json").find("srgb") == std::string::npos ||
      read_file(pbr_output / "textures/image-0-linear.texture.json").find("linear") ==
          std::string::npos ||
      !normal || normal->usage != gneiss::texture_usage::normal) {
    return 10;
  }
  const auto material_file = read_file(pbr_output / "materials/material-0.material.json");
  auto decoded_material = gneiss::asset_file::deserialize<gneiss::material_description>(
      reader, std::as_bytes(std::span{material_file.data(), material_file.size()}));
  if (!decoded_material ||
      decoded_material->texture_uris[1].find("image-0-linear.texture.json") == std::string::npos ||
      decoded_material->texture_uris[2].find("image-0-normal.texture.json") == std::string::npos ||
      decoded_material->texture_uris[3].empty() || decoded_material->texture_uris[4].empty() ||
      decoded_material->parameters.normal_scale != -0.5F ||
      decoded_material->parameters.occlusion_strength != 0.25F)
    return 11;
  std::filesystem::remove_all(root);
  return 0;
}
