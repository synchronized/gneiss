// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <memory>
#include <vector>

namespace knight {
struct frame {
  std::vector<float> vertices;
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
