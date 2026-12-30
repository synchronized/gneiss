// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <glm/mat4x4.hpp>
#include <memory>
#include <vector>

namespace knight {
struct influence {
  std::array<unsigned, 4> joints;
  std::array<float, 4> weights;
};
// 按网格展开后的三角形顺序返回绑定，调用方只在几何上传时取一次。
std::vector<influence> binding();
struct frame {
  std::array<glm::mat4, 41> matrices{};
  float radius{};
};
// 两个实例各有独立的采样缓存。片段和绑定为只读，采样在模拟线程串行执行。
class players {
public:
  players();
  ~players();
  std::array<frame, 2> sample(double seconds, bool walking_pair = false, bool second = true);

private:
  struct state;
  std::unique_ptr<state> data_;
};
}
