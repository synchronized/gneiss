// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "identity.h"
#include "media_import.h"
#include "publish.h"
#include <CLI/CLI.hpp>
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

int run(int argc, char** argv, register_project extend, tools::shader_factory factory) {
  CLI::App cli{
      "构建资产或管理来源身份。构建参数为 目标编号 正版本号 json|msgpack 新目录 源文件..."};
  cli.set_help_flag("-h,--help", "显示帮助");
  cli.option_defaults()->disable_flag_override();
  std::vector<std::string> args;
  cli.add_option("参数", args, "身份操作接受源文件路径，--sync-glb 可追加确认文件");
  auto* actions = cli.add_option_group("身份操作");
  actions->require_option(0, 1);
  bool inspect{}, sync{}, glb{}, graph{}, prefab{}, wav{}, mesh_input{}, image_input{}, material{},
      init{}, recover{};
  actions->add_flag("--inspect-glb", inspect, "输出 GLB 映射报告");
  actions->add_flag("--sync-glb", sync, "同步 GLB 子资产");
  actions->add_flag("--init-glb", glb, "初始化 GLB 多资产");
  actions->add_flag("--init-scene", graph, "初始化场景");
  actions->add_flag("--init-prefab", prefab, "初始化预制体");
  actions->add_flag("--init-audio", wav, "初始化音频");
  actions->add_flag("--init-mesh", mesh_input, "初始化网格");
  actions->add_flag("--init-texture", image_input, "初始化纹理");
  actions->add_flag("--init-physics", material, "初始化物理材质");
  actions->add_flag("--init", init, "初始化单网格场景");
  actions->add_flag("--recover", recover, "恢复身份日志");
  std::string pbr, split;
  auto* template_option = cli.add_option("--pbr", pbr, "GLB 材质模板 GUID");
  auto* split_option = cli.add_option("--split", split, "每包条数");
  tools::recipe settings{};
  cli.add_flag("--deflate", settings.compiler.deflate, "压缩资产");
  std::pair<std::string, std::string> validators;
  if (factory)
    cli.add_option("--slang", validators, "SPIR-V 校验器和 Tint 路径");
  try {
    cli.parse(argc, argv);
  } catch (const CLI::ParseError& error) {
    return cli.exit(error) == 0 ? 0 : 2;
  }
  const bool glb_action = inspect || sync || glb;
  const bool identity_action = glb_action || graph || prefab || wav || mesh_input || image_input ||
                               material || init || recover;
  if (identity_action &&
      ((args.size() != 1 && !(sync && args.size() == 2)) || split_option->count() ||
       settings.compiler.deflate || (factory && cli.count("--slang"))))
    return 2;
  caors::guid pbr_template{};
  if (template_option->count()) {
    auto id = caors::guid::parse(pbr);
    if (!glb_action || !id || !*id)
      return 2;
    pbr_template = *id;
  }
  if (glb_action) {
    auto path = fs::path(args[0]);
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
    auto data = tools::read_input(args[0], 16u << 20);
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
    if (args.size() == 2) {
      mapping = tools::read_input(args[1], 1u << 20);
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
    if (tools::read_input(args[0], data->size()) != data) {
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
  if (identity_action) {
    auto path = fs::path(args[0]);
    path += ".meta";
    if (!recover) {
      auto json = tools::read_input(args[0], 16u << 20);
      auto generation = build_generation(extend);
      if (!json || !generation || (graph && fs::exists(std::string(args[0]) + ".pending")) ||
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
  tools::shader_importer importer;
  if (factory && cli.count("--slang")) {
    importer = factory(validators.first, validators.second);
  }
  std::uint64_t generation{};
  std::size_t per_file{};
  if (split_option->count() && (!number(split, per_file) || !per_file))
    return 2;
  if (args.size() < 5 || !number(args[0], settings.target.id) || !number(args[1], generation) ||
      !generation || (args[2] != "json" && args[2] != "msgpack")) {
    std::cerr << "用法 gneiss_assetc [--deflate] [--split 每包条数] <目标编号> <正版本号> "
                 "<json|msgpack> <新目录> "
                 "<源文件> ...\n";
    return 2;
  }
  if (args[2] == "json")
    settings.compiler.format = asset::encoding::json;
  std::map<caors::guid, tools::identities> shaders;
  std::vector<tools::source_input> sources;
  std::vector<tools::captured> inputs;
  std::size_t budget = 128u << 20;
  for (std::size_t i = 4; i < args.size(); ++i) {
    auto json = tools::read_input(args[i], std::min<std::size_t>(16u << 20, budget));
    auto meta = std::string(args[i]) + ".meta";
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
        std::cerr << "GLB 子资产与身份文件不一致或输入无效 " << args[i] << "\n";
        return 1;
      }
      if ((*group)->bytes > budget)
        return 1;
      budget -= (*group)->bytes;
      inputs.push_back({args[i], (*group)->source_digest, tools::digest(*sidecar)});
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
      std::cerr << "无法读取完整资产或身份文件 " << args[i] << "\n";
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
    if (kind->second == tools::kind::scene_graph && fs::exists(std::string(args[i]) + ".pending")) {
      std::cerr << "场景文档有未恢复的写入日志\n";
      return 1;
    }
    budget -= json->size();
    inputs.push_back({args[i], tools::digest(*json), tools::digest(*sidecar)});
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
  if (!tools::publish(args[3], *result, inputs, per_file)) {
    std::cerr << "输出目录已存在或写入校验失败\n";
    return 1;
  }
  return 0;
}
}
int gneiss::asset::tools::command(int argc, char** argv, register_project extend,
                                  tools::shader_factory factory) {
  try {
    return run(argc, argv, extend, factory);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
