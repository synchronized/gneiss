// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "service.h"
#include <cstdio>
#include <glm/gtc/type_ptr.hpp>

namespace shader_test {
namespace render = granit::rendering;
namespace gpu = granit::gpu;
using service = gneiss::rendering::service;
#ifdef GNEISS_KNIGHT_CASES
namespace fixture {
#include <binding.h>
#include <walking_pose.h>
}
#endif

// 先读回静态参考，再用同一相机、光源和接收面绘制蒙皮遮挡物。
struct skin_compare {
  using table = service::mesh_resources;
  // 0、1 为静态和蒙皮三角形，2、3 为 CPU 和 GPU 变形骑士。
  int phase{};
  std::optional<service::mesh_upload> pending;
  std::optional<render::palette_batch_request> upload;
  render::joint_palette pose, shifted;
  std::optional<table::geometry> shape;
  std::vector<std::byte> reference;
  std::optional<service::pick> hit;
  render::pick_point point{14, 32};

  void begin(service& host, gpu::device& device, std::span<const float> triangle) {
    service::flat_mesh mesh;
    mesh.radius = 6;
    std::vector<caors::mat4> matrices;
    if (phase == 1) {
      // 未变形时位于接收面后方且偏右。两关节混合后应恰好回到参考三角形。
      matrices.assign(2, caors::mat4{1.f});
      matrices[0][3] = {-5, 0, 2, 1};
      matrices[1][3] = {-1, 0, 2, 1};
      mesh.vertices.assign(triangle.begin(), triangle.end());
      for (size_t i = 0; i < triangle.size(); i += 6) {
        mesh.vertices[i] += 2;
        mesh.vertices[i + 2] -= 2;
        mesh.skin.push_back({{0, 1, 0, 0}, {0.25f, 0.75f, 0, 0}});
      }
    }
#ifdef GNEISS_KNIGHT_CASES
    else {
      using namespace fixture;
      for (auto& m : walking_pose)
        matrices.push_back(glm::make_mat4(m));
      for (auto& index : indices) {
        auto i = index[0];
        auto p = glm::make_vec3(positions[i]);
        auto n = glm::make_vec3(normals[i]);
        if (phase == 2) {
          caors::vec3 position{};
          glm::mat3 linear{0.f};
          for (int j = 0; j < 4; ++j) {
            auto& m = matrices.at(bones[i][j]);
            position += weights[i][j] * caors::vec3(m * caors::vec4(p, 1));
            linear += weights[i][j] * glm::mat3(m);
          }
          p = position;
          // 保留插值前的面积因子，法线由混合后的线性变换逆转置得到。
          const auto area = std::abs(glm::determinant(linear));
          CHECK(area > 1e-7f);
          n = area * (glm::transpose(glm::inverse(linear)) * n);
        } else
          mesh.skin.push_back({std::to_array(bones[i]), std::to_array(weights[i])});
        mesh.vertices.insert(mesh.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z});
      }
    }
#endif
    if (!mesh.skin.empty()) {
      auto moved = matrices;
      for (auto& m : moved)
        m[3].x += 4;
      std::array<render::palette_matrices, 2> batch{matrices, moved};
      auto request = render::palette_batch_request::begin(device, batch);
      CHECK(request);
      upload.emplace(std::move(*request));
    }
    pending.emplace(host.upload(std::move(mesh)));
  }

  bool ready(gpu::device& device) {
    if (upload) {
      auto result = upload->try_take(device);
      if (!result)
        return false;
      CHECK(*result && (**result).size() == 2);
      pose = (**result)[0];
      shifted = (**result)[1];
      upload.reset();
    }
    if (pending) {
      auto result = pending->poll();
      if (!result)
        return false;
      CHECK(*result);
      shape.emplace(std::move(**result));
      pending.reset();
    }
    return true;
  }

  bool compare(std::span<const std::byte> bytes) {
    if (phase % 2 == 0) {
      reference.assign(bytes.begin(), bytes.end());
      if (phase == 2) {
        // 选取接收面左侧实际绘出的角色内部像素。
        unsigned count = 0;
        for (unsigned y = 0; y < 64; ++y)
          for (unsigned x = 0; x < 19; ++x) {
            auto i = (y * 64 + x) * 4;
            if (bytes[i] != bytes[i + 1]) {
              if (++count == 12)
                point = {x, y};
            }
          }
        CHECK(count >= 12);
      }
    } else {
      CHECK(bytes.size() == reference.size());
      unsigned changed = 0;
      for (size_t i = 0; i < bytes.size(); i += 4) {
        for (size_t j = i; j < i + 3; ++j) {
          if (std::abs(std::to_integer<int>(bytes[j]) - std::to_integer<int>(reference[j])) > 2) {
            if (changed < 5)
              std::fprintf(stderr, "diff %zu,%zu ref=%d actual=%d\n", (i / 4) % 64, i / 256,
                           std::to_integer<int>(reference[j]), std::to_integer<int>(bytes[j]));
            ++changed;
            break;
          }
        }
      }
      std::fprintf(stderr, "skin phase=%d changed_pixels=%u\n", phase, changed);
      CHECK(changed <= (phase == 1 ? 0u : 4u));
      std::puts(phase == 1 ? "SHADER_OK=skin" : "SHADER_OK=knight");
    }
    pose = {};
    shifted = {};
    shape.reset();
#ifdef GNEISS_KNIGHT_CASES
    return phase < 3;
#else
    return phase < 1;
#endif
  }
};
}
