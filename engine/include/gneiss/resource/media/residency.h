// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/resource/media/material_io.h>
#include <gneiss/resource/media/media.h>
#include <set>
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

/// 单个材质槽的逻辑差异。复制共享纹理驻留需求，不持有设备资源。
class material_overrides {
  std::map<caors::guid, material_value> local_;
  std::map<caors::guid, handle<texture>> images_;

public:
  struct change {
    caors::guid id;
    std::optional<material_value> value; // 空值恢复继承
  };
  [[nodiscard]] const auto& values() const noexcept { return local_; }
  [[nodiscard]] const auto& images() const noexcept { return images_; }
  /// 依参数身份核对指定绘制项，不允许通过运行时覆盖改变离线选择。
  static bool accepts(const material_template& definition, const material_pass& pass,
                      const std::map<caors::guid, material_value>& values) {
    for (const auto& [id, value] : values) {
      auto p = std::ranges::find(definition.parameters, id, &material_parameter::id);
      if (p == definition.parameters.end() || p->initial.index() != value.index() ||
          pass.path(*p).empty() ||
          std::ranges::any_of(pass.feature_parameters,
                              [&](const auto& pair) { return pair.second == id; }))
        return false;
      if (auto f = std::get_if<float>(&value)) {
        if (!std::isfinite(*f))
          return false;
      } else if (auto v = std::get_if<caors::vec4>(&value)) {
        for (int i = 0; i < 4; ++i)
          if (!std::isfinite((*v)[i]))
            return false;
      } else if (auto ref = std::get_if<asset::ref<texture>>(&value)) {
        if (ref->empty())
          return false;
      } else if (!std::get<sampler_desc>(value).valid()) {
        return false;
      }
    }
    return true;
  }

  /// 项目控制域内整批设置或清除。失败保留旧值，成功返回意图是否改变。
  asset::result<bool> apply(asset::manager& assets, const asset::handle<material>& source_handle,
                            std::string_view usage, std::span<const change> changes) {
    using enum asset::error;
    if (source_handle.empty())
      return caors::unexpected{invalid};
    auto status = source_handle.status();
    if (status.state == asset::phase::closed || status.state == asset::phase::removed)
      return caors::unexpected{status.state == asset::phase::closed ? closed : removed};
    auto source = source_handle.try_snapshot();
    if (!source)
      return caors::unexpected{busy};
    auto base = source->pinned_dependency((*source)->base, source->profile());
    if (!base)
      return caors::unexpected{decode};
    auto passes = (*base)->select(usage);
    if (passes.size() != 1)
      return caors::unexpected{invalid};
    auto candidate = local_;
    std::set<caors::guid> seen;
    for (const auto& edit : changes) {
      if (!edit.id || !seen.insert(edit.id).second)
        return caors::unexpected{invalid};
      if (edit.value)
        candidate.insert_or_assign(edit.id, *edit.value);
      else if (!candidate.erase(edit.id) &&
               std::ranges::find((*base)->parameters, edit.id, &material_parameter::id) ==
                   (*base)->parameters.end())
        return caors::unexpected{invalid};
    }
    if (!accepts(**base, (*base)->passes[passes.front()], candidate))
      return caors::unexpected{invalid};
    if (candidate != local_) {
      // 先取得同一目标配置下的全部新需求。失败时临时句柄释放，原绑定不变。
      std::set<caors::guid> used;
      decltype(images_) added;
      for (const auto& [_, value] : candidate) {
        auto ref = std::get_if<asset::ref<texture>>(&value);
        if (!ref || !used.insert(ref->id()).second || images_.contains(ref->id()))
          continue;
        auto handle = assets.acquire(*ref, source->profile());
        if (!handle)
          return caors::unexpected{handle.error()};
        added.emplace(ref->id(), std::move(*handle));
      }
      std::erase_if(images_, [&](const auto& entry) { return !used.contains(entry.first); });
      images_.merge(added);
      local_.swap(candidate);
      return true;
    }
    return false;
  }
};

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
