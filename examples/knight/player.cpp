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
  glm::mat4 matrices[joints];
  if (!sampler.sample(clip, time, parent, matrices))
    throw std::runtime_error("角色采样失败");
  for (int i = 0; i < joints; ++i)
    matrices[i] *= glm::make_mat4(inverse_bind[i]);
  // 先按唯一顶点蒙皮，再按 Forward 的三角形输入展开。
  std::vector<std::array<float, 8>> vertices(std::size(positions));
  frame result;
  for (size_t i = 0; i < vertices.size(); ++i) {
    glm::mat4 skin(0.f);
    for (int k = 0; k < 4; ++k)
      skin += matrices[bones[i][k]] * weights[i][k];
    auto p = glm::vec3(skin * glm::vec4(glm::make_vec3(positions[i]), 1));
    auto n =
        glm::normalize(glm::transpose(glm::inverse(glm::mat3(skin))) * glm::make_vec3(normals[i]));
    if (!std::isfinite(glm::dot(p, p)) || !std::isfinite(glm::dot(n, n)))
      throw std::runtime_error("角色顶点变形无效");
    result.radius = std::max(result.radius, glm::length(p));
    vertices[i] = {p.x, p.y, p.z, n.x, n.y, n.z, texcoords[i][0], texcoords[i][1]};
  }
  result.vertices.reserve(std::size(indices) * 8);
  for (auto& index : indices) {
    auto& v = vertices[index[0]];
    result.vertices.insert(result.vertices.end(), v.begin(), v.end());
  }
  return result;
}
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
