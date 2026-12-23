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
  return mesh_resources::geometry{*mesh, data.radius};
}
}
