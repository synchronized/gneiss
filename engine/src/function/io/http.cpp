// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/io/http.hpp"
namespace gneiss::vfs {
namespace {
std::string encode(std::string_view path) {
  constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : path) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        std::string_view{"-._~/"}.find(c) != std::string_view::npos)
      out += static_cast<char>(c);
    else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}
struct remote final : io::source {
  std::shared_ptr<const http_transport> transport;
  std::string url, etag;
  std::uint64_t size{};
  io::read_task read_some(std::uint64_t offset, std::size_t count) const override {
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
result<mount_source> http(io::runtime& runtime, std::string base, std::vector<http_entry> manifest,
                          std::shared_ptr<const http_transport> transport) {
  bool allowed = base.starts_with("https://") && base.size() > 8 && base[8] != '/';
#if defined(__EMSCRIPTEN__)
  allowed = allowed || (base.starts_with('/') && !base.starts_with("//"));
#endif
  if (!transport || !allowed || base.find_first_of("?#\\@ \r\n\t") != base.npos ||
      base.find('\0') != base.npos)
    return caors::unexpected{error::invalid};
  if (!base.ends_with('/'))
    base += '/';
  auto out = std::make_shared<file_index>();
  for (auto& item : manifest) {
    auto path = relative_path(item.path);
    if (!path || item.etag.size() < 2 || item.etag.front() != '"' || item.etag.back() != '"')
      return caors::unexpected{error::invalid};
    auto tag = std::string_view{item.etag}.substr(1, item.etag.size() - 2);
    for (unsigned char c : tag)
      if (c < 33 || c == 127 || c == '"')
        return caors::unexpected{error::invalid};
    auto source = std::make_shared<remote>();
    source->transport = transport;
    source->url = base + encode(*path);
    source->size = item.size;
    source->etag = std::move(item.etag);
    if (!out->files.emplace(*path, file_handle{runtime.state(), source, item.size}).second)
      return caors::unexpected{error::invalid};
  }
  return mount_source{out};
}
} // namespace gneiss::vfs
