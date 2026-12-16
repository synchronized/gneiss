// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/infrastructure/vfs/directory.h>
namespace gneiss::vfs {
namespace {
bool safe_component(std::string name) {
  if (name.empty() || name.back() == '.' || name.back() == ' ' ||
      name.find_first_of("<>:\"|?*\\/") != name.npos)
    return false;
  name = name.substr(0, name.find('.'));
  while (!name.empty() && name.back() == ' ')
    name.pop_back();
  for (auto& c : name)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  if (name == "CON" || name == "PRN" || name == "AUX" || name == "NUL" || name == "CONIN$" ||
      name == "CONOUT$")
    return false;
  if (name.starts_with("COM") || name.starts_with("LPT")) {
    auto n = name.substr(3);
    if ((n.size() == 1 && n[0] >= '0' && n[0] <= '9') || n == "¹" || n == "²" || n == "³")
      return false;
  }
  return true;
}
}

struct directory_source final : provider {
  io::native_loop::opener submit;
  std::filesystem::path root;
  std::size_t limit{};
  vfs::open_task open(std::string path) const override {
    auto local = vfs::relative_path(path);
    if (!local || *local != path)
      co_return caors::unexpected{error::invalid};
    for (std::size_t i = 0; i < path.size();) {
      auto end = path.find('/', i);
      if (!safe_component(path.substr(i, end - i)))
        co_return caors::unexpected{error::invalid};
      if (end == path.npos)
        break;
      i = end + 1;
    }

    auto full = (root / std::filesystem::path{std::u8string(path.begin(), path.end())}).u8string();
    co_return co_await submit(std::string(full.begin(), full.end()), limit);
  }
};
mount_source directory(io::native_loop& loop, std::filesystem::path root, std::size_t limit) {
  if (!root.is_absolute() || root.native().find(std::filesystem::path::value_type{}) !=
                                 std::filesystem::path::string_type::npos)
    return {};
  auto provider = std::make_shared<directory_source>();
  provider->submit = loop.open_file();
  provider->root = std::move(root);
  provider->limit = limit;
  return provider;
}
} // namespace gneiss::vfs
