// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <charconv>
#include <gneiss/infrastructure/vfs/vfs.h>

namespace gneiss::vfs {
namespace {
bool number(std::string_view& row, std::uint64_t& value) {
  auto end = row.find('\t');
  if (end == row.npos || !end)
    return false;
  auto parsed = std::from_chars(row.data(), row.data() + end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != row.data() + end)
    return false;
  row.remove_prefix(end + 1);
  return true;
}
}
caors::task<result<mount_source>> package_async(file_handle parent, file_handle index) {
  if (!parent.valid() || !parent.size())
    co_return caors::unexpected{error::invalid};
  if (!parent.capabilities().random_access)
    co_return caors::unexpected{error::unsupported};
  auto buffer = co_await index.read_all_async(1u << 20);
  if (!buffer)
    co_return caors::unexpected{buffer.error()};
  // 内部只读索引，按字节解析十进制偏移、长度及 UTF-8 局部路径。
  constexpr std::string_view header = "GNEISS-VFS-1\n";
  auto bytes = buffer->view();
  if (bytes.size() < header.size())
    co_return caors::unexpected{error::truncated};
  std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
  if (!text.starts_with(header))
    co_return caors::unexpected{error::invalid};
  text.remove_prefix(header.size());
  std::vector<package_entry> entries;
  auto token = co_await caors::this_coro::cancellation_token{};
  while (!text.empty()) {
    if (token.stop_requested())
      co_return caors::unexpected{error::cancelled};
    if (entries.size() >= 16384)
      co_return caors::unexpected{error::limit};
    auto end = text.find('\n');
    if (end == text.npos)
      co_return caors::unexpected{error::truncated};
    auto row = text.substr(0, end);
    text.remove_prefix(end + 1);
    package_entry item{};
    if (!number(row, item.offset) || !number(row, item.length) || row.empty())
      co_return caors::unexpected{error::invalid};
    item.path = row;
    entries.push_back(std::move(item));
  }
  co_return package(parent, entries);
}
} // namespace gneiss::vfs
