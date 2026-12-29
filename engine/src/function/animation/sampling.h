// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <glm/mat4x4.hpp>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/base/maths/soa_transform.h>
#include <span>
#include <vector>

namespace gneiss::animation {
// 每个实例独占一个采样缓存。片段只读，换版或销毁前须先重置缓存。
// 父关节先于子关节，根用 -1。输出由调用方持有，不借用采样缓存。
class sampler {
public:
  explicit sampler(int joints);
  void reset();
  bool sample(const ozz::animation::Animation& clip, double seconds, std::span<const int> parents,
              std::span<glm::mat4> model);

private:
  ozz::animation::SamplingJob::Context context_;
  std::vector<ozz::math::SoaTransform> locals_;
};
}
