// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "support/black_png.hpp"
#include "support/coroutine_root.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <gneiss/engine/asset/builtin_loaders.hpp>
#include <gneiss/engine/asset/loose_storage.hpp>
#include <gneiss/engine/asset/manager.hpp>
#include <gneiss/engine/asset/type_guids.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/function/files/backends/native.hpp>
#include <gneiss/engine/platform/io/executor.hpp>
#include <gneiss/engine/resource/texture/texture_ktx2.hpp>
#include <gneiss/tooling/build/loose_build.hpp>
#include <gneiss/tooling/import/asset_sidecar.hpp>
#include <iostream>
#include <latch>
#include <stdexcept>
#include <thread>

namespace {
using namespace gneiss;
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
void write(const fs::path& path, std::string_view content) {
  std::ofstream out(path, std::ios::binary);
  out << content;
  out.close();
  check(out.good(), "写入测试文件失败");
}
template <class T> tests::coroutine_root capture(async::task<T> task, std::optional<T>& result) {
  result.emplace(co_await std::move(task));
}
template <class T> T wait(async::task<T> task, files::service& files) {
  std::optional<T> result;
  auto root = capture(std::move(task), result);
  while (!root.frame.done()) {
    check(files.dispatch_completions(16).ok(), "无法分发读取结果");
    std::this_thread::yield();
  }
  return std::move(*result);
}
bool matches(const result<files::bytes>& actual, std::string_view expected) {
  return actual && std::ranges::equal(*actual, std::as_bytes(std::span{expected}));
}
struct texture_value {
  files::bytes bytes;
};
struct material_value {
  files::bytes bytes;
  asset::version_ref texture;
};
unsigned material_reads{}, texture_reads{};
async::task<result<meta::any>> read_texture(asset::load_context context) {
  ++texture_reads;
  auto data = co_await context.reader.read_async();
  if (!data)
    co_return data.error();
  co_return meta::any::make<texture_value>(context.type.registry(),
                                           texture_value{std::move(*data)});
}
async::task<result<meta::any>> read_material(asset::load_context context) {
  ++material_reads;
  if (context.required.size() != 1 || !context.required.front()->value.try_cast<texture_value>())
    co_return error::dependency_failed;
  auto data = co_await context.reader.read_async();
  if (!data)
    co_return data.error();
  co_return meta::any::make<material_value>(
      context.type.registry(), material_value{std::move(*data), context.required.front()});
}
async::task<bool> stop_manager(asset::manager& manager) {
  co_await manager.shutdown_async();
  co_return true;
}
void shared_loading(asset::loose_storage storage, files::service& files, guid id, guid texture_id) {
  const auto registry = meta::create_registry();
  check(meta::registration::type<texture_value>(registry)
            .name("test_texture")
            .guid(asset::texture_type_guid)
            .metadata(asset::loader_ops{read_texture})
            .commit()
            .ok(),
        "登记纹理 Loader 失败");
  check(meta::registration::type<material_value>(registry)
            .name("test_material")
            .guid(asset::material_type_guid)
            .metadata(asset::loader_ops{read_material})
            .commit()
            .ok(),
        "登记材质 Loader 失败");
  check(meta::freeze(registry).ok(), "冻结类型表失败");
  asset::manager manager{storage, registry};
  std::stop_source stop;
  using outcome = result<asset::version_ref>;
  std::optional<outcome> first, second, third, abandoned;
  auto cancelled = capture(manager.load_async(id, stop.get_token()), first);
  auto survivor = capture(manager.load_async(id), second);
  auto another = capture(manager.load_async(id), third);
  {
    auto released = capture(manager.load_async(id), abandoned);
  }
  stop.request_stop();
  check(first && first->failed() && first->error() == error::cancelled && !second,
        "等待者未独立取消");
  while (!survivor.frame.done() || !another.frame.done())
    check(files.dispatch_completions(16).ok(), "分发共享请求失败");
  check(second && *second && third && *third && **second == **third && !abandoned &&
            texture_reads == 1 && material_reads == 1,
        "相同资产未共享一次读取和解码");
  auto value = (**second)->value.try_cast<material_value>();
  auto texture = wait(manager.load_async(texture_id), files);
  check(value && texture && value->texture == *texture, "材质未固定依赖版本");
  check(wait(stop_manager(manager), files) && value->texture->value.try_cast<texture_value>(),
        "关闭破坏了已取得的版本");
  check(wait(manager.load_async(id), files).error() == error::cancelled, "关闭后仍接受请求");
  asset::manager draining{storage, registry};
  std::optional<outcome> inflight;
  auto active = capture(draining.load_async(id), inflight);
  check(wait(stop_manager(draining), files) && active.frame.done() && inflight &&
            inflight->error() == error::cancelled && material_reads == 1,
        "关闭未排空依赖读取");
  const auto incomplete = meta::create_registry();
  asset::manager unavailable{std::move(storage), incomplete};
  check(wait(unavailable.load_async(id), files).error() == error::invalid_state,
        "接受了未冻结的注册表");
  check(meta::registration::type<material_value>(incomplete)
                .name("material_only")
                .guid(asset::material_type_guid)
                .metadata(asset::loader_ops{read_material})
                .commit()
                .ok() &&
            meta::freeze(incomplete).ok(),
        "缺失依赖夹具初始化失败");
  check(wait(unavailable.load_async(id), files).error() == error::unsupported &&
            material_reads == 1,
        "依赖缺少 Loader 时启动了材质解码");
  check(wait(unavailable.load_async(guid{}), files).error() == error::not_found,
        "接受了未知资产身份");
  check(wait(stop_manager(unavailable), files), "失败请求未排空");
}
void builtin_loading(const fs::path& source, const fs::path& output,
                     std::shared_ptr<files::service> files) {
  fs::create_directories(source);
  const auto png_path = source / "black.png";
  write(png_path,
        {reinterpret_cast<const char*>(tests::black_png.data()), tests::black_png.size()});
  const auto png = tooling::register_asset_source(png_path);
  texture_ktx2 image{texture_transfer::linear,
                     {{2, 2, files::bytes(16, std::byte{42})},
                      {1, 1, {std::byte{255}, std::byte{}, std::byte{}, std::byte{255}}}}};
  const auto ktx_bytes = encode_texture_ktx2(image);
  check(ktx_bytes.ok(), "无法建立 KTX2 输入");
  const auto ktx_path = source / "mips.ktx2";
  write(ktx_path, {reinterpret_cast<const char*>(ktx_bytes->data()), ktx_bytes->size()});
  const auto ktx = tooling::register_asset_source(ktx_path);
  check(png && ktx, "无法登记纹理");
  const auto material_path = source / "paint.material.json";
  write(material_path, R"({"parameters":{"metallic":0.25,"color":[1,0,0,1]},"textures":[")" +
                           png->string() + R"(",")" + ktx->string() + R"(",null,")" +
                           png->string() + R"(",null]})");
  const auto id = tooling::register_asset_source(material_path);
  check(id && tooling::build_loose_assets(source, output), "无法构建生产材质");
  auto storage = wait(asset::loose_storage::open_async(files, "res://"), *files);
  auto registry = asset::create_builtin_loader_registry();
  check(storage && registry, "生产资产注册失败");
  asset::manager manager{std::move(*storage), *registry};
  auto resident = wait(manager.load_async<asset::material>(*id), *files);
  check(resident.ok(), "生产材质解码失败");
  const auto mat = resident->acquire();
  check(mat && mat->parameters.metallic == 0.25F && mat->parameters.color[1] == 0 &&
            mat->parameters.roughness == 1 && mat->textures[0] && mat->textures[1] &&
            !mat->textures[2] && mat->textures[0] == mat->textures[3] && !mat->textures[4],
        "材质参数、空槽或重复槽绑定错误");
  const auto black = mat->textures[0];
  const auto mips = mat->textures[1];
  check(black && !black->transfer && black->levels.size() == 1 && black->levels[0].width == 1 &&
            black->levels[0].height == 1 &&
            black->levels[0].pixels ==
                files::bytes{std::byte{}, std::byte{}, std::byte{}, std::byte{255}},
        "PNG RGBA 像素错误");
  check(mips && mips->transfer == texture_transfer::linear && mips->levels.size() == 2 &&
            mips->levels[0].width == 2 && mips->levels[0].pixels == image.levels[0].pixels &&
            mips->levels[1].pixels == image.levels[1].pixels,
        "KTX2 Mip 或传递函数错误");
  check(wait(manager.load_async<asset::material>(*png), *files).error() == error::invalid_argument,
        "接受错误类型的驻留");
  {
    auto texture = wait(manager.load_async<asset::texture>(*png), *files);
    check(texture && texture->acquire() == black, "纹理驻留未复用材质解码时的版本");
    auto copy = *texture;
    *texture = {};
    manager.collect_garbage();
    check(wait(manager.load_async<asset::texture>(*png), *files)->acquire() == copy.acquire(),
          "仍有驻留时驱逐了纹理");
  }
  manager.collect_garbage();
  auto reloaded = wait(manager.load_async<asset::texture>(*png), *files);
  check(reloaded && reloaded->acquire() != black && black->levels[0].pixels[3] == std::byte{255},
        "最后一个驻留释放后未驱逐，或破坏了固定快照");
  auto tex_handle = wait(manager.load_async<asset::texture>(*ktx), *files);
  check(tex_handle.ok(), "无法驻留 KTX2");
  const auto red = tex_handle->acquire();
  image.levels[1].pixels = {std::byte{}, std::byte{}, std::byte{255}, std::byte{255}};
  const auto blue_bytes = encode_texture_ktx2(image);
  check(blue_bytes.ok(), "无法生成蓝色纹理");
  write(ktx_path, {reinterpret_cast<const char*>(blue_bytes->data()), blue_bytes->size()});
  check(tooling::build_loose_assets(source, output).ok(), "无法发布蓝色纹理");
  auto updated = wait(asset::loose_storage::open_async(files, "res://"), *files);
  check(updated && manager.apply_build(*updated).ok(), "切换纹理构建失败");
  const auto blue_material = wait(manager.load_async<asset::material>(*id), *files);
  const auto blue = tex_handle->acquire();
  auto frame_reader = std::async(std::launch::async, [view = *tex_handle, red, blue] {
    return view.acquire() == blue && red->levels[1].pixels.front() == std::byte{255};
  });
  check(blue_material && resident->acquire() == blue_material->acquire() &&
            resident->acquire()->textures[1] == blue &&
            blue->levels[1].pixels == image.levels[1].pixels &&
            red->levels[1].pixels[0] == std::byte{255} &&
            mat->textures[1]->levels[1].pixels[2] == std::byte{} && frame_reader.get(),
        "纹理依赖更新后，Handle 或旧材质快照读错版本");
  check(manager.apply_build(*updated).ok() &&
            wait(manager.load_async<asset::texture>(*ktx), *files)->acquire() == blue,
        "重复提交同一构建重新加载了纹理");
  write(png_path, "invalid PNG");
  check(tooling::build_loose_assets(source, output).ok(), "无法发布损坏纹理夹具");
  auto broken = wait(asset::loose_storage::open_async(files, "res://"), *files);
  check(broken.ok(), "无法打开损坏载荷所在索引");
  const auto before_error = resident->acquire();
  const auto before_png_error = reloaded->acquire();
  check(manager.apply_build(std::move(*broken)).ok(), "未接受索引合法的候选构建");
  const auto rejected = wait(manager.load_async<asset::material>(*id), *files);
  check(!rejected && rejected.error() == error::invalid_argument &&
            manager.load_status(*png) == error::invalid_argument &&
            manager.load_status(*id) == error::invalid_argument &&
            resident->acquire() == before_error && reloaded->acquire() == before_png_error,
        "重载失败后未保留已发布版本或缺少诊断");
  const auto reduced = source.parent_path() / "material-only";
  fs::create_directories(reduced);
  write(reduced / "plain.material.json", "{}");
  auto sidecar = reduced / "plain.material.json.meta";
  fs::copy_file(source / "paint.material.json.meta", sidecar);
  check(tooling::build_loose_assets(reduced, output).ok(), "无法构建移除纹理的索引");
  auto removed = wait(asset::loose_storage::open_async(files, "res://"), *files);
  check(removed && manager.apply_build(*removed).ok() &&
            wait(manager.load_async<asset::material>(*id), *files).ok() &&
            manager.load_status(*png) == error::not_found &&
            wait(manager.load_async<asset::texture>(*png), *files).error() == error::not_found &&
            reloaded->acquire() == before_png_error,
        "移除纹理后状态或驻留值错误");
  {
    std::ifstream input(sidecar, std::ios::binary);
    std::string json(std::istreambuf_iterator<char>{input}, {});
    input.close();
    json.replace(json.find(id->string()), id->string().size(), png->string());
    write(sidecar, json);
  }
  check(tooling::build_loose_assets(reduced, output).ok(), "无法构建同 GUID 改类型的索引");
  auto conflict = wait(asset::loose_storage::open_async(files, "res://"), *files);
  check(conflict && manager.apply_build(*conflict) == error::invalid_argument &&
            manager.load_status(*id).ok() && reloaded->acquire() == before_png_error,
        "类型冲突未完整保留上个构建");
  check(wait(stop_manager(manager), *files) && manager.apply_build(*updated) == error::cancelled,
        "生产 Loader 未排空或关闭后仍接受构建");
  check(black->levels[0].pixels[3] == std::byte{255}, "错误构建破坏旧纹理版本");
  write(material_path, R"({"parameters":{"roughness":2}})");
  const auto invalid = tooling::build_loose_assets(source, output);
  check(!invalid && invalid.error().find("/parameters/roughness") != std::string::npos,
        "构建未报告非法材质参数的位置");
}
// 让指定构建的解码停在最后一次 IO 之后，确定性地控制两个结果的发布顺序。
struct decode_gate {
  std::coroutine_handle<> suspended;
  bool await_ready() const noexcept { return false; }
  void await_suspend(std::coroutine_handle<> frame) noexcept { suspended = frame; }
  void await_resume() const noexcept {}
};
struct gated_loader {
  decode_gate* gate;
};
async::task<result<meta::any>> delayed_texture(asset::load_context context) {
  auto bytes = co_await context.reader.read_async();
  if (!bytes)
    co_return bytes.error();
  if (matches(bytes, "texture data"))
    co_await *context.type.extension<gated_loader>()->gate;
  co_return meta::any::make<texture_value>(context.type.registry(),
                                           texture_value{std::move(*bytes)});
}
void superseded_loads(const asset::loose_storage& first, const asset::loose_storage& second,
                      files::service& files, guid id) {
  const auto registry = meta::create_registry();
  decode_gate gate;
  check(meta::registration::type<texture_value>(registry)
                .name("gated_texture")
                .guid(asset::texture_type_guid)
                .metadata(gated_loader{&gate})
                .metadata(asset::loader_ops{delayed_texture})
                .commit()
                .ok() &&
            meta::freeze(registry).ok(),
        "登记可暂停纹理 Loader 失败");
  asset::manager manager{first, registry};
  std::optional<result<asset::handle<texture_value>>> stale;
  auto active = capture(manager.load_async<texture_value>(id), stale);
  while (!gate.suspended)
    check(files.dispatch_completions(16).ok(), "等待旧 Loader 失败");
  check(manager.apply_build(second).ok(), "未接受新索引");
  const auto current = wait(manager.load_async<texture_value>(id), files);
  check(current && !active.frame.done(), "新版本被旧操作阻塞");
  const auto saved = current->acquire();
  std::exchange(gate.suspended, {}).resume();
  check(active.frame.done() && stale && stale->error() == error::cancelled &&
            manager.load_status(id).ok() && current->acquire() == saved &&
            matches(saved->bytes, "updated tile"),
        "迟到加载覆盖了新构建");

  check(manager.apply_build(first).ok(), "无法切回先前构建");
  while (!gate.suspended)
    check(files.dispatch_completions(16).ok(), "等待重复加载失败");
  check(manager.apply_build(second).ok(), "再次切换构建失败");
  std::optional<bool> drained;
  auto shutdown = capture(stop_manager(manager), drained);
  check(!drained, "关闭漏等被淘汰的在途操作");
  std::exchange(gate.suspended, {}).resume();
  while (!shutdown.frame.done())
    check(files.dispatch_completions(16).ok(), "关闭时分发结果失败");
  check(drained && *drained && matches(saved->bytes, "updated tile"), "排空破坏了旧快照");
}
void publication(const fs::path& root) {
  const auto source = root / "source";
  const auto output = root / "build";
  fs::create_directories(source);
  const auto path = source / "paint.material.json";
  write(path, "{}");
  const auto id = tooling::register_asset_source(path);
  check(id.ok(), "登记材质失败");
  write(source / "tile.png", "texture data");
  const auto texture = tooling::register_asset_source(source / "tile.png");
  check(texture.ok(), "登记纹理失败");
  const auto material = [](guid target, int revision) {
    const auto ref = "\"" + target.string() + "\"";
    return "{\"parameters\":{\"roughness\":0." + std::to_string(revision) + "},\"textures\":[" +
           ref + ",null," + ref + ",null,null]}";
  };
  const std::string first = material(*texture, 1);
  const std::string second = material(*texture, 2);
  write(path, first);
  std::latch start{2};
  const auto build = [&] {
    start.arrive_and_wait();
    return tooling::build_loose_assets(source, output);
  };
  auto peer = std::async(std::launch::async, build);
  const auto original = build();
  const auto parallel = peer.get();
  check(original && parallel && original->digest == parallel->digest, "并行首次发布产生冲突");
  fs::rename(path, source / "moved.material.json");
  fs::rename(source / "paint.material.json.meta", source / "moved.material.json.meta");
  const auto moved = tooling::build_loose_assets(source, output);
  check(moved && moved->digest == original->digest, "移动源文件改变了版本");
  io::executor worker;
  check(worker.start().ok(), "启动 IO 失败");
  auto files = std::make_shared<files::service>();
  const auto native = files::create_backend_native({worker, output.string()});
  check(files->mount({"res://", {native}, {}}).ok(), "挂载失败");
  const auto lifecycle = [&](bool shutdown) {
    std::optional<error> status;
    auto done = [&](error e) { status = e; };
    check((shutdown ? files->shutdown(done) : files->initialize(done)).ok(), "生命周期请求失败");
    while (!status) {
      check(files->dispatch_completions(16).ok(), "生命周期分发失败");
      std::this_thread::yield();
    }
    check(status->ok(), "生命周期结果失败");
  };
  lifecycle(false);
  const auto open_storage = [&] {
    return wait(asset::loose_storage::open_async(files, "res://"), *files);
  };
  auto old = [&] {
    auto storage = open_storage();
    check(storage.ok(), "打开旧索引失败");
    auto tile = storage->open(*texture);
    check(tile && tile->descriptor().type == asset::texture_type_guid &&
              tile->descriptor().encoding == asset::loose_encoding::png,
          "纹理类型错误");
    check(storage->open(guid{}).error() == error::not_found, "意外找到空身份");
    return storage->open(*id);
  }();
  check(old && old->descriptor().type == asset::material_type_guid, "材质身份错误");
  const auto old_object = output / old->descriptor().payload.path();
  const auto pinned_storage = open_storage();
  check(pinned_storage.ok(), "无法固定旧构建");
  auto pending = old->read_async();
  write(source / "moved.material.json", second);
  write(source / "tile.png", "updated tile");
  const auto updated = tooling::build_loose_assets(source, output);
  check(updated && updated->digest != original->digest, "索引未随内容更新");
  const auto latest = open_storage();
  check(latest.ok(), "打开新索引失败");
  shared_loading(*latest, *files, *id, *texture);
  superseded_loads(*pinned_storage, *latest, *files, *texture);
  auto current = latest->open(*id);
  check(current.ok(), "新索引找不到材质");
  check(current->descriptor().required == std::vector<guid>{*texture},
        "重复槽位没有合并为唯一纹理依赖");
  check(matches(wait(std::move(pending), *files), first), "延迟启动的读取混用了新版本");
  check(matches(wait(current->read_async(), *files), second), "新 Reader 未读取更新");
  const auto dependency = current->descriptor().required.front();
  check(matches(wait(pinned_storage->open(dependency)->read_async(), *files), "texture data") &&
            matches(wait(latest->open(dependency)->read_async(), *files), "updated tile"),
        "同一纹理 GUID 在两个构建中应解析到各自的版本");
  for (auto target : {*id, guid::generate()}) {
    write(source / "moved.material.json", material(target, 3));
    const auto rejected = tooling::build_loose_assets(source, output);
    check(!rejected && rejected.error().find(target.string()) != std::string::npos,
          "缺少错误依赖的身份诊断");
  }
  for (auto malformed : {R"({"textures":[null]})", R"({"textures":[false,null,null,null,null]})",
                         R"({"textures":null,"textures":[]})", R"({"texture_uris":[]})"}) {
    write(source / "moved.material.json", malformed);
    check(!tooling::build_loose_assets(source, output), "接受了非法纹理槽位");
  }
  write(source / "moved.material.json", "");
  check(!tooling::build_loose_assets(source, output), "空载荷错误发布");
  auto preserved = open_storage();
  check(preserved && matches(wait(preserved->open(*id)->read_async(), *files), second),
        "构建失败损坏最近的发布");
  write(old_object, second);
  check(wait(old->read_async(), *files).error() == error::io, "未拒绝相同长度的错版载荷");
  fs::remove(old_object);
  check(wait(old->read_async(), *files).error() == error::not_found, "旧版本缺失时读取了新版本");
  auto detached = current->read_async();
  current = error::not_found;
  check(matches(wait(std::move(detached), *files), second), "释放 Reader 后任务失效");
  write(output / updated->path(), "damaged index");
  check(open_storage().error() == error::io, "未拒绝损坏索引");
  builtin_loading(root / "builtin-source", output, files);
  lifecycle(true);
  check(worker.stop().ok(), "停止 IO 失败");
}

void registry_errors() {
  asset::loose_entry entry{guid::literal("f195dd87-2cdf-4bf7-8756-84bb312c5ad7"),
                           asset::material_type_guid,
                           1,
                           asset::loose_encoding::material_json,
                           {11, {}}};
  const auto good = asset::encode_loose_registry(std::span{&entry, 1});
  check(good.ok(), "合法索引编码失败");
  const auto truncated = std::span{*good}.first(good->size() - 1);
  check(asset::decode_loose_registry(truncated).error() == error::invalid_argument, "接受截断索引");
  auto bytes = *good;
  bytes[44] = std::byte{2};
  check(asset::decode_loose_registry(bytes).error() == error::unsupported, "接受未知 schema");
  bytes = *good;
  bytes[28] ^= std::byte{1};
  check(asset::decode_loose_registry(bytes).error() == error::unsupported, "接受未知类型");
  check(!asset::encode_loose_registry(std::array{entry, entry}), "接受重复身份");
  bytes = *good;
  bytes.back() = std::byte{255};
  check(!asset::decode_loose_registry(bytes), "接受了越界的依赖计数");
  bytes = *good;
  bytes[bytes.size() - 4] = std::byte{1};
  const auto self = std::as_bytes(std::span{entry.id.bytes()});
  bytes.insert(bytes.end(), self.begin(), self.end());
  check(!asset::decode_loose_registry(bytes), "接受了磁盘索引中的材质自引用");
  auto manifest = asset::encode_loose_manifest({good->size(), sha256(*good)});
  manifest.replace(manifest.find("objects/"), 8, "../path/");
  check(!asset::decode_loose_manifest(std::as_bytes(std::span{manifest})),
        "接受摘要不匹配的定位符");
}
}
int main(int argc, char** argv) {
  if (argc != 2)
    return 1;
  try {
    registry_errors();
    auto root = fs::path{argv[1]} / ("loose-" + gneiss::guid::generate().string());
    publication(root);
    fs::remove_all(root);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
