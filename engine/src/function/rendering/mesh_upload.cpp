// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace gneiss::rendering {
namespace gpu = granit::gpu;
namespace render = granit::rendering;

namespace {
// 以 float 为单位，包含上传时生成的面法线或切线。预算与上传共用同一布局。
std::uint32_t upload_width(std::uint64_t bytes, std::uint32_t vertices) {
  if (bytes == 56ull * vertices || bytes == 40ull * vertices)
    return 14;
  if (bytes == 28ull * vertices)
    return 10;
  if (bytes == 48ull * vertices || bytes == 32ull * vertices)
    return 12;
  if (bytes == 20ull * vertices)
    return 8;
  return 6;
}
std::uint32_t word(std::span<const std::byte> bytes, std::size_t offset) {
  std::uint32_t value{};
  for (unsigned i = 0; i < 4; ++i) {
    value |= std::to_integer<std::uint32_t>(bytes[offset + i]) << (8 * i);
  }
  return value;
}
}

asset::result<service::flat_mesh> service::prepare_flat_mesh(const asset::mesh_residency& geometry,
                                                             std::size_t lod) {
  if (!geometry.version || lod >= geometry.indices.size()) {
    return caors::unexpected{asset::error::missing};
  }
  const auto& level = geometry.indices[lod];
  if (!level) {
    return caors::unexpected{asset::error::missing};
  }
  auto result = expand_mesh(*geometry.version, geometry.positions.view(), level->view(), lod);
  if (result)
    result->source.emplace(geometry.version, lod);
  return result;
}

asset::result<service::flat_mesh> service::expand_mesh(const mesh& layout,
                                                       std::span<const std::byte> positions,
                                                       std::span<const std::byte> indices,
                                                       std::size_t lod) {
  const auto full_size = 4ULL * layout.indices;
  flat_mesh out;
  if (indices.size() > full_size && lod == 0) {
    auto ranges = indices.subspan(full_size);
    std::uint32_t first{};
    while (ranges.size() >= 4) {
      auto end = word(ranges, 0);
      if (end <= first || end % 3 || end > layout.indices)
        return caors::unexpected{asset::error::decode};
      out.ends.push_back(end);
      first = end;
      ranges = ranges.subspan(4);
    }
    if (!ranges.empty() || first != layout.indices)
      return caors::unexpected{asset::error::decode};
    indices = indices.first(full_size);
  }
  const auto width = upload_width(positions.size(), layout.vertices);
  const bool authored = width >= 12;
  const bool uv1 = width == 10 || width == 14;
  const bool uv0 = width >= 8;
  const bool supplied = positions.size() == (uv1 ? 56ull : 48ull) * layout.vertices;
  const auto stride = (supplied   ? 48ull
                       : authored ? 32ull
                       : uv0      ? 20ull
                                  : 12ull) +
                      (uv1 ? 8ull : 0ull);
  if (positions.size() != stride * layout.vertices || indices.empty() || indices.size() % 12 != 0 ||
      indices.size() > full_size || (lod == 0 && indices.size() != full_size)) {
    return caors::unexpected{asset::error::decode};
  }
  // 按角展开。限制单次展开的暂存空间，避免高复用索引放大内存。
  if (indices.size() > (64U << 20U) / width) {
    return caors::unexpected{asset::error::budget};
  }
  out.vertex_width = width;
  std::size_t part{};
  if (authored && !supplied)
    out.missing_tangents.resize(std::max<std::size_t>(1, out.ends.size()));
  out.vertices.reserve(indices.size() / 4 * width);
  for (std::size_t triangle = 0; triangle < indices.size(); triangle += 12) {
    if (part < out.ends.size() && triangle / 4 == out.ends[part])
      ++part;
    std::array<caors::vec3, 3> points;
    std::array<caors::vec2, 3> coords{}, secondary{};
    std::array<caors::vec3, 3> normals{};
    std::array<caors::vec4, 3> tangents{};
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto index = word(indices, triangle + (i * 4));
      if (index >= layout.vertices) {
        return caors::unexpected{asset::error::bounds};
      }
      const auto position = positions.subspan(stride * index, stride);
      if (supplied)
        for (int j = 0; j < 4; ++j)
          tangents[i][j] = std::bit_cast<float>(word(position, 32 + sizeof(float) * j));
      if (uv1)
        secondary[i] = {std::bit_cast<float>(word(position, stride - 8)),
                        std::bit_cast<float>(word(position, stride - 4))};
      if (uv0)
        coords[i] = {std::bit_cast<float>(word(position, 12)),
                     std::bit_cast<float>(word(position, 16))};
      for (int j = 0; j < 3; ++j) {
        if (authored)
          normals[i][j] = std::bit_cast<float>(word(position, 20 + sizeof(float) * j));
        points[i][j] = std::bit_cast<float>(word(position, sizeof(float) * j));
      }
      if (!std::isfinite(coords[i].x) || !std::isfinite(coords[i].y) ||
          !std::isfinite(secondary[i].x) || !std::isfinite(secondary[i].y))
        return caors::unexpected{asset::error::decode};
      out.radius = std::max(out.radius, glm::length(points[i]));
    }
    auto normal = glm::cross(points[1] - points[0], points[2] - points[0]);
    const auto length = glm::length(normal);
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(out.radius)) {
      return caors::unexpected{asset::error::decode};
    }
    normal /= length;
    // 按翻转后的 UV 计算每个三角形的切线基。镜像 UV 通过切线的 w 分量保留方向。
    glm::dvec3 tangent{}, bitangent{};
    if (authored && !supplied && !out.missing_tangents[part]) {
      auto u = glm::dvec2(coords[1]) - glm::dvec2(coords[0]);
      auto v = glm::dvec2(coords[2]) - glm::dvec2(coords[0]);
      auto det = u.x * v.y - u.y * v.x;
      if (det == 0) {
        out.missing_tangents[part] = true;
      } else {
        auto a = glm::dvec3(points[1]) - glm::dvec3(points[0]);
        auto b = glm::dvec3(points[2]) - glm::dvec3(points[0]);
        tangent = (a * v.y - b * u.y) / det;
        bitangent = (b * u.x - a * v.x) / det;
      }
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto& p = points[i];
      caors::vec4 direction{};
      if (authored) {
        const auto n = glm::normalize(glm::dvec3(normals[i]));
        if (!std::isfinite(glm::length(n)))
          return caors::unexpected{asset::error::decode};
        normal = caors::vec3(n);
        if (supplied)
          tangent = glm::dvec3(tangents[i]);
        const auto projected = tangent - n * glm::dot(n, tangent);
        const auto hand = supplied ? tangents[i].w : glm::dot(glm::cross(n, tangent), bitangent);
        if (!std::isfinite(hand) || hand == 0 || (supplied && std::abs(hand) != 1) ||
            !(glm::length(projected) > 0) || !std::isfinite(glm::length(projected))) {
          if (supplied)
            return caors::unexpected{asset::error::decode};
          out.missing_tangents[part] = true;
        } else {
          direction = caors::vec4(caors::vec3(glm::normalize(projected)), hand < 0 ? -1.f : 1.f);
        }
      }
      out.vertices.insert(out.vertices.end(), {p.x, p.y, p.z, normal.x, normal.y, normal.z});
      if (uv0)
        out.vertices.insert(out.vertices.end(), {coords[i].x, coords[i].y});
      if (authored)
        out.vertices.insert(out.vertices.end(),
                            {direction.x, direction.y, direction.z, direction.w});
      if (uv1)
        out.vertices.insert(out.vertices.end(), {secondary[i].x, secondary[i].y});
    }
  }
  return out;
}

namespace {
render::scene_issue upload_issue(caors::error error) {
  return error == caors::errc::out_of_memory ? render::scene_issue::allocation_failed
                                             : render::scene_issue::invalid_object;
}
}

service::mesh_upload::mesh_upload(gpu::device& device, flat_mesh data)
    : device_(device), radius_(data.radius), source_(std::move(data.source)),
      ends_(std::move(data.ends)), missing_tangents_(std::move(data.missing_tangents)) {
  if (!missing_tangents_.empty() &&
      missing_tangents_.size() != std::max<std::size_t>(1, ends_.size()))
    return;
  const std::size_t width = data.vertex_width;
  if ((width != 6 && width != 8 && width != 10 && width != 12 && width != 14) ||
      data.vertices.empty() || data.vertices.size() % (3 * width) != 0 ||
      data.vertices.size() / width > UINT32_MAX || !(radius_ > 0) || !std::isfinite(radius_)) {
    return;
  }
  const render::vertex_data stream{.bytes = std::as_bytes(std::span{data.vertices}),
                                   .stride = static_cast<std::uint32_t>(width * sizeof(float))};
  std::array attributes{
      render::vertex_attribute{.location = 0, .format = gpu::vertex_format::float3},
      render::vertex_attribute{
          .location = 1, .offset = 3 * sizeof(float), .format = gpu::vertex_format::float3},
      render::vertex_attribute{
          .location = 2, .offset = 6 * sizeof(float), .format = gpu::vertex_format::float2},
      render::vertex_attribute{
          .location = 3, .offset = 8 * sizeof(float), .format = gpu::vertex_format::float4},
      render::vertex_attribute{
          .location = 4, .offset = 12 * sizeof(float), .format = gpu::vertex_format::float2},
  };
  if (width == 10) {
    attributes[3] = attributes[4];
    attributes[3].offset = 8 * sizeof(float);
  }
  auto fields = std::span{attributes}.first(width == 14 ? 5 : width >= 10 ? 4 : width == 8 ? 3 : 2);
  // 通过原始缓冲重新创建几何会丢失上传时验证的关节数。
  // 统一缺少切线时在上传前裁掉属性，保持蒙皮元数据与 UV1 偏移。
  if (!data.skin.empty() && std::ranges::find(missing_tangents_, true) != missing_tangents_.end()) {
    if (std::ranges::find(missing_tangents_, false) != missing_tangents_.end() || width < 12)
      return;
    fields = fields.first(width == 14 ? 4 : 3);
    if (width == 14)
      attributes[3] = attributes[4];
    missing_tangents_.clear();
  }
  auto request = render::geometry_upload_request::begin(
      device_, {.vertex_count = static_cast<std::uint32_t>(data.vertices.size() / width),
                .streams = {&stream, 1},
                .attributes = fields,
                .skin = data.skin});
  if (request) {
    request_.emplace(std::move(*request));
  } else {
    failure_ = upload_issue(request.error());
  }
}

std::optional<render::scene_result<service::mesh_resources::geometry>>
service::mesh_upload::poll() {
  if (!request_) {
    return caors::unexpected{std::exchange(failure_, render::scene_issue::invalid_object)};
  }
  auto shape = request_->try_take(device_);
  if (!shape) {
    return {};
  }
  request_.reset();
  if (!*shape) {
    return caors::unexpected{upload_issue(shape->error())};
  }
  // 只共享缓冲区，不向材质暴露退化图元的切线占位字节。UV1 仍在位置 4。
  std::optional<render::geometry> without_tangent;
  if (std::ranges::find(missing_tangents_, true) != missing_tangents_.end()) {
    const auto& full = **shape;
    auto attributes = full.attributes();
    std::vector<render::vertex_attribute> filtered(attributes.begin(), attributes.end());
    std::erase_if(filtered, [](const auto& attribute) { return attribute.location == 3; });
    auto view = render::geometry::create(device_, full.vertex_count(), full.streams(), filtered);
    if (!view)
      return caors::unexpected{upload_issue(view.error())};
    without_tangent.emplace(std::move(*view));
  }
  auto source = [&](std::size_t index) -> const render::geometry& {
    return without_tangent && missing_tangents_[index] ? *without_tangent : **shape;
  };
  std::vector<render::primitive> parts;
  std::uint32_t first{};
  for (auto end : ends_) {
    parts.push_back(
        {source(parts.size()), first, end - first, static_cast<std::uint32_t>(parts.size())});
    first = end;
  }
  auto mesh = parts.empty()
                  ? render::mesh::create(device_, source(0))
                  : render::mesh::create(device_, parts, static_cast<std::uint32_t>(parts.size()));
  if (!mesh) {
    return caors::unexpected{upload_issue(mesh.error())};
  }
  return mesh_resources::geometry{
      .value = std::move(*mesh), .radius = radius_, .source = std::move(source_)};
}

bool service::mesh_resources::install(caors::guid id, geometry base,
                                      std::span<const float> distances) {
  if (!id || distances.empty() || distances.size() > 15 || distances.front() != 0 ||
      !base.value.material_slots() || (distances.size() > 1 && base.value.material_slots() != 1) ||
      !(base.radius > 0) || !std::isfinite(base.radius)) {
    return false;
  }
  resident_mesh entry;
  if (base.source) {
    const auto& version = base.source->version;
    if (!version || version.reference().id() != id || base.source->index != distances.size() - 1 ||
        version.chunk_count() != distances.size() + 1) {
      return false;
    }
    const auto positions = version.chunk_size(1);
    if (!positions) {
      return false;
    }
    const auto width = upload_width(positions->decoded, version->vertices);
    for (std::uint32_t i = 0; i + 1 < distances.size(); ++i) {
      const auto indices = version.chunk_size(i + 2);
      if (!indices || indices->stored > UINT64_MAX - positions->stored ||
          indices->decoded > UINT64_MAX / width) {
        return false;
      }
      // 每个索引展开为位置、法线和可选 UV、切线。只计算精细级，最粗级随基础网格常驻。
      entry.details.push_back({
          .read_bytes = std::uint64_t{positions->stored} + indices->stored,
          .vertex_bytes = std::uint64_t{indices->decoded} * width,
      });
    }
    entry.version = version;
  } else if (distances.size() != 1) {
    return false;
  }
  float previous = -1;
  for (float distance : distances) {
    if (!std::isfinite(distance) || distance <= previous) {
      return false;
    }
    entry.levels.push_back({distance, std::nullopt});
    previous = distance;
  }
  entry.levels.back().resident = std::move(base.value);
  entry.radius = base.radius;
  if (installation_ == UINT64_MAX)
    return false;
  entry.installation = ++installation_;
  meshes.insert_or_assign(id, std::move(entry));
  return true;
}

service::mesh_resources::resident_mesh*
service::mesh_resources::find_detail(const mesh_level& level) {
  const auto& source = level.version;
  auto found = meshes.find(source.reference().id());
  if (!source || found == meshes.end()) {
    return nullptr;
  }
  const auto& version = found->second.version;
  if (!version || level.index >= found->second.levels.size() - 1) {
    return nullptr;
  }
  const auto& current = *version;
  return current.get() == source.get() && current.profile() == source.profile() &&
                 current.revision() == source.revision() && current.attempt() == source.attempt()
             ? &found->second
             : nullptr;
}

bool service::mesh_resources::refine(geometry level) {
  if (!level.source || level.value.material_slots() != 1 || !(level.radius > 0) ||
      !std::isfinite(level.radius)) {
    return false;
  }
  auto* entry = find_detail(*level.source);
  if (entry == nullptr) {
    return false;
  }
  entry->levels[level.source->index].resident = std::move(level.value);
  // 同一版本只扩大包围体，避免驱逐细节后误剔除。
  entry->radius = std::max(entry->radius, level.radius);
  return true;
}

bool service::mesh_resources::evict(const mesh_level& level) {
  auto* entry = find_detail(level);
  if (entry == nullptr || !entry->levels[level.index].resident) {
    return false;
  }
  entry->levels[level.index].resident.reset();
  return true;
}

namespace {
caors::task<asset::result<service::flat_mesh>> read_detail(asset::manager& assets,
                                                           service::mesh_level level) {
  // 最粗级已经安装，补入细节只需要共享位置和目标索引。
  auto positions = co_await assets.read_chunk_async(level.version, 1);
  if (!positions) {
    co_return caors::unexpected{positions.error()};
  }
  auto indices =
      co_await assets.read_chunk_async(level.version, static_cast<std::uint32_t>(level.index + 2));
  if (!indices) {
    co_return caors::unexpected{indices.error()};
  }
  asset::mesh_residency data{.version = level.version, .positions = std::move(*positions)};
  data.indices[level.index] = std::move(*indices);
  co_return service::prepare_flat_mesh(data, level.index);
}
}

std::vector<const service::mesh_level*> service::select_meshes(mesh_resources& ready,
                                                               std::span<const mesh_level> desired,
                                                               mesh_budget budget) {
  std::vector<const mesh_level*> targets;
  targets.reserve(desired.size());
  for (const auto& level : desired) {
    targets.push_back(&level);
  }
  // 同一版本同一级在多个视图中只取最高优先级，完全相同时保留调用方顺序。
  std::ranges::stable_sort(targets, [](const auto* a, const auto* b) {
    return a->priority != b->priority ? a->priority > b->priority : a->importance > b->importance;
  });
  const auto tick = ready.tick;
  std::size_t count = 0;
  for (const auto* level : targets) {
    auto* entry = ready.find_detail(*level);
    if (entry == nullptr) {
      continue;
    }
    auto& info = entry->details[level->index];
    if (info.seen == tick) {
      continue;
    }
    if (info.seen == 0 || info.seen + 1 != tick) {
      info.since = tick;
    }
    info.seen = tick;
    // 迟滞仅延迟新读取，不能挡住已驻留级的使用或已发起的任务。
    if (!entry->levels[level->index].resident && !entry->jobs.contains(level->index) &&
        tick - info.since + 1 < budget.stable_ticks) {
      continue;
    }
    if (count == budget.details || info.vertex_bytes > budget.resident_bytes) {
      continue;
    }
    budget.resident_bytes -= info.vertex_bytes;
    info.used = tick;
    targets[count++] = level;
  }
  targets.resize(count);
  return targets;
}

service::mesh_progress service::stream_meshes(const task_admission& tasks, asset::manager& assets,
                                              mesh_resources& ready,
                                              std::span<const mesh_level> desired,
                                              mesh_budget budget) {
  mesh_progress out;
  const auto tick = ++ready.tick;
  if (!tasks.open) {
    desired = {};
  }
  const auto targets = select_meshes(ready, desired, budget);
  // 撤销交付入口后，迟到的读结果无法发布到下一轮或新版本。
  for (auto& [id, entry] : ready.meshes) {
    out.cancelled += std::erase_if(
        entry.jobs, [&](const auto& item) { return entry.details[item.first].used != tick; });
  }
  for (const auto* target : targets) {
    advance_mesh(tasks, assets, ready, *target, budget, out);
  }
  trim_meshes(ready, budget, out);
  std::ranges::sort(out.changed);
  auto duplicates = std::ranges::unique(out.changed);
  out.changed.erase(duplicates.begin(), duplicates.end());
  return out;
}

void service::advance_mesh(const task_admission& tasks, asset::manager& assets,
                           mesh_resources& ready, const mesh_level& target, mesh_budget budget,
                           mesh_progress& out) {
  auto id = target.version.reference().id();
  auto& entry = ready.meshes.at(id);
  auto index = target.index;
  if (entry.levels[index].resident) {
    entry.jobs.erase(index);
    return;
  }
  const auto& info = entry.details[index];
  auto it = entry.jobs.find(index);
  if (it == entry.jobs.end()) {
    if (out.reads < budget.reads && info.read_bytes <= budget.read_bytes - out.read_bytes) {
      auto task = tasks.read_mesh(read_detail(assets, target));
      if (task) {
        entry.jobs[index].read.emplace(std::move(*task));
        ++out.reads;
        out.read_bytes += info.read_bytes;
      } else {
        ++out.failed;
      }
    }
    return;
  }
  auto& job = it->second;
  if (out.uploads >= budget.uploads) {
    return;
  }
  if (job.read) {
    if (!job.read->ready() || info.vertex_bytes > budget.upload_bytes - out.upload_bytes) {
      return;
    }
    auto data = std::move(*job.read).get();
    job.read.reset();
    if (!data) {
      ++out.failed;
      entry.jobs.erase(it);
      return;
    }
    out.upload_bytes += info.vertex_bytes;
    job.upload = std::make_unique<mesh_upload>(upload(std::move(*data)));
    ++out.uploads;
    return;
  }
  // 轮询可能录制并提交上传，即使仍在等待完成也要扣减本轮额度。
  ++out.uploads;
  auto result = job.upload->poll();
  if (!result) {
    return;
  }
  if (*result && ready.refine(std::move(**result))) {
    out.changed.push_back(id);
  } else {
    ++out.failed;
  }
  entry.jobs.erase(it);
}

void service::trim_meshes(mesh_resources& ready, mesh_budget budget, mesh_progress& out) {

  // 新级别就绪前保留可用回退。只在超额时按最近使用顺序回收，最粗级不参与。
  struct candidate {
    std::uint64_t used;
    caors::guid id;
    std::size_t index;
  };
  std::vector<candidate> cold;
  for (auto& [id, entry] : ready.meshes) {
    out.pending += entry.jobs.size();
    for (std::size_t i = 0; i + 1 < entry.levels.size(); ++i) {
      if (entry.levels[i].resident) {
        ++out.resident;
        out.resident_bytes += entry.details[i].vertex_bytes;
        if (entry.details[i].used != ready.tick) {
          cold.push_back({entry.details[i].used, id, i});
        }
      }
    }
  }
  auto over = [&] {
    return out.resident > budget.details || out.resident_bytes > budget.resident_bytes;
  };
  if (over()) {
    std::ranges::sort(cold, {}, &candidate::used);
    for (const auto& item : cold) {
      if (!over()) {
        break;
      }
      auto& entry = ready.meshes.at(item.id);
      out.resident_bytes -= entry.details[item.index].vertex_bytes;
      entry.levels[item.index].resident.reset();
      out.changed.push_back(item.id);
      --out.resident;
    }
  }
}
}
