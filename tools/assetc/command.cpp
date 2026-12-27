// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "identity.h"
#include "media_import.h"
#include "publish.h"
#include <algorithm>
#include <array>
#include <caors/serialization/json.h>
#include <charconv>
#include <filesystem>
#include <gneiss/resource/scene/document.h>
#include <iostream>

namespace {
using namespace gneiss;
namespace fs = std::filesystem;
namespace tools = asset::tools;
template <class T> bool number(std::string_view arg, T& value) {
  auto [p, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), value);
  return ec == std::errc{} && p == arg.data() + arg.size();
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
std::optional<scene::author_document> author_scene(const std::string& bytes) {
  auto value = caors::serialization::json::decode(bytes);
  if (!value)
    return {};
  auto doc = scene::read_document(*value);
  if (!doc || doc->kind != scene::document_kind::scene)
    return {};
  return std::move(*doc);
}

// 输入顺序不影响模板查找。只展开作者文档，运行时场景继续由原加载器验证。
bool expand_scenes(std::vector<tools::source_input>& inputs,
                   const reflection_generation& generation, std::size_t budget) {
  // 按最终场景大小结算，避免先展开较大的场景时误占其他场景即将释放的预算。
  for (const auto& input : inputs)
    if (input.domain == tools::kind::scene_graph)
      budget += input.json.size();
  std::optional<scene::prefab_library> library;
  for (auto& input : inputs) {
    if (input.domain != tools::kind::scene_graph)
      continue;
    auto doc = author_scene(input.json);
    if (!doc) {
      if (input.json.size() > budget)
        return false;
      budget -= input.json.size();
      continue;
    }
    auto current = scene::migrate_document(*doc, generation);
    if (!current)
      return false;
    if (!library) {
      library.emplace();
      auto plan = generation.plan<scene::prefab_asset>();
      if (!plan)
        return false;
      for (const auto& source : inputs) {
        if (source.domain != tools::kind::prefab)
          continue;
        const auto& bytes = source.group ? source.group->prefabs.at(source.asset_id) : source.json;
        auto value = caors::serialization::json::decode(bytes);
        if (!value)
          return false;
        auto restored = plan->construct(*value);
        if (!restored)
          return false;
        auto* prefab = restored->try_cast<scene::prefab_asset>();
        auto [it, added] = library->try_emplace(source.asset_id);
        if (!prefab || !added)
          return false;
        it->second.contents.objects = std::move(prefab->objects);
      }
    }
    auto expanded =
        tools::scene_source(input.source_id, input.asset_id, current->contents, *library);
    if (!expanded || expanded->json.size() > budget || expanded->json.size() > (16u << 20))
      return false;
    budget -= expanded->json.size();
    input = std::move(*expanded);
  }
  return true;
}

int run(int argc, char** argv, register_project extend, tools::shader_importer importer) {
  caors::guid pbr_template{};
  if (argc >= 3 && std::string_view(argv[1]) == "--pbr") {
    auto id = caors::guid::parse(argv[2]);
    if (!id || !*id)
      return 2;
    pbr_template = *id;
    argc -= 2;
    argv += 2;
  }
  const bool inspect = argc == 3 && std::string_view(argv[1]) == "--inspect-glb";
  const bool sync = (argc == 3 || argc == 4) && std::string_view(argv[1]) == "--sync-glb";
  if (inspect || sync || (argc == 3 && std::string_view(argv[1]) == "--init-glb")) {
    auto path = fs::path(argv[2]);
    path += ".meta";
    tools::identities previous;
    if (sync || inspect) {
      auto bytes = tools::read_input(path, 1u << 20);
      auto old = bytes ? tools::parse_identities(*bytes) : std::nullopt;
      if (!old || fs::exists(path.string() + ".pending") || old->entries.empty() ||
          !std::ranges::all_of(old->entries, [](const auto& row) {
            return row.first.starts_with("glb.mesh.") || row.first.starts_with("glb.image.") ||
                   row.first.starts_with("glb.material.") || row.first.starts_with("glb.prefab.");
          })) {
        std::cerr << "同步需要已有的 GLB 多资产身份文件\n";
        return 1;
      }
      previous = std::move(*old);
    }
    if (previous.pbr_template && pbr_template && previous.pbr_template != pbr_template) {
      std::cerr << "不能在重导入时替换既有 PBR 模板\n";
      return 1;
    }
    auto data = tools::read_input(argv[2], 16u << 20);
    if (!data)
      return 1;
    if (inspect) {
      auto report = tools::inspect_glb(*data, previous, pbr_template);
      if (!report)
        return 1;
      std::cout << *report;
      return std::cout ? 0 : 1;
    }
    std::optional<std::string> mapping;
    if (argc == 4) {
      mapping = tools::read_input(argv[3], 1u << 20);
      if (!mapping)
        return 1;
    }
    auto group = tools::import_glb(*data, previous, mapping, pbr_template);
    if (!group) {
      std::cerr << "GLB 输入或身份匹配失败 " << explain(group.error()) << "\n";
      if (pbr_template || previous.pbr_template)
        std::cerr << "请检查单面金属粗糙度材质、遮罩限制、UV0、寻址与过滤方式\n";
      if (sync)
        std::cerr << "可用 --inspect-glb 检查当前版本，确认每个 ? 对应的旧资产 GUID 或 "
                     "new，删除须显式填写 remove GUID\n";
      return 1;
    }
    const auto& next = (*group)->metadata;
    // 日志核对旧映射。写入前另行核对解析期间源文件没有变化。
    if (tools::read_input(argv[2], data->size()) != data) {
      std::cerr << "导入期间 GLB 已变化，请重试\n";
      return 1;
    }
    if (next == previous)
      return 0;
    if (!tools::stage_identity(path, previous, next) || !tools::recover_identity(path)) {
      std::cerr << "无法写入 GLB 身份，请检查已有文件或未完成的日志\n";
      return 1;
    }
    return 0;
  }
  if (pbr_template)
    return 2;
  const bool graph = argc == 3 && std::string_view(argv[1]) == "--init-scene";
  const bool prefab = argc == 3 && std::string_view(argv[1]) == "--init-prefab";
  const bool wav = argc == 3 && std::string_view(argv[1]) == "--init-audio";
  const bool mesh_input = argc == 3 && std::string_view(argv[1]) == "--init-mesh";
  const bool image_input = argc == 3 && std::string_view(argv[1]) == "--init-texture";
  const bool material = argc == 3 && std::string_view(argv[1]) == "--init-physics";
  if (argc == 3 &&
      (graph || prefab || mesh_input || image_input || wav || material ||
       std::string_view(argv[1]) == "--init" || std::string_view(argv[1]) == "--recover")) {
    auto path = fs::path(argv[2]);
    path += ".meta";
    if (graph || prefab || mesh_input || image_input || wav || material ||
        std::string_view(argv[1]) == "--init") {
      auto json = tools::read_input(argv[2], 16u << 20);
      auto generation = build_generation(extend);
      if (!json || !generation || (graph && fs::exists(std::string(argv[2]) + ".pending")) ||
          (!(graph && author_scene(*json)) &&
           !((graph || prefab)
                 ? bool(generation->loaders
                            .find(graph ? scene::scene_asset::type : scene::prefab_asset::type)
                            ->ops.build()(*generation, std::as_bytes(std::span{*json}),
                                          asset::encoding::json))
             : mesh_input  ? bool(tools::import_mesh(*json))
             : wav         ? bool(tools::import_wav(*json))
             : image_input ? bool(tools::import_texture(*json))
             : material    ? bool(read_material(*generation, std::as_bytes(std::span{*json}),
                                                asset::encoding::json))
                           : bool(read_scene(*generation, *json))))) {
        std::cerr << "初始化需要与类型匹配的有效输入\n";
        return 1;
      }
      const std::array<std::string, 1> keys{graph         ? "scene_graph"
                                            : prefab      ? "prefab"
                                            : mesh_input  ? "mesh"
                                            : wav         ? "audio"
                                            : image_input ? "texture"
                                            : material    ? "physics_material"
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
  std::map<caors::guid, tools::identities> shaders;
  std::vector<tools::source_input> sources;
  std::vector<tools::captured> inputs;
  std::size_t budget = 128u << 20;
  for (int i = 5; i < argc; ++i) {
    auto json = tools::read_input(argv[i], std::min<std::size_t>(16u << 20, budget));
    auto meta = std::string(argv[i]) + ".meta";
    auto sidecar = tools::read_input(meta, 1u << 20);
    auto identity = sidecar ? tools::parse_identities(*sidecar) : std::nullopt;
    static const std::map<std::string, tools::kind> roles{
        {"scene", tools::kind::scene},
        {"scene_graph", tools::kind::scene_graph},
        {"prefab", tools::kind::prefab},
        {"mesh", tools::kind::geometry},
        {"audio", tools::kind::audio},
        {"texture", tools::kind::image},
        {"physics_material", tools::kind::material},
        {"material", tools::kind::render_material},
        {"material_template", tools::kind::render_template},
        {"shader", tools::kind::shader}};
    auto active = [](const auto& row) { return !row.second.removed; };
    if (json && identity && !fs::exists(meta + ".pending") &&
        std::ranges::any_of(identity->entries,
                            [](const auto& pair) { return pair.first.starts_with("glb."); })) {
      auto group = tools::import_glb(*json, *identity);
      if (!group || (*group)->metadata != *identity) {
        std::cerr << "GLB 子资产与身份文件不一致或输入无效 " << argv[i] << "\n";
        return 1;
      }
      if ((*group)->bytes > budget)
        return 1;
      budget -= (*group)->bytes;
      inputs.push_back({argv[i], (*group)->source_digest, tools::digest(*sidecar)});
      for (auto& [key, row] : identity->entries)
        if (!row.removed)
          sources.push_back({identity->source,
                             row.asset,
                             {},
                             {},
                             key.starts_with("glb.prefab.")     ? tools::kind::prefab
                             : key.starts_with("glb.mesh.")     ? tools::kind::geometry
                             : key.starts_with("glb.material.") ? tools::kind::render_material
                                                                : tools::kind::image,
                             *group});
      continue;
    }
    if (!json || !identity || fs::exists(meta + ".pending") ||
        std::ranges::count_if(identity->entries, active) != 1) {
      std::cerr << "无法读取完整资产或身份文件 " << argv[i] << "\n";
      return 1;
    }
    const auto& [role, mapping] = *std::ranges::find_if(identity->entries, active);
    auto kind = roles.find(role);
    if (kind == roles.end() || (!importer && (kind->second == tools::kind::shader ||
                                              kind->second == tools::kind::render_material ||
                                              kind->second == tools::kind::render_template))) {
      std::cerr << "当前工具配置不支持资产类型 " << role << "\n";
      return 1;
    }
    if (kind->second == tools::kind::scene_graph && fs::exists(std::string(argv[i]) + ".pending")) {
      std::cerr << "场景文档有未恢复的写入日志\n";
      return 1;
    }
    budget -= json->size();
    inputs.push_back({argv[i], tools::digest(*json), tools::digest(*sidecar)});
    sources.push_back({identity->source, mapping.asset, std::move(*json), {}, kind->second});
    if (sources.back().domain == tools::kind::shader)
      shaders.emplace(sources.back().asset_id, std::move(*identity));
  }
  tools::shader_planner plan;
  if (importer)
    plan = [&](const auto& item, const auto& requests) {
      return importer(item, requests, shaders.at(item.asset_id));
    };
  auto types = build_generation(extend);
  if (!types || !expand_scenes(sources, *types, budget)) {
    std::cerr << "场景展开失败，请检查文档版本、Prefab 输入与覆盖目标\n";
    return 1;
  }
  tools::cooker cooker{types, std::move(plan)};
  auto result = cooker.cook(sources, settings, generation);
  if (!result) {
    std::cerr << "资产构建失败 " << explain(result.error()) << "\n";
    return 1;
  }
  if (!tools::publish(argv[4], *result, inputs, per_file)) {
    std::cerr << "输出目录已存在或写入校验失败\n";
    return 1;
  }
  return 0;
}
}
int gneiss::asset::tools::command(int argc, char** argv, register_project extend,
                                  tools::shader_importer importer) {
  try {
    return run(argc, argv, extend, std::move(importer));
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
