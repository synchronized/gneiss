// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/resource/media/material_io.h>
#include <gneiss/resource/media/media.h>
namespace gneiss::asset {

/// 在项目控制域的 World 任务中按同一快照读取程序库，项目须存活至任务排空。
/// 返回块独立保活归档字节，错误透传自描述符加载或块读取。
inline chunk_task load_shader_archive(manager& assets, ref<shader_archive> id,
                                      variant profile = 0) {
  auto version = co_await assets.load_async(id, profile);
  if (!version)
    co_return caors::unexpected{version.error()};
  co_return co_await assets.read_chunk_async(*version, 1);
}

/// 材质和有效纹理均来自同一固定依赖链，程序库按 shader 快照读取块 1。
struct material_residency {
  snapshot<material> instance;
  snapshot<material_template> definition;
  std::map<caors::guid, snapshot<shader_archive>> shaders;
  /// 以参数 GUID 索引最终选中的纹理快照，像素按需读取。
  std::map<caors::guid, snapshot<texture>> textures;
  /// 从固定快照取显式覆盖或模板默认值。未知参数返回空，结果独立持有。
  [[nodiscard]] std::optional<material_value> value(caors::guid id) const {
    if (!instance || !definition)
      return {};
    auto it = instance->overrides.find(id);
    if (it != instance->overrides.end())
      return it->second;
    for (auto& p : definition->parameters)
      if (p.id == id)
        return p.initial;
    return {};
  }
};
/// 只从给定快照取得固定依赖，不查询最新版本。结果独立保活整组快照，空快照返回 invalid。
inline result<material_residency> resolve_material(const snapshot<material>& item) {
  if (!item)
    return caors::unexpected{error::invalid};
  auto profile = item.profile();
  auto base = item.pinned_dependency(item->base, profile);
  if (!base || !compatible_overrides(**base, *item))
    return caors::unexpected{error::decode};
  material_residency result{item, *base, {}, {}};
  for (auto& pass : (*base)->passes) {
    auto id = (*base)->shader_for(pass);
    if (result.shaders.contains(id.id()))
      continue;
    auto shader = base->pinned_dependency(id, profile);
    if (!shader)
      return caors::unexpected{error::decode};
    result.shaders.emplace(id.id(), *shader);
  }
  for (auto& p : (*base)->parameters) {
    auto it = item->overrides.find(p.id);
    bool inherited = it == item->overrides.end();
    auto image = std::get_if<ref<texture>>(inherited ? &p.initial : &it->second);
    if (!image)
      continue;
    auto version = inherited ? base->pinned_dependency(*image, profile)
                             : item.pinned_dependency(*image, profile);
    if (!version)
      return caors::unexpected{error::decode};
    result.textures.emplace(p.id, *version);
  }
  return result;
}

/// 在项目控制域中加载。缺少固定引用或覆盖不匹配时不交付部分结果。
inline caors::task<result<material_residency>> load_material(manager& assets, ref<material> id,
                                                             variant profile = 0) {
  auto item = co_await assets.load_async(id, profile);
  if (!item)
    co_return caors::unexpected{item.error()};
  co_return resolve_material(*item);
}

struct texture_residency {
  snapshot<texture> version;
  std::uint32_t first;
  std::array<std::optional<chunk>, 16> levels{};
  std::optional<error> failure{};
};
struct mesh_residency {
  snapshot<mesh> version;
  chunk positions;
  std::array<std::optional<chunk>, 15> indices{};
  std::array<std::optional<error>, 15> failures{};
  [[nodiscard]] std::optional<std::size_t> select(std::size_t desired) const {
    for (auto i = desired; i < indices.size(); ++i)
      if (indices[i])
        return i;
    return {};
  }
};
inline bool terminal(error reason) { return reason == error::closed || reason == error::cancelled; }
// 先固定最小 mip，只向更精细的方向连续扩展。尾级失败时没有可用结果。
inline caors::task<result<texture_residency>> load_mips(manager& assets, snapshot<texture> version,
                                                        std::uint32_t first) {
  if (!version || first >= version->levels)
    co_return caors::unexpected{error::bounds};
  texture_residency out{version, version->levels};
  while (out.first > first) {
    auto block = co_await assets.read_chunk_async(version, out.first);
    if (!block) {
      if (terminal(block.error()) || out.first == version->levels)
        co_return caors::unexpected{block.error()};
      out.failure = block.error();
      break;
    }
    out.levels[--out.first] = std::move(*block);
  }
  co_return std::move(out);
}
// 共享位置，优先保证最粗索引。其他级允许缺口，回退只选择更粗的可用级。
inline caors::task<result<mesh_residency>> load_lods(manager& assets, snapshot<mesh> version,
                                                     std::bitset<15> desired) {
  if (version.chunk_count() < 2)
    co_return caors::unexpected{error::invalid};
  auto count = version.chunk_count() - 1;
  if ((desired >> count).any())
    co_return caors::unexpected{error::bounds};
  auto positions = co_await assets.read_chunk_async(version, 1);
  if (!positions)
    co_return caors::unexpected{positions.error()};
  mesh_residency out{version, std::move(*positions)};
  for (auto i = count; i > 0; --i) {
    if (i != count && !desired[i - 1])
      continue;
    auto block = co_await assets.read_chunk_async(version, i + 1);
    if (!block) {
      if (i == count || terminal(block.error()))
        co_return caors::unexpected{block.error()};
      out.failures[i - 1] = block.error();
    } else
      out.indices[i - 1] = std::move(*block);
  }
  co_return std::move(out);
}
}
