// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "support/coroutine_root.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <gneiss/engine/asset/loose_storage.hpp>
#include <gneiss/engine/asset/type_guids.hpp>
#include <gneiss/engine/function/files/backends/native.hpp>
#include <gneiss/engine/platform/io/executor.hpp>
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
    return "{\"revision\":" + std::to_string(revision) + ",\"textures\":[" + ref + ",null," + ref +
           ",null,null]}";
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
