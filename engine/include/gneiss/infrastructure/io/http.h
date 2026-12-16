// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/platform/detection.h>
#include <gneiss/infrastructure/io/file.h>
#include <string>
namespace gneiss::io {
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
#if CAORS_PLATFORM_WEB
// 仅限浏览器主线程。由宿主持续让出事件循环，直到响应和撤销回调完成。
std::shared_ptr<const http_transport> browser_fetch(io::runtime&);
#endif
file_handle remote_file(runtime& owner, std::string url, std::string etag, std::uint64_t size,
                        std::shared_ptr<const http_transport> transport);
}
