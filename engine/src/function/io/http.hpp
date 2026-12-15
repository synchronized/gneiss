// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/io/vfs.hpp"

namespace gneiss::vfs {
// 已校验清单中的不可变远端对象。路径相对挂载根，版本是带双引号的强 ETag。
struct http_entry {
  std::string path;
  std::uint64_t size;
  std::string etag;
};
struct http_response {
  int status;
  std::string range;
  std::string etag;
  io::bytes body;
};
struct http_transport {
  virtual ~http_transport() = default;
  // 传输实现须拒绝重定向和内容变换，按 count 限制接收字节，并传递 If-Match。
  virtual caors::task<result<http_response>>
  fetch(std::string url, std::string etag, std::uint64_t offset, std::size_t count) const = 0;
};
#if defined(__EMSCRIPTEN__)
// 仅限浏览器主线程。由宿主持续让出事件循环，直到响应和撤销回调完成。
std::shared_ptr<const http_transport> browser_fetch(io::runtime&);
#endif
result<mount_source> http(io::runtime&, std::string base, std::vector<http_entry> manifest,
                          std::shared_ptr<const http_transport> transport);
} // namespace gneiss::vfs
