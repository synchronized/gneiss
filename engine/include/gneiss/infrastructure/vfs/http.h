// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/infrastructure/io/http.h>
#include <gneiss/infrastructure/vfs/vfs.h>

namespace gneiss::vfs {
// 已校验清单中的不可变远端对象。路径相对挂载根，版本是带双引号的强 ETag。
struct http_entry {
  std::string path;
  std::uint64_t size;
  std::string etag;
};
result<mount_source> http(io::runtime&, std::string base, std::vector<http_entry> manifest,
                          std::shared_ptr<const io::http_transport> transport);
} // namespace gneiss::vfs
