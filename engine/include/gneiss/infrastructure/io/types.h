// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

namespace gneiss::io {
/// 文件操作失败原因。
enum class error {
  invalid,
  not_found,
  closed,
  cancelled,
  range,
  truncated,
  limit,
  budget,
  failed,
  unsupported,
  version,
  busy
};
// 仅提示排队顺序，不影响接纳、在途操作和完成顺序。
enum class priority { background, normal, urgent };
struct file_capabilities {
  bool known_size{}, random_access{}, read_all{};
};
}
