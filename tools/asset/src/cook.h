// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "pipeline.h"
#include <gneiss/infrastructure/asset/artifact.h>
#include <gneiss/resource/media/material_io.h>
#include <gneiss/resource/physics/material_io.h>
#include <gneiss/resource/scene/document.h>
#include <gneiss/resource/scene/scene_record.h>
#include <map>
#include <set>
#include <stop_token>

namespace gneiss::asset::tools {
enum class kind {
  scene,
  material,
  geometry,
  image,
  audio,
  scene_graph,
  prefab,
  shader,
  render_template,
  render_material
};
struct media_outputs;
struct source_input {
  caors::guid source_id, asset_id;
  std::string json; // 原始源文件字节，图像可含零字节。
  std::vector<dependency> dependencies{};
  kind domain{kind::scene};
  // 多输出输入共享一次解析得到的只读候选，单文件输入继续使用 json。
  std::shared_ptr<const media_outputs> group{};
  // 离线合成实际访问的作者文档或模板快照，不进入运行依赖。
  std::map<caors::guid, caors::sha256_digest> composition{};
};
// 作者文档展开成规范输入，构建指纹随实际合成内容变化。模板源不进入运行依赖表。
[[nodiscard]] caors::result<source_input, scene::diagnostic>
scene_source(caors::guid source, caors::guid asset, const scene::object_graph&,
             const scene::prefab_library&);
// 允许宿主在展开后核对本批输入的网格等约束，再编码同一份结果。
[[nodiscard]] caors::result<source_input, scene::diagnostic>
scene_source(caors::guid source, caors::guid asset, scene::scene_asset expanded);
[[nodiscard]] caors::result<source_input, scene::diagnostic>
prefab_source(caors::guid source, asset::ref<scene::prefab_asset>, const scene::prefab_library&);
[[nodiscard]] caors::result<source_input, scene::diagnostic>
prefab_source(caors::guid source, caors::guid asset, scene::prefab_asset expanded);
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
// 在缓存查询前重新分析源码。指纹覆盖解析依赖、程序、目标及工具版本。
// 编译闭包仅在缓存未命中时由同一线程同步执行，不得借用已失效的会话。
struct shader_plan {
  caors::sha256_digest fingerprint;
  std::function<outcome<io::bytes>()> compile;
  // 只在模板需要构建时校验其引用的真实目标反射。
  std::function<bool(caors::guid, material_template&)> compile_template{};
};
// 每个程序保留完整请求，不拆散实例中关联的维度。只借用到规划返回。
using feature_values = std::map<caors::guid, std::uint32_t>;
using shader_requests = std::map<std::string, std::set<feature_values>>;
using shader_planner =
    std::function<outcome<shader_plan>(const source_input&, const shader_requests&)>;
class cooker {
  shader_planner plan_shader_;
  generation_ptr generation_;
  // 目标描述和缓存同寿命，不允许跨项目复用已验证的产物。
  scene::manifest project_;
  std::map<caors::sha256_digest, product_ref> cache_;

public:
  explicit cooker(generation_ptr generation, shader_planner plan_shader = {},
                  scene::manifest project = {})
      : plan_shader_(std::move(plan_shader)), generation_(std::move(generation)),
        project_(std::move(project)) {}
  // 同一实例由宿主串行调用。仅完整验证成功后提交新缓存，旧结果独立保活。
  [[nodiscard]] outcome<bundle> cook(std::span<const source_input> inputs, recipe settings,
                                     std::uint64_t revision, std::stop_token stop = {});
  std::size_t collect();
};
}
