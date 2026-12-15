// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <algorithm>
#include <gneiss/engine/asset/loose_storage.hpp>

namespace gneiss::asset {
namespace {
async::task<result<files::bytes>> verified_read(std::shared_ptr<files::service> files,
                                                std::string uri, loose_object expected) {
  auto bytes = co_await io::read_all_async(std::move(files), std::move(uri));
  if (!bytes)
    co_return bytes.error();
  if (bytes->size() != expected.size || sha256(*bytes) != expected.digest)
    co_return error::io;
  co_return std::move(*bytes);
}
}
async::task<result<files::bytes>> loose_reader::read_async() const {
  return verified_read(files_, uri_, entry_.payload);
}
async::task<result<loose_storage>> loose_storage::open_async(std::shared_ptr<files::service> files,
                                                             std::string root_uri) {
  if (!files || !root_uri.ends_with('/'))
    co_return error::invalid_argument;
  auto manifest = co_await io::read_all_async(files, root_uri + "manifest.json");
  if (!manifest)
    co_return manifest.error();
  const auto registry = decode_loose_manifest(*manifest);
  if (!registry)
    co_return registry.error();
  auto bytes = co_await verified_read(files, root_uri + registry->path(), *registry);
  if (!bytes)
    co_return bytes.error();
  auto entries = decode_loose_registry(*bytes);
  if (!entries)
    co_return entries.error();
  co_return loose_storage{std::move(files), std::move(root_uri), std::move(*entries),
                          registry->digest};
}
result<loose_reader> loose_storage::open(guid id) const {
  const auto found = std::ranges::lower_bound(entries_, id, {}, &loose_entry::id);
  if (found == entries_.end() || found->id != id)
    return error::not_found;
  return loose_reader{files_, root_ + found->payload.path(), *found};
}
}
