// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "pipeline.h"
#include <gneiss/infrastructure/asset/artifact.h>
#include <gneiss/resource/physics/material_io.h>
#include <gneiss/resource/scene/resolver.h>
#include <gneiss/resource/scene/scene_record.h>
#include <stop_token>

namespace gneiss::asset::tools {
enum class kind { scene, material, geometry, image, audio, scene_graph, prefab, shader };
struct source_input {
  caors::guid source_id, asset_id;
  std::string json; // 原始源文件字节，图像可含零字节。
  std::vector<dependency> dependencies{};
  kind domain{kind::scene};
};
// 作者文档展开成规范输入，构建指纹随实际合成内容变化。模板源不进入运行依赖表。
[[nodiscard]] caors::result<source_input, scene::diagnostic>
scene_source(caors::guid source, caors::guid asset, const scene::document&,
             const scene::prefab_library&);
[[nodiscard]] caors::result<source_input, scene::diagnostic>
prefab_source(caors::guid source, asset::ref<scene::prefab_asset>, const scene::prefab_library&);
struct import_settings {
  bool require_geometry{};
};
struct compile_settings {
  encoding format{encoding::messagepack};
  bool deflate{};
};
struct target_profile {
  variant id{};
};
struct recipe {
  target_profile target;
  import_settings importer{};
  compile_settings compiler{};
};
struct product {
  caors::stable_type_id type;
  io::bytes loose;
  hashes digests;
  caors::sha256_digest fingerprint;
};
using product_ref = std::shared_ptr<const product>;
struct bundle {
  std::map<key, product_ref> products;
  io::bytes loose_index, packed_index, packed;
  package_descriptor descriptor;
};
struct package_set {
  io::bytes manifest;
  std::vector<io::bytes> files;
};
// 按资产键排序分包，依赖闭包在整个集合上检查。
[[nodiscard]] outcome<package_set> split_packages(const bundle& built, std::size_t per_file);
// 宿主提供的单文件编译器。每个 Cooker 实例固定工具链与验证策略，仅返回双目标验证通过的完整归档。
using shader_compiler = std::function<outcome<io::bytes>(const source_input&)>;
class cooker {
  shader_compiler compile_shader_;
  generation_ptr generation_;
  std::map<caors::sha256_digest, product_ref> cache_;

public:
  explicit cooker(generation_ptr generation, shader_compiler compile_shader = {})
      : compile_shader_(std::move(compile_shader)), generation_(std::move(generation)) {}
  // 同一实例由宿主串行调用。仅完整验证成功后提交新缓存，旧结果独立保活。
  [[nodiscard]] outcome<bundle> cook(std::span<const source_input> inputs, recipe settings,
                                     std::uint64_t revision, std::stop_token stop = {});
  std::size_t collect();
};
}
