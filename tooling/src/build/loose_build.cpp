// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <algorithm>
#include <array>
#include <fstream>
#include <gneiss/engine/asset/builtin_loaders.hpp>
#include <gneiss/engine/asset/type_guids.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/view.hpp>
#include <gneiss/tooling/build/loose_build.hpp>
#include <gneiss/tooling/import/asset_sidecar.hpp>

namespace gneiss::tooling {
namespace {
namespace fs = std::filesystem;
std::string diagnostic(const fs::path& path, std::string_view text) {
  const auto utf8 = path.generic_u8string();
  return std::string(utf8.begin(), utf8.end()) + "：" + std::string(text);
}

// 独占的暂存目录同时只含一个封闭文件；失败只清理本次创建的路径。
struct staging_area {
  fs::path directory;
  fs::path file;
  ~staging_area() {
    std::error_code ignored;
    fs::remove(file, ignored);
    fs::remove(directory, ignored);
  }
};
result<asset::loose_object, std::string> hash_file(const fs::path& source, std::ostream* copy) {
  std::ifstream input(source, std::ios::binary);
  if (!input)
    return diagnostic(source, "打开文件失败");
  sha256_builder sha;
  std::uint64_t size{};
  std::array<char, 64 * 1024> buffer;
  while (input) {
    input.read(buffer.data(), buffer.size());
    const auto n = input.gcount();
    if (copy && !copy->write(buffer.data(), n))
      return diagnostic(source, "写入临时文件失败");
    const auto slice = std::span{buffer}.first(static_cast<std::size_t>(n));
    sha.update(std::as_bytes(slice));
    size += slice.size();
  }
  if (!input.eof() || input.bad())
    return diagnostic(source, "读取文件失败");
  return asset::loose_object{size, sha.digest()};
}

result<void, std::string> publish_object(const fs::path& output, const fs::path& staged,
                                         const asset::loose_object& object) {
  const auto target = output / object.path();
  std::error_code ec;
  fs::create_hard_link(staged, target, ec);
  if (ec) {
    if (ec != std::errc::file_exists || !fs::is_regular_file(fs::symlink_status(target, ec)))
      return diagnostic(target, "发布不可变对象失败");
    auto existing = hash_file(target, nullptr);
    if (!existing || existing->digest != object.digest || existing->size != object.size)
      return diagnostic(target, "已有对象的大小或摘要不匹配");
  }
  // 复用暂存路径前先解除链接；直接截断会改写已发布的对象。
  if (!fs::remove(staged, ec))
    return diagnostic(staged, "解除临时链接失败");
  return {};
}

bool write_file(const fs::path& path, std::span<const std::byte> bytes) {
  std::ofstream stream(path, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  stream.close();
  return stream.good();
}

// 从已暂存的同一版本解码有类型的槽位，再通过引用能力读取。构建端和运行时使用同一作者 Schema。
// 作者材质由值对象与固定数组组成；逻辑位置的 get() 也可持有按值 getter 的结果。
result<void, std::string> collect_material_textures(const meta::const_instance& field,
                                                    std::vector<guid>& dependencies) {
  if (auto reference = field.capability<asset::cap::reference>()) {
    if (field.type().capability<asset::cap::reference>().target_type().guid() !=
        asset::texture_type_guid)
      return std::string{"材质引用目标不是纹理"};
    auto id = reference->get();
    if (!id)
      return std::string{"无法读取材质引用"};
    if (*id)
      dependencies.push_back(*id);
    return {};
  }
  const auto visit = [&](result<meta::const_value_ref> location) -> result<void, std::string> {
    if (!location)
      return std::string{"无法定位材质字段"};
    auto value = location->get();
    if (!value)
      return std::string{"无法读取材质字段"};
    return collect_material_textures(value->try_borrow_const(), dependencies);
  };
  if (auto object = field.capability<meta::cap::object>()) {
    for (const auto property : object->properties()) {
      auto status = visit(object->member(property.id()));
      if (!status)
        return status;
    }
  } else if (auto sequence = field.as_sequence()) {
    for (std::size_t i = 0; i < sequence->size(); ++i) {
      auto status = visit(sequence->element(i));
      if (!status)
        return status;
    }
  }
  return {};
}
result<std::vector<guid>, std::string> material_dependencies(const fs::path& staged,
                                                             const meta::registry_ref& registry) {
  std::ifstream stream(staged, std::ios::binary);
  std::string text(std::istreambuf_iterator<char>{stream}, {});
  if (!stream.is_open() || stream.bad())
    return std::string{"无法读取已暂存材质"};
  const auto source = asset::decode_material_source(registry, std::as_bytes(std::span{text}));
  if (!source) {
    const auto& issue = source.error();
    return "材质解码失败：" + issue.path + " " + issue.message;
  }
  std::vector<guid> dependencies;
  auto collected = collect_material_textures(meta::view(registry, *source), dependencies);
  if (!collected)
    return collected.error();
  std::ranges::sort(dependencies);
  dependencies.erase(std::unique(dependencies.begin(), dependencies.end()), dependencies.end());
  return dependencies;
}
result<asset::loose_object, std::string>
publish_sources(const fs::path& source, const fs::path& output, const asset_source_map& sources) {
  std::error_code ec;
  fs::create_directories(output / "objects", ec);
  if (ec)
    return diagnostic(output, "创建输出目录失败");
  guid nonce;
  try {
    nonce = guid::generate();
  } catch (const std::exception&) {
    return diagnostic(output, "无法分配临时目录名");
  }
  const auto directory = output / (".build-" + nonce.string());
  if (!fs::create_directory(directory, ec))
    return diagnostic(directory, "创建暂存目录失败");
  const staging_area staging{directory, directory / "staged"};
  const auto registry_types = asset::create_builtin_loader_registry();
  if (!registry_types)
    return diagnostic(source, "无法初始化材质类型表");
  std::vector<asset::loose_entry> entries;
  entries.reserve(sources.size());
  for (const auto& [id, item] : sources) {
    std::ofstream staged(staging.file, std::ios::binary);
    auto object = hash_file(source / item.path, &staged);
    staged.close();
    if (!object)
      return object.error();
    if (!staged || object->size == 0)
      return diagnostic(item.path, "空源文件或暂存写入失败");
    std::vector<guid> required;
    if (item.encoding == asset::loose_encoding::material_json) {
      auto refs = material_dependencies(staging.file, *registry_types);
      if (!refs)
        return diagnostic(item.path, refs.error());
      required = std::move(*refs);
      for (const auto target : required) {
        const auto found = sources.find(target);
        if (found == sources.end())
          return diagnostic(item.path, "纹理身份未登记：" + target.string());
        if (found->second.encoding == asset::loose_encoding::material_json)
          return diagnostic(item.path, "引用目标不是纹理：" + target.string());
      }
    }
    const auto published = publish_object(output, staging.file, *object);
    if (!published)
      return published.error();
    const auto type = item.encoding == asset::loose_encoding::material_json
                          ? asset::material_type_guid
                          : asset::texture_type_guid;
    entries.push_back({id, type, 1, item.encoding, *object, std::move(required)});
  }
  const auto bytes = asset::encode_loose_registry(entries);
  if (!bytes || !write_file(staging.file, *bytes))
    return diagnostic(staging.file, "索引编码或写入失败");
  asset::loose_object registry{bytes->size(), sha256(*bytes)};
  const auto published = publish_object(output, staging.file, registry);
  if (!published)
    return published.error();
  const auto manifest = asset::encode_loose_manifest(registry);
  if (!write_file(staging.file, std::as_bytes(std::span{manifest})))
    return diagnostic(staging.file, "写入 Manifest 失败");
  fs::rename(staging.file, output / "manifest.json", ec);
  if (ec)
    return diagnostic(output, "替换 Manifest 失败：" + ec.message());
  return registry;
}
} // namespace
result<asset::loose_object, std::string> build_loose_assets(const fs::path& source,
                                                            const fs::path& output) {
  const auto sources = scan_asset_sources(source);
  if (!sources)
    return sources.error();
  return publish_sources(source, output, *sources);
}
result<guid, std::string> build_project_material(const fs::path& root, const fs::path& relative) {
  const auto sources = scan_asset_sources(root, source_selection::registered);
  if (!sources)
    return sources.error();
  const auto material = std::ranges::find_if(*sources, [&](const auto& item) {
    return item.second.path == relative &&
           item.second.encoding == asset::loose_encoding::material_json;
  });
  if (material == sources->end())
    return diagnostic(relative, "未登记的材质");
  auto published = publish_sources(root, root / asset::project_loose_directory, *sources);
  if (!published)
    return published.error();
  return material->first;
}
} // namespace gneiss::tooling
