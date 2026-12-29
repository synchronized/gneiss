// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "sampling.h"
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <ozz/animation/runtime/animation.h>

namespace gneiss::animation {
sampler::sampler(int joints)
    : context_(joints), locals_(joints > 0 ? (static_cast<std::size_t>(joints) + 3) / 4 : 0) {}
void sampler::reset() { context_.Invalidate(); }
bool sampler::sample(const ozz::animation::Animation& clip, double seconds,
                     std::span<const int> parents, std::span<glm::mat4> matrices) {
  if (clip.num_tracks() <= 0 || static_cast<std::size_t>(clip.num_tracks()) != parents.size() ||
      matrices.size() != parents.size() || !std::isfinite(seconds) || !(clip.duration() > 0))
    return false;
  for (std::size_t i = 0; i < parents.size(); ++i)
    if (parents[i] < -1 || (parents[i] >= 0 && static_cast<std::size_t>(parents[i]) >= i))
      return false;
  ozz::animation::SamplingJob job;
  job.context = &context_;
  job.animation = &clip;
  double cycle = seconds / clip.duration();
  if (!std::isfinite(cycle))
    return false;
  job.ratio = static_cast<float>(cycle - std::floor(cycle));
  job.output = {locals_.data(), locals_.size()};
  if (!job.Run())
    return false;
  for (std::size_t i = 0; i < parents.size(); ++i) {
    auto& local = locals_[i / 4];
    auto lane = [i](auto axis) {
      float values[4];
      ozz::math::StorePtrU(axis, values);
      return values[i % 4];
    };
    auto q = local.rotation;
    auto m = glm::mat4_cast(glm::normalize(glm::quat(lane(q.w), lane(q.x), lane(q.y), lane(q.z))));
    auto t = local.translation;
    m[3] = {lane(t.x), lane(t.y), lane(t.z), 1};
    m[0] *= lane(local.scale.x);
    m[1] *= lane(local.scale.y);
    m[2] *= lane(local.scale.z);
    int p = parents[i];
    matrices[i] = p < 0 ? m : matrices[static_cast<std::size_t>(p)] * m;
  }

  return true;
}
}
