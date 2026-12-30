// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "player.h"
#include "sampling.h"
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <ozz/animation/runtime/animation.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_transform.h>
#include <span>
#include <stdexcept>
#include <string_view>

namespace knight {
namespace {
#include "binding.h"
#include "clips.h"
static_assert(std::string_view(clip_layout) == mesh_layout, "动画和网格的关节布局不匹配");
namespace anim = ozz::animation;
constexpr int joints = static_cast<int>(std::size(parent));
static_assert(joints == 41 && std::size(inverse_bind) == joints);

anim::Animation load(std::span<const unsigned char> data) {
  ozz::io::MemoryStream bytes;
  if (bytes.Write(data.data(), data.size()) != data.size() ||
      bytes.Seek(0, ozz::io::Stream::kSet) != 0)
    throw std::runtime_error("动画内存流失败");
  ozz::io::IArchive archive(&bytes);
  anim::Animation clip;
  archive >> clip;
  if (clip.num_tracks() != joints || !(clip.duration() > 0))
    throw std::runtime_error("动画片段与骨架不匹配");
  return clip;
}

frame deform(gneiss::animation::sampler& sampler, const anim::Animation& clip, double time) {
  frame result;
  auto& matrices = result.matrices;
  if (!sampler.sample(clip, time, parent, matrices))
    throw std::runtime_error("角色采样失败");
  for (int i = 0; i < joints; ++i)
    matrices[i] *= glm::make_mat4(inverse_bind[i]);
  // 非负归一化权重的混合位于各关节变换后包围球的凸包内。
  // 预先计算每个关节影响的原始半径，每帧只变换关节，不重算顶点。
  static const auto radii = [] {
    std::array<float, joints> radii_by_joint{};
    for (size_t i = 0; i < std::size(positions); ++i) {
      auto r = glm::length(glm::make_vec3(positions[i]));
      for (int k = 0; k < 4; ++k)
        if (weights[i][k] > 0) {
          auto& value = radii_by_joint.at(bones[i][k]);
          value = std::max(value, r);
        }
    }
    return radii_by_joint;
  }();
  for (size_t i = 0; i < matrices.size(); ++i) {
    auto m = glm::mat3(matrices[i]);
    auto gram = glm::transpose(m) * m;
    float bound = 0;
    for (int j = 0; j < 3; ++j)
      bound = std::max(bound, std::abs(gram[j][0]) + std::abs(gram[j][1]) + std::abs(gram[j][2]));
    auto radius = glm::length(glm::vec3(matrices[i][3])) + std::sqrt(bound) * radii[i];
    result.radius = std::max(result.radius, radius * 1.0001f);
  }
  return result;
}
}

std::vector<influence> binding() {
  std::vector<influence> out;
  out.reserve(std::size(indices));
  for (auto& index : indices) {
    auto i = index[0];
    out.push_back({std::to_array(bones[i]), std::to_array(weights[i])});
  }
  return out;
}

struct players::state {
  anim::Animation rest = load(idle), walk = load(walking);
  gneiss::animation::sampler left{joints}, right{joints};
};
players::players() : data_(std::make_unique<state>()) {}
players::~players() = default;
std::array<frame, 2> players::sample(double seconds, bool walking_pair, bool second) {
  auto& s = *data_;
  // 左侧先待机一个周期，之后两个角色共享行走片段，右侧错开四分之一周期。
  const double delay = walking_pair ? 0.0 : s.rest.duration();
  bool moving = seconds >= delay;
  return {deform(s.left, moving ? s.walk : s.rest, moving ? seconds - delay : seconds),
          second ? deform(s.right, s.walk, seconds + 0.25f * s.walk.duration()) : frame{}};
}
}
