// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <utility>
namespace gneiss::asset {
result<void> manager::install_index(const io::bytes& data, const caors::sha256_digest& trusted) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto parsed = read_index(data, trusted);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  for (const auto& [k, row] : parsed->rows)
    if (row.path.starts_with("package://"))
      return caors::unexpected{error::wrong_target};
  return replace(std::move(*parsed), {});
}
// 同一个挂载代内，只有路径和验证输入都相同时才共享开包。完成后由读取者保留文件。
result<package_open> manager::open_package(std::string_view path, package_descriptor descriptor,
                                           io::bytes registry) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto parsed = vfs_path::parse(path);
  if (!parsed || parsed->path().empty())
    return caors::unexpected{error::invalid};
  if (registry.view().size() > (4u << 20))
    return caors::unexpected{error::bounds};
  open_key request{
      std::string(parsed->string()), files_.revision(),       descriptor.size,
      descriptor.index_size,         descriptor.index_digest, *caors::sha256(registry.view())};
  auto found = opening_.find(request);
  if (found != opening_.end())
    return found->second;
  if (opening_.size() >= 8)
    return caors::unexpected{error::busy};
  auto pair = caors::make_completion<result<package_ref>>(tasks_);
  if (!pair)
    return caors::unexpected{error::busy};
  auto job = tasks_.spawn(open_package_file(request, files_.open(path), descriptor,
                                            std::move(registry), std::move(pair->first)),
                          game_);
  if (!job)
    return caors::unexpected{error::busy};
  opening_.emplace(std::move(request), pair->second);
  return std::move(pair->second);
}
caors::task<void> manager::open_package_file(open_key request, vfs::open_task opening,
                                             package_descriptor descriptor, io::bytes registry,
                                             caors::completion_source<result<package_ref>> done) {
  auto finish = [&](result<package_ref> value) {
    opening_.erase(request);
    if (closed_)
      (void)done.try_set_value(caors::unexpected{error::closed});
    else
      (void)done.try_set_value(std::move(value));
  };
#if CAORS_HAS_EXCEPTIONS
  try {
#endif
    auto file = co_await std::move(opening);
    if (!file)
      co_return finish(caors::unexpected{error::read});
    auto job =
        tasks_.spawn(package::open_async(std::move(*file), descriptor, std::move(registry)), data_);
    if (!job)
      co_return finish(caors::unexpected{error::busy});
    auto opened = co_await std::move(*job).observe();
    if (!opened)
      co_return finish(caors::unexpected{error::cancelled});
    finish(std::move(*opened));
#if CAORS_HAS_EXCEPTIONS
  } catch (const caors::operation_cancelled&) {
    finish(caors::unexpected{error::cancelled});
  } catch (...) {
    finish(caors::unexpected{error::read});
  }
#endif
}
result<void> manager::install_package(const package_ref& candidate) {
  if (closed_)
    return caors::unexpected{error::closed};
  if (!candidate)
    return caors::unexpected{error::invalid};
  return replace(candidate->registry_, candidate);
}
result<void> manager::replace(index parsed, package_ref files) {
  if (parsed.generation <= index_generation_)
    return caors::unexpected{error::stale};
  auto next = records_;
  for (auto& [k, location] : parsed.rows) {
    if (!generation_->loaders.find(location.type))
      return caors::unexpected{error::unsupported};
    auto old = next.find(k);
    if (old == next.end()) {
      next.emplace(k, record{std::move(location), false, {}});
      continue;
    }
    auto& row = old->second;
    if (!row.location.expected)
      return caors::unexpected{error::invalid};
    if (row.location.type != location.type)
      return caors::unexpected{error::type_mismatch};
    if (!row.removed && row.location == location)
      continue;
    if (location.revision <= row.location.revision)
      return caors::unexpected{error::stale};
    row.location = std::move(location);
    row.removed = false;
  }
  for (auto& [k, row] : next)
    if (row.location.expected && !parsed.rows.contains(k)) {
      row.removed = true;
      row.item.reset();
    }
  packed_.swap(files);
  records_.swap(next);
  index_generation_ = parsed.generation;
  for (auto& [k, old] : next) {
    if (!old.item)
      continue;
    auto& row = records_.at(k);
    if (row.removed)
      old.item->retire(phase::removed);
    else if (row.location.revision != old.location.revision)
      refresh(k.first, row);
  }
  return {};
}
}
