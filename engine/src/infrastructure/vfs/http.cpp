// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/platform/detection.h>
#include <gneiss/infrastructure/vfs/http.h>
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
}
result<mount_source> http(io::runtime& runtime, std::string base, std::vector<http_entry> manifest,
                          std::shared_ptr<const io::http_transport> transport) {
  bool allowed = base.starts_with("https://") && base.size() > 8 && base[8] != '/';
#if CAORS_PLATFORM_WEB
  allowed = allowed || (base.starts_with('/') && !base.starts_with("//"));
#endif
  if (!transport || !allowed || base.find_first_of("?#\\@ \r\n\t") != base.npos ||
      base.find('\0') != base.npos)
    return caors::unexpected{error::invalid};
  if (!base.ends_with('/'))
    base += '/';
  file_index::entries out;
  for (auto& item : manifest) {
    auto path = relative_path(item.path);
    if (!path || item.etag.size() < 2 || item.etag.front() != '"' || item.etag.back() != '"')
      return caors::unexpected{error::invalid};
    auto tag = std::string_view{item.etag}.substr(1, item.etag.size() - 2);
    for (unsigned char c : tag)
      if (c < 33 || c == 127 || c == '"')
        return caors::unexpected{error::invalid};
    auto file =
        io::remote_file(runtime, base + encode(*path), std::move(item.etag), item.size, transport);
    if (!out.emplace(*path, std::move(file)).second)
      return caors::unexpected{error::invalid};
  }
  return mount_source{std::make_shared<file_index>(std::move(out))};
}
} // namespace gneiss::vfs
