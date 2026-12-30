// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "player.h"
#include <fstream>
#include <iomanip>
#include <limits>

// 两个后端使用同一时刻、同一份原生采样结果，隔离采样与着色器误差。
int main(int argc, char** argv) {
  if (argc != 2)
    return 1;
  std::ofstream out(argv[1]);
  out << std::scientific << std::setprecision(std::numeric_limits<float>::max_digits10)
      << "constexpr float walking_pose[][16] = {";
  auto poses = knight::players{}.sample(0.17, true);
  for (const auto& matrix : poses[0].matrices) {
    out << "{";
    for (int c = 0; c < 4; ++c)
      for (int r = 0; r < 4; ++r)
        out << matrix[c][r] << "f,";
    out << "},";
  }
  out << "};";
  out.close();
  return out ? 0 : 1;
}
