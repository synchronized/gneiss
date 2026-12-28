// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/infrastructure/io/http.h>
namespace gneiss::io {
namespace {
struct remote final : io::source {
  std::shared_ptr<const http_transport> transport;
  std::string url, etag;
  std::uint64_t size{};
  io::read_task read_some(std::uint64_t offset, std::size_t count, priority) const override {
    auto response = co_await transport->fetch(url, etag, offset, count);
    if (!response)
      co_return caors::unexpected{response.error()};
    if (response->status == 416)
      co_return caors::unexpected{error::range};
    if (response->status == 412)
      co_return caors::unexpected{error::version};
    if (response->status == 200)
      co_return caors::unexpected{error::unsupported};
    if (response->status != 206)
      co_return caors::unexpected{error::failed};
    if (response->etag != etag)
      co_return caors::unexpected{error::version};
    auto expected = "bytes " + std::to_string(offset) + "-" + std::to_string(offset + (count - 1)) +
                    "/" + std::to_string(size);
    if (response->range != expected || response->body.view().size() != count)
      co_return caors::unexpected{error::range};
    co_return std::move(response->body);
  }
};
}
file_handle remote_file(runtime& owner, std::string url, std::string tag, std::uint64_t size,
                        std::shared_ptr<const http_transport> transport) {
  if (!transport)
    return {};
  auto backend = std::make_shared<remote>();
  backend->transport = std::move(transport);
  backend->url = std::move(url);
  backend->etag = std::move(tag);
  backend->size = size;
  return {owner.state(), backend, size};
}
}
