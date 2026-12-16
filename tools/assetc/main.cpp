// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.hpp"
#include "media_import.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace gneiss;
namespace fs = std::filesystem;
namespace tools = asset::tools;
template <class T> bool number(std::string_view arg, T& value) {
  auto [p, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), value);
  return ec == std::errc{} && p == arg.data() + arg.size();
}
std::optional<std::string> read(const fs::path& path, std::size_t limit) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file || file.tellg() < 0 || static_cast<std::uint64_t>(file.tellg()) > limit)
    return {};
  std::string bytes(static_cast<std::size_t>(file.tellg()), '\0');
  file.seekg(0);
  if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || file.peek() != EOF)
    return {};
  return bytes;
}
std::string hex(const caors::sha256_digest& digest) {
  std::string text;
  for (auto v : digest) {
    auto n = std::to_integer<unsigned>(v);
    constexpr std::string_view alphabet = "0123456789abcdef";
    text += alphabet[n >> 4];
    text += alphabet[n & 15];
  }
  return text;
}
bool write(const fs::path& file, std::span<const std::byte> data) {
  std::ofstream stream(file, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
  stream.close();
  auto verify = read(file, data.size());
  return stream && verify &&
         *caors::sha256(std::as_bytes(std::span{*verify})) == *caors::sha256(data);
}
struct captured {
  fs::path path;
  caors::sha256_digest source, metadata;
};
auto digest(const std::string& input) { return *caors::sha256(std::as_bytes(std::span{input})); }
bool publish(const fs::path& destination, const tools::bundle& bundle,
             std::span<const captured> inputs, std::size_t per_file) {
  if (fs::exists(destination) || destination.filename().empty())
    return false;
  auto nonce = caors::guid::v4();
  if (!nonce)
    return false;
  auto pending = destination.parent_path() / (".cook-" + nonce->string());
  if (!fs::create_directory(pending))
    return false;
  for (const auto& [k, entry] : bundle.products) {
    auto file = k.first.string() + "-" + std::to_string(k.second) + ".gnla";
    if (!write(pending / file, entry->loose.view()))
      return false;
  }
  if (!write(pending / "loose.gnix", bundle.loose_index.view()) ||
      !write(pending / "packed.gnix", bundle.packed_index.view()) ||
      !write(pending / "assets.gnpk", bundle.packed.view()))
    return false;
  auto& d = bundle.descriptor;
  auto manifest = "GNBUILD1\n" + hex(*caors::sha256(bundle.loose_index.view())) + "\n" +
                  std::to_string(d.size) + " " + std::to_string(d.index_size) + " " +
                  hex(d.index_digest) + " " + hex(*caors::sha256(bundle.packed.view())) + "\n";
  if (per_file) {
    auto set = tools::split_packages(bundle, per_file);
    if (!set || !write(pending / "assets.gnms", set->manifest.view()))
      return false;
    for (std::size_t i = 0; i < set->files.size(); ++i)
      if (!write(pending / ("part-" + std::to_string(i) + ".gnpk"), set->files[i].view()))
        return false;
    manifest += "GNMS1 " + std::to_string(set->files.size()) + " " +
                hex(*caors::sha256(set->manifest.view())) + "\n";
  }
  if (!write(pending / "manifest.txt", std::as_bytes(std::span{manifest})))
    return false;
  for (auto& in : inputs) {
    auto source = read(in.path, 16u << 20);
    auto meta = in.path;
    meta += ".meta";
    auto metadata = read(meta, 1u << 20);
    if (!source || !metadata || digest(*source) != in.source || digest(*metadata) != in.metadata ||
        fs::exists(meta.string() + ".pending"))
      return false;
  }
  if (fs::exists(fs::symlink_status(destination)))
    return false;
  fs::rename(pending, destination);
  return true;
}
std::string_view explain(tools::problem p) {
  using tools::problem;
  switch (p) {
  case problem::missing_port:
    return "缺少输入或必需依赖";
  case problem::wrong_type:
    return "依赖或端口类型不匹配";
  case problem::cycle:
    return "存在依赖环";
  case problem::shared_consume:
    return "共享值不能独占消费";
  case problem::invalid_input:
    return "请检查输入格式、必填字段和目标配置";
  case problem::duplicate:
    return "源或资产 GUID 冲突";
  case problem::invalid_output:
    return "产物校验失败";
  case problem::oversized:
    return "输入或产物超过大小上限";
  case problem::cancelled:
    return "操作已取消";
  }
  return "未知错误";
}
int run(int argc, char** argv) {
  const bool graph = argc == 3 && std::string_view(argv[1]) == "--init-scene";
  const bool prefab = argc == 3 && std::string_view(argv[1]) == "--init-prefab";
  const bool wav = argc == 3 && std::string_view(argv[1]) == "--init-audio";
  const bool obj = argc == 3 && std::string_view(argv[1]) == "--init-mesh";
  const bool ppm = argc == 3 && std::string_view(argv[1]) == "--init-texture";
  const bool material = argc == 3 && std::string_view(argv[1]) == "--init-physics";
  if (argc == 3 &&
      (graph || prefab || obj || ppm || wav || material || std::string_view(argv[1]) == "--init" ||
       std::string_view(argv[1]) == "--recover")) {
    auto path = fs::path(argv[2]);
    path += ".meta";
    if (graph || prefab || obj || ppm || wav || material || std::string_view(argv[1]) == "--init") {
      auto json = read(argv[2], 16u << 20);
      auto generation = build_generation();
      if (!json || !generation ||
          !((graph || prefab)
                ? bool(generation->loaders
                           .find(graph ? scene::scene_asset::type : scene::prefab_asset::type)
                           ->ops.build()(*generation, std::as_bytes(std::span{*json}),
                                         asset::encoding::json))
            : obj      ? bool(tools::import_obj(*json))
            : wav      ? bool(tools::import_wav(*json))
            : ppm      ? bool(tools::import_ppm(*json))
            : material ? bool(read_material(*generation, std::as_bytes(std::span{*json}),
                                            asset::encoding::json))
                       : bool(read_scene(*generation, *json)))) {
        std::cerr << "初始化需要与类型匹配的有效输入\n";
        return 1;
      }
      const std::array<std::string, 1> keys{graph      ? "scene_graph"
                                            : prefab   ? "prefab"
                                            : obj      ? "mesh"
                                            : wav      ? "audio"
                                            : ppm      ? "texture"
                                            : material ? "physics_material"
                                                       : "scene"};
      auto initial = tools::reconcile({}, keys);
      if (!initial || !tools::stage_identity(path, {}, *initial)) {
        std::cerr << "无法初始化身份，请检查已有文件或未完成的日志\n";
        return 1;
      }
    }
    if (!tools::recover_identity(path)) {
      std::cerr << "没有可恢复的日志或现场内容冲突\n";
      return 1;
    }
    return 0;
  }
  tools::recipe settings{};
  std::uint64_t generation{};
  if (argc > 1 && std::string_view(argv[1]) == "--deflate") {
    settings.compiler.deflate = true;
    --argc;
    ++argv;
  }
  std::size_t per_file{};
  if (argc > 2 && std::string_view(argv[1]) == "--split") {
    if (!number(argv[2], per_file) || !per_file)
      return 2;
    argc -= 2;
    argv += 2;
  }
  if (argc < 6 || !number(argv[1], settings.target.id) || !number(argv[2], generation) ||
      !generation ||
      (std::string_view(argv[3]) != "json" && std::string_view(argv[3]) != "msgpack")) {
    std::cerr << "用法 gneiss_assetc [--deflate] [--split 每包条数] <目标编号> <正版本号> "
                 "<json|msgpack> <新目录> "
                 "<源文件> ...\n";
    return 2;
  }
  if (std::string_view(argv[3]) == "json")
    settings.compiler.format = asset::encoding::json;
  std::vector<tools::source_input> sources;
  std::vector<captured> inputs;
  std::size_t budget = 128u << 20;
  for (int i = 5; i < argc; ++i) {
    auto json = read(argv[i], std::min<std::size_t>(16u << 20, budget));
    auto meta = std::string(argv[i]) + ".meta";
    auto sidecar = read(meta, 1u << 20);
    auto identity = sidecar ? tools::parse_identities(*sidecar) : std::nullopt;
    auto active = [&](const char* name) {
      return identity && identity->entries.contains(name) && !identity->entries.at(name).removed;
    };
    const auto role = active("scene_graph")        ? "scene_graph"
                      : active("prefab")           ? "prefab"
                      : active("mesh")             ? "mesh"
                      : active("audio")            ? "audio"
                      : active("texture")          ? "texture"
                      : active("physics_material") ? "physics_material"
                                                   : "scene";
    if (!json || !identity || fs::exists(meta + ".pending") || !identity->entries.contains(role) ||
        identity->entries.at(role).removed ||
        std::count_if(identity->entries.begin(), identity->entries.end(),
                      [](auto& row) { return !row.second.removed; }) != 1) {
      std::cerr << "无法读取完整资产或身份文件 " << argv[i] << "\n";
      return 1;
    }
    budget -= json->size();
    inputs.push_back({argv[i], digest(*json), digest(*sidecar)});
    sources.push_back({identity->source,
                       identity->entries.at(role).asset,
                       std::move(*json),
                       {},
                       active("scene_graph")        ? tools::kind::scene_graph
                       : active("prefab")           ? tools::kind::prefab
                       : active("mesh")             ? tools::kind::geometry
                       : active("audio")            ? tools::kind::audio
                       : active("texture")          ? tools::kind::image
                       : active("physics_material") ? tools::kind::material
                                                    : tools::kind::scene});
  }
  tools::cooker cooker{build_generation()};
  auto result = cooker.cook(sources, settings, generation);
  if (!result) {
    std::cerr << "资产构建失败 " << explain(result.error()) << "\n";
    return 1;
  }
  if (!publish(argv[4], *result, inputs, per_file)) {
    std::cerr << "输出目录已存在或写入校验失败\n";
    return 1;
  }
  return 0;
}
}
int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
