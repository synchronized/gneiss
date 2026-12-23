// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace gneiss::rendering {
namespace gpu = granit::gpu;
namespace render = granit::rendering;

namespace {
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
  const auto positions = geometry.positions.view();
  const auto indices = level->view();
  const auto full_size = 4ULL * geometry.version->indices;
  if (positions.size() != 12ULL * geometry.version->vertices || indices.empty() ||
      indices.size() % 12 != 0 || indices.size() > full_size ||
      (lod == 0 && indices.size() != full_size)) {
    return caors::unexpected{asset::error::decode};
  }
  // 每个角展开为位置和面法线。限制单次展开的暂存空间，避免高复用索引放大内存。
  if (indices.size() > (64U << 20U) / 6) {
    return caors::unexpected{asset::error::budget};
  }
  flat_mesh out;
  out.source.emplace(geometry.version, lod);
  out.vertices.reserve(indices.size() / 4 * 6);
  for (std::size_t triangle = 0; triangle < indices.size(); triangle += 12) {
    std::array<caors::vec3, 3> points;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto index = word(indices, triangle + (i * 4));
      if (index >= geometry.version->vertices) {
        return caors::unexpected{asset::error::bounds};
      }
      const auto position = positions.subspan(12ULL * index, 12);
      for (int j = 0; j < 3; ++j) {
        points[i][j] = std::bit_cast<float>(word(position, sizeof(float) * j));
      }
      out.radius = std::max(out.radius, glm::length(points[i]));
    }
    auto normal = glm::cross(points[1] - points[0], points[2] - points[0]);
    const auto length = glm::length(normal);
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(out.radius)) {
      return caors::unexpected{asset::error::decode};
    }
    normal /= length;
    for (const auto& p : points) {
      out.vertices.insert(out.vertices.end(), {p.x, p.y, p.z, normal.x, normal.y, normal.z});
    }
  }
  return out;
}

service::mesh_upload::mesh_upload(gpu::device& device, flat_mesh data)
    : device_(device), data_(std::move(data)),
      request_(device.request_buffer({data_.vertices.size() * sizeof(float),
                                      gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst})) {}

std::optional<render::scene_result<service::mesh_resources::geometry>>
service::mesh_upload::poll() {
  using issue = render::scene_issue;
  if (finished_) {
    return caors::unexpected{issue::invalid_object};
  }
  auto next = request_.try_take();
  if (!next) {
    return {};
  }
  finished_ = true;
  auto data = std::move(data_);
  if (!*next) {
    return caors::unexpected{issue::allocation_failed};
  }
  auto bytes = std::as_bytes(std::span{data.vertices});
  for (std::size_t offset = 0; offset < bytes.size();) {
    auto block = bytes.subspan(offset, std::min<std::size_t>(bytes.size() - offset, 1U << 20U));
    auto batch = device_.create_upload_batch();
    if (!batch || !batch->upload_buffer((**next).ref(), offset, block)) {
      return caors::unexpected{issue::allocation_failed};
    }
    auto commands = std::move(*batch).finish();
    if (!commands ||
        device_.default_queue().submit(*commands).status != gpu::submit_status::accepted) {
      return caors::unexpected{issue::allocation_failed};
    }
    offset += block.size();
  }
  auto buffer = render::geometry_buffer::adopt(device_, std::move(**next));
  if (!buffer) {
    return caors::unexpected{issue::invalid_object};
  }
  const auto count = static_cast<std::uint32_t>(data.vertices.size() / 6);
  const render::vertex_stream stream[]{{*buffer, 0, 24}};
  const render::vertex_attribute attrs[]{{0, 0, 0, gpu::vertex_format::float3},
                                         {1, 0, 12, gpu::vertex_format::float3}};
  auto shape = render::geometry::create(device_, count, stream, attrs);
  if (!shape) {
    return caors::unexpected{issue::invalid_object};
  }
  const render::primitive parts[]{{*shape, 0, count, 0}};
  auto mesh = render::mesh::create(device_, parts, 1);
  if (!mesh) {
    return caors::unexpected{issue::invalid_object};
  }
  return mesh_resources::geometry{*mesh, data.radius, std::move(data.source)};
}

bool service::mesh_resources::install(caors::guid id, geometry base,
                                      std::span<const float> distances) {
  if (!id || distances.empty() || distances.size() > 15 || distances.front() != 0 ||
      base.value.material_slots() != 1 || !(base.radius > 0) || !std::isfinite(base.radius)) {
    return false;
  }
  resident_mesh entry;
  if (base.source) {
    const auto& version = base.source->version;
    if (!version || version.reference().id() != id || base.source->index != distances.size() - 1 ||
        version.chunk_count() != distances.size() + 1) {
      return false;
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
  std::bitset<15> desired;
  desired.set(level.index);
  auto data = co_await asset::load_lods(assets, level.version, desired);
  if (!data) {
    co_return caors::unexpected{data.error()};
  }
  if (auto failure = data->failures[level.index]) {
    co_return caors::unexpected{*failure};
  }
  co_return service::prepare_flat_mesh(*data, level.index);
}
}

service::mesh_progress service::stream_meshes(world& owner, asset::manager& assets,
                                              mesh_resources& ready,
                                              std::span<const mesh_level> desired,
                                              mesh_budget budget) {
  mesh_progress out;
  const auto tick = ++ready.tick;
  if (owner.stopping()) {
    desired = {};
  }
  std::vector<const mesh_level*> targets;
  for (const auto& level : desired) {
    if (targets.size() == budget.details) {
      break;
    }
    auto* entry = ready.find_detail(level);
    if (entry != nullptr && entry->used[level.index] != tick) {
      entry->used[level.index] = tick;
      targets.push_back(&level);
    }
  }
  // 撤销交付入口后，迟到的读结果无法发布到下一轮或新版本。
  for (auto& [id, entry] : ready.meshes) {
    out.cancelled +=
        std::erase_if(entry.jobs, [&](const auto& item) { return entry.used[item.first] != tick; });
  }
  for (const auto* target : targets) {
    advance_mesh(owner, assets, ready, *target, budget, out);
  }
  trim_meshes(ready, budget.details, out);
  std::ranges::sort(out.changed);
  auto duplicates = std::ranges::unique(out.changed);
  out.changed.erase(duplicates.begin(), duplicates.end());
  return out;
}

void service::advance_mesh(world& owner, asset::manager& assets, mesh_resources& ready,
                           const mesh_level& target, mesh_budget budget, mesh_progress& out) {
  auto id = target.version.reference().id();
  auto& entry = ready.meshes.at(id);
  auto index = target.index;
  if (entry.levels[index].resident) {
    entry.jobs.erase(index);
    return;
  }
  auto it = entry.jobs.find(index);
  if (it == entry.jobs.end()) {
    if (out.reads < budget.reads) {
      auto task = owner.spawn(read_detail(assets, target));
      if (task) {
        entry.jobs[index].read.emplace(std::move(*task));
        ++out.reads;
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
    if (!job.read->ready()) {
      return;
    }
    auto data = std::move(*job.read).get();
    job.read.reset();
    if (!data) {
      ++out.failed;
      entry.jobs.erase(it);
      return;
    }
    job.upload = std::make_unique<mesh_upload>(upload(std::move(*data)));
    ++out.uploads;
    return;
  }
  auto result = job.upload->poll();
  if (!result) {
    return;
  }
  ++out.uploads;
  if (*result && ready.refine(std::move(**result))) {
    out.changed.push_back(id);
  } else {
    ++out.failed;
  }
  entry.jobs.erase(it);
}

void service::trim_meshes(mesh_resources& ready, std::size_t limit, mesh_progress& out) {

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
        if (entry.used[i] != ready.tick) {
          cold.push_back({entry.used[i], id, i});
        }
      }
    }
  }
  if (out.resident > limit) {
    std::ranges::sort(cold, {}, &candidate::used);
    for (const auto& item : cold) {
      if (out.resident <= limit) {
        break;
      }
      ready.meshes.at(item.id).levels[item.index].resident.reset();
      out.changed.push_back(item.id);
      --out.resident;
    }
  }
}
}
