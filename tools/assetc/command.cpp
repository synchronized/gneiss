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
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/scene/document.h>
#include <iostream>

namespace {
using namespace gneiss;
namespace fs = std::filesystem;
namespace tools = asset::tools;
namespace ser = caors::serialization;
constexpr auto schema_v1 = caors::guid::literal("34ae9c7a-34d2-4567-849b-460d15fe18e3");
constexpr std::size_t schema_limit = 16u << 20;

bool export_project(const reflection_generation& types) {
  std::vector<caors::sequence_element> entries;
  for (const auto& entry : types.components.entries()) {
    if (!entry.ops.persistent())
      continue;
    const auto& schema = types.description_schemas.at(entry.description.stable_id());
    auto data = ser::encode_schema(schema);
    if (!data)
      return false;
    entries.push_back({entry.type.stable_id().value(), *data});
  }
  if (entries.empty() || entries.size() > 65536)
    return false;
  auto list = caors::value::sequence(caors::sequence_mode::identified, entries);
  if (!list)
    return false;
  const caors::record_field fields[] = {{"components", *list}};
  auto root = caors::value::record(schema_v1, fields);
  if (!root)
    return false;
  auto json = ser::json::encode(*root);
  if (!json || json->size() > schema_limit)
    return false;
  return bool(std::cout.write(json->data(), json->size()).flush());
}

// 只接受显式提供的项目目标。引擎保留的逻辑类型始终由本工具解释。
bool read_project(const std::string& bytes, const reflection_generation& types,
                  scene::manifest& project) {
  auto value = ser::json::decode(bytes);
  if (!value)
    return false;
  auto* root = value->as_record();
  auto* field = value->find_field("components");
  if (!root || root->type != schema_v1 || root->fields.size() != 1 || !field)
    return false;
  auto* entries = field->content.as_sequence();
  if (!entries || entries->mode() != caors::sequence_mode::identified || entries->empty() ||
      entries->size() > 65536)
    return false;
  for (std::size_t i = 0; i < entries->size(); ++i) {
    caors::stable_type_id id{*entries->identity_at(i)};
    auto schema = ser::decode_schema((*entries)[i]);
    if (!schema || !id || types.registry.resolve(id) ||
        id == mesh_renderer_description::component_type || !project.emplace(id, *schema).second)
      return false;
  }
  return true;
}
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
std::optional<scene::author_document> author_input(const std::string& bytes, bool prefab) {
  auto value = caors::serialization::json::decode(bytes);
  if (!value)
    return {};
  auto doc = scene::read_document(*value);
  if (!doc || doc->kind != (prefab ? scene::document_kind::prefab : scene::document_kind::scene))
    return {};
  return std::move(*doc);
}

// 覆盖 ID 在作者文档内唯一。源模板缺失时没有覆盖 ID，仍输出模板资产身份。
void report_conflict(caors::guid level, const scene::object_graph& root, scene::diagnostic error,
                     const scene::prefab_library& library) {
  std::cerr << "场景展开失败，场景 " << level.string();
  if (error.source)
    std::cerr << "，来源 " << error.source.string();
  if (error.entry) {
    std::cerr << "，条目 " << error.entry.string();
    auto describe = [&](const scene::override_entry& op) {
      for (auto id : op.target.instance_path)
        std::cerr << "，实例 " << id.string();
      std::cerr << "，对象 " << op.target.object_id.string();
      if (auto* patch = std::get_if<scene::property_override>(&op.action)) {
        std::cerr << "，组件 " << patch->component.string() << "，路径";
        for (const auto& step : patch->path)
          if (auto* field = std::get_if<caors::property_step>(&step))
            std::cerr << "/" << std::string_view(field->name);
          else if (auto* id = std::get_if<caors::identity_step>(&step))
            std::cerr << "/" << id->identity.string();
      }
    };
    if (!error.source || library.contains(error.source)) {
      const auto& doc = error.source ? library.at(error.source).contents : root;
      for (const auto& op : doc.overrides)
        if (op.id == error.entry)
          describe(op);
      for (const auto& instance : doc.prefab_instances)
        for (const auto& op : instance.overrides)
          if (op.id == error.entry) {
            std::cerr << "，模板 " << instance.source.id().string() << "，实例 "
                      << instance.instance_id.string();
            describe(op);
          }
    }
  }
  switch (error.reason) {
  case scene::conflict::missing:
    std::cerr << "，缺少模板、对象或组件";
    break;
  case scene::conflict::property:
    std::cerr << "，属性覆盖不兼容";
    break;
  case scene::conflict::dependency:
    std::cerr << "，覆盖依赖失败";
    break;
  default:
    std::cerr << "，冲突编号 " << static_cast<int>(error.reason);
    break;
  }
  std::cerr << "\n";
}

// 图元顺序属于网格。仅验证同批 GLB 提供的几何，外部几何仍由运行时核对。
bool check_slots(caors::guid level, const scene::graph& objects,
                 const reflection_generation& generation,
                 const std::map<caors::guid, std::size_t>& counts) {
  if (counts.empty())
    return true;
  auto plan = generation.plan<mesh_renderer_description>();
  if (!plan)
    return false;
  for (const auto& obj : objects) {
    for (const auto& part : obj.components) {
      if (part.type != mesh_renderer_description::component_type)
        continue;
      mesh_renderer_description desc{};
      if (!plan->restore_into(caors::meta::make_any_ref(plan->root_type(), desc), part.data))
        return false;
      auto it = counts.find(desc.geometry.id());
      if (it == counts.end() || it->second == desc.additional_surfaces.size() + 1)
        continue;
      std::cerr << "场景展开失败，场景 " << level.string();
      for (auto id : obj.address.instance_path)
        std::cerr << "，实例 " << id.string();
      std::cerr << "，对象 " << obj.address.object_id.string() << "，组件 "
                << part.instance_id.string() << "，路径/additional_surfaces，网格 "
                << it->first.string() << " 需要 " << it->second << " 个材质槽，实际 "
                << desc.additional_surfaces.size() + 1 << "\n";
      return false;
    }
  }
  return true;
}

// 输入顺序不影响模板查找。只展开作者文档，运行时场景继续由原加载器验证。
bool expand_scenes(std::vector<tools::source_input>& inputs,
                   const reflection_generation& generation, std::size_t budget,
                   const scene::manifest& project) {
  // 先冻结所有模板，展开结果不能替换后续解析需要的作者图。
  scene::prefab_library library;
  std::map<caors::guid, std::size_t> counts;
  std::map<caors::guid, caors::sha256_digest> snapshots;
  std::set<caors::guid> authors;
  for (const auto& input : inputs) {
    if (input.group && input.domain == tools::kind::geometry)
      counts.emplace(input.asset_id, input.group->material_slots.at(input.asset_id));
    if (input.domain != tools::kind::prefab)
      continue;
    const auto& bytes = input.group ? input.group->prefabs.at(input.asset_id) : input.json;
    auto [it, added] = library.try_emplace(input.asset_id);
    if (!added)
      return false;
    snapshots.emplace(input.asset_id, tools::digest(bytes));
    if (auto doc = author_input(bytes, true)) {
      auto current = scene::migrate_document(*doc, generation, {}, project);
      if (!current)
        return false;
      it->second = {current->base, std::move(current->contents)};
      authors.insert(input.asset_id);
      budget += input.json.size();
    } else {
      auto plan = generation.plan<scene::prefab_asset>();
      auto value = caors::serialization::json::decode(bytes);
      if (!plan || !value)
        return false;
      auto restored = plan->construct(*value);
      if (!restored)
        return false;
      auto* prefab = restored->try_cast<scene::prefab_asset>();
      if (!prefab)
        return false;
      it->second.contents.objects = std::move(prefab->objects);
    }
  }
  for (const auto& input : inputs)
    if (input.domain == tools::kind::scene_graph)
      budget += input.json.size();

  for (auto& input : inputs) {
    std::set<caors::guid> sources;
    auto finish = [&](auto& resolved, const scene::object_graph& root, auto encode) {
      if (!resolved) {
        report_conflict(input.asset_id, root, resolved.error(), library);
        return false;
      }
      if (!check_slots(input.asset_id, resolved->objects, generation, counts))
        return false;
      auto expanded = encode(input.source_id, input.asset_id, std::move(*resolved));
      if (!expanded || expanded->json.size() > budget || expanded->json.size() > (16u << 20))
        return false;
      for (auto id : sources)
        expanded->composition.emplace(id, snapshots.at(id));
      budget -= expanded->json.size();
      input = std::move(*expanded);
      return true;
    };
    if (input.domain == tools::kind::prefab && authors.contains(input.asset_id)) {
      auto resolved = scene::resolve_prefab(asset::ref<scene::prefab_asset>{input.asset_id},
                                            library, nullptr, &sources);
      if (!finish(resolved, library.at(input.asset_id).contents,
                  [](auto source, auto id, auto value) {
                    return tools::prefab_source(source, id, std::move(value));
                  }))
        return false;
    } else if (input.domain == tools::kind::scene_graph) {
      auto doc = author_input(input.json, false);
      if (!doc) {
        if (input.json.size() > budget)
          return false;
        budget -= input.json.size();
        continue;
      }
      auto current = scene::migrate_document(*doc, generation, {}, project);
      if (!current)
        return false;
      auto resolved = scene::resolve_scene(current->contents, library, nullptr, &sources);
      if (!finish(resolved, current->contents, [](auto source, auto id, auto value) {
            return tools::scene_source(source, id, std::move(value));
          }))
        return false;
    }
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
  bool exporting{};
  std::string schema_file, expected_schema;
  if (extend)
    cli.add_flag("--export-schema", exporting, "向标准输出写入项目组件 Schema JSON");
  else {
    auto* schema_option =
        cli.add_option("--schema", schema_file, "打包时使用可信项目组件 Schema JSON")
            ->check(CLI::ExistingFile);
    cli.add_option("--schema-sha256", expected_schema, "目标构建提供的 Schema SHA-256")
        ->needs(schema_option)
        ->check([](const std::string& text) -> std::string {
          if (text.size() != 64 ||
              text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            return "摘要应为 64 位十六进制字符串";
          return {};
        });
  }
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
  if (exporting) {
    if (argc != 2)
      return 2;
    auto generation = build_generation(extend);
    if (!generation || !export_project(*generation)) {
      std::cerr << "项目组件 Schema 导出失败\n";
      return 1;
    }
    return 0;
  }
  if (identity_action && !schema_file.empty())
    return 2;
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
    std::string detail;
    if (inspect) {
      auto report = tools::inspect_glb(*data, previous, pbr_template, &detail);
      if (!report) {
        std::cerr << "GLB 检查失败 " << (detail.empty() ? explain(report.error()) : detail) << "\n";
        return 1;
      }
      std::cout << *report;
      return std::cout ? 0 : 1;
    }
    std::optional<std::string> mapping;
    if (args.size() == 2) {
      mapping = tools::read_input(args[1], 1u << 20);
      if (!mapping)
        return 1;
    }
    auto group = tools::import_glb(*data, previous, mapping, pbr_template, &detail);
    if (!group) {
      if (!detail.empty()) {
        std::cerr << "GLB 材质槽校验失败 " << detail << "\n";
        return 1;
      }
      std::cerr << "GLB 输入或身份匹配失败 " << explain(group.error()) << "\n";
      if (pbr_template || previous.pbr_template)
        std::cerr
            << "请检查金属粗糙度材质、透明模式、贴图所需的 UV0/UV1、坐标变换、寻址与过滤方式\n";
      if (sync)
        std::cerr << "可用 --inspect-glb 检查当前版本，确认子资产对应的旧资产 GUID 或 "
                     "new，删除须显式填写 remove GUID。已有网格首次补齐 gneiss_slot_id "
                     "须核对槽序后填写 slots.mesh.N accept，等量替换时填写 slot.mesh.N.旧槽GUID "
                     "新槽GUID\n";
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
      if (!json || !generation ||
          ((graph || prefab) && fs::exists(std::string(args[0]) + ".pending")) ||
          (!((graph || prefab) && author_input(*json, prefab)) &&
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
      std::string detail;
      auto group = tools::import_glb(*json, *identity, {}, {}, &detail);
      if (!group || (*group)->metadata != *identity) {
        std::cerr << "GLB 子资产与身份文件不一致或输入无效 " << args[i] << " " << detail << "\n";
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
    if ((kind->second == tools::kind::scene_graph || kind->second == tools::kind::prefab) &&
        fs::exists(std::string(args[i]) + ".pending")) {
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
  scene::manifest project;
  if (!schema_file.empty()) {
    auto bytes = tools::read_input(schema_file, schema_limit);
    if (!bytes) {
      std::cerr << "无法读取项目组件 Schema\n";
      return 1;
    }
    const auto digest = tools::digest(*bytes);
    std::ranges::transform(expected_schema, expected_schema.begin(), [](char c) {
      return c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    if (!expected_schema.empty() && tools::hex(digest) != expected_schema) {
      std::cerr << "项目组件 Schema 与目标构建摘要不匹配\n";
      return 1;
    }
    if (!types || !read_project(*bytes, *types, project)) {
      std::cerr << "项目组件 Schema 无效或与引擎类型冲突\n";
      return 1;
    }
    inputs.push_back({schema_file, digest, std::nullopt});
  }
  if (!types || !expand_scenes(sources, *types, budget, project)) {
    std::cerr << "场景展开失败，请检查文档版本、Prefab 输入与覆盖目标\n";
    return 1;
  }
  tools::cooker cooker{types, std::move(plan), std::move(project)};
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
int gneiss::asset::tools::command(int argc, char** argv, register_project extend) {
  try {
#if GNEISS_ASSETC_SLANG
    constexpr shader_factory factory = make_slang_importer;
#else
    constexpr shader_factory factory = nullptr;
#endif
    return run(argc, argv, extend, factory);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
