// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "assets/asset_browser_model.hpp"

#include <gneiss/tooling/import/asset_index.hpp>
#include <gneiss/tooling/import/asset_sidecar.hpp>

#include <algorithm>
#include <map>
#include <string_view>

namespace gneiss::editor {
namespace {

[[nodiscard]] std::string path_utf8(const std::filesystem::path& path) {
  const auto text = path.generic_u8string();
  return {reinterpret_cast<const char*>(text.data()), text.size()};
}

[[nodiscard]] std::filesystem::path utf8_path(std::string_view text) {
  return std::filesystem::path(
      std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

[[nodiscard]] bool is_within(const std::filesystem::path& root,
                             const std::filesystem::path& candidate) {
  const auto relative = candidate.lexically_relative(root);
  return !relative.empty() && relative != "." && *relative.begin() != "..";
}

[[nodiscard]] asset_browser_status
source_status(const std::filesystem::path& source, const std::filesystem::path& asset_root,
              const gneiss::tooling::asset_index_entry& indexed) {
  std::string hash;
  if (gneiss::tooling::hash_source_file(source, hash).result !=
      gneiss::tooling::asset_index_result::success) {
    return asset_browser_status::missing;
  }
  if (hash != indexed.content_hash || indexed.importer_id != "gneiss.gltf" ||
      indexed.importer_version != gneiss::tooling::gltf_importer_version) {
    return asset_browser_status::stale;
  }
  constexpr std::string_view scheme = "asset://";
  for (const auto& uri : indexed.output_uris) {
    const auto output = std::filesystem::weakly_canonical(
        asset_root / utf8_path(std::string_view(uri).substr(scheme.size())));
    if (!is_within(asset_root, output) || !std::filesystem::is_regular_file(output)) {
      return asset_browser_status::stale;
    }
  }
  return asset_browser_status::ready;
}

} // namespace

asset_browser_result asset_browser_model::refresh(const std::filesystem::path& project_root,
                                                  const std::filesystem::path& asset_root) {
  if (project_root.empty() || asset_root.empty()) {
    return asset_browser_result::invalid_argument;
  }
  {
    const auto canonical_project = std::filesystem::weakly_canonical(project_root);
    const auto canonical_assets = std::filesystem::weakly_canonical(asset_root);
    if (!std::filesystem::is_directory(canonical_project) ||
        !std::filesystem::is_directory(canonical_assets) ||
        !is_within(canonical_project, canonical_assets)) {
      return asset_browser_result::invalid_argument;
    }

    gneiss::tooling::asset_index index;
    const auto loaded = gneiss::tooling::load_asset_index(
        canonical_project / ".gneiss" / "asset-index.json", index);
    if (loaded.result != gneiss::tooling::asset_index_result::success &&
        loaded.result != gneiss::tooling::asset_index_result::not_found) {
      diagnostic_ = loaded.diagnostic;
      return asset_browser_result::invalid_index;
    }
    std::map<std::string, const gneiss::tooling::asset_index_entry*> indexed_sources;
    for (const auto& entry : index.entries) {
      indexed_sources.emplace(entry.source_path, &entry);
    }

    std::vector<asset_browser_entry> pending;
    const auto source_root = canonical_project / "sources";
    if (std::filesystem::is_directory(source_root)) {
      for (const auto& item : std::filesystem::recursive_directory_iterator(source_root)) {
        if (!item.is_regular_file()) {
          continue;
        }
        const auto canonical = std::filesystem::weakly_canonical(item.path());
        if (!is_within(source_root, canonical)) {
          continue;
        }
        const auto relative = path_utf8(canonical.lexically_relative(source_root));
        const auto indexed = indexed_sources.find(relative);
        pending.push_back(
            {.id = "source:" + relative,
             .display_name = path_utf8(canonical.filename()),
             .relative_path = relative,
             .asset_uri = {},
             .kind = asset_browser_kind::source,
             .status = indexed == indexed_sources.end()
                           ? asset_browser_status::untracked
                           : source_status(canonical, canonical_assets, *indexed->second)});
        indexed_sources.erase(relative);
      }
    }
    for (const auto& [relative, indexed] : indexed_sources) {
      pending.push_back({.id = "source:" + relative,
                         .display_name = path_utf8(utf8_path(relative).filename()),
                         .relative_path = relative,
                         .asset_uri = {},
                         .kind = asset_browser_kind::source,
                         .status = asset_browser_status::missing});
    }

    for (std::filesystem::recursive_directory_iterator it(canonical_assets), end; it != end; ++it) {
      const auto& item = *it;
      if (item.path() == canonical_assets / asset::project_loose_directory) {
        it.disable_recursion_pending();
        continue;
      }
      if (!item.is_regular_file() || item.path().extension() == ".meta") {
        continue;
      }
      const auto canonical = std::filesystem::weakly_canonical(item.path());
      if (!is_within(canonical_assets, canonical)) {
        continue;
      }
      const auto relative = path_utf8(canonical.lexically_relative(canonical_assets));
      const auto imported = std::string_view(relative).starts_with("imported/");
      guid id;
      if ((relative.ends_with(".png") || relative.ends_with(".ktx2") ||
           relative.ends_with(".material.json")) &&
          std::filesystem::exists(std::filesystem::path{canonical} += ".meta")) {
        auto identity = tooling::read_asset_identity(canonical);
        if (!identity) {
          diagnostic_ = identity.error();
          return asset_browser_result::invalid_index;
        }
        id = *identity;
      }
      pending.push_back({.id = "asset:" + relative,
                         .display_name = path_utf8(canonical.filename()),
                         .relative_path = relative,
                         .asset_uri = "asset://" + relative,
                         .kind = imported ? asset_browser_kind::imported_output
                                          : asset_browser_kind::authored_asset,
                         .status = asset_browser_status::ready,
                         .asset_id = id});
    }
    std::ranges::sort(pending, {}, &asset_browser_entry::id);
    if (!selection_.empty() && std::ranges::none_of(pending, [this](const auto& entry) {
          return entry.id == selection_;
        })) {
      selection_.clear();
    }
    entries_ = std::move(pending);
    diagnostic_.clear();
    return asset_browser_result::success;
  }
}

bool asset_browser_model::select(std::string_view id) noexcept {
  const auto found = std::ranges::find(entries_, id, &asset_browser_entry::id);
  if (found == entries_.end()) {
    return false;
  }
  selection_ = found->id;
  return true;
}

[[nodiscard]] bool is_mesh_asset(const asset_browser_entry& entry) {
  return entry.asset_uri.ends_with(".gneiss-mesh") || entry.asset_uri.ends_with(".mesh.json");
}

[[nodiscard]] bool is_material_asset(const asset_browser_entry& entry) {
  return entry.asset_uri.ends_with(".material.json");
}

[[nodiscard]] bool is_prefab_asset(const asset_browser_entry& entry) {
  return entry.asset_uri.ends_with(".prefab.json");
}

[[nodiscard]] const asset_browser_entry*
find_material_for_mesh(const std::vector<asset_browser_entry>& entries,
                       const asset_browser_entry& mesh) {
  const auto models = mesh.asset_uri.find("/models/");
  const auto prefix =
      models == std::string::npos ? std::string{} : mesh.asset_uri.substr(0U, models);
  const auto preferred = prefix + "/materials/material-0.material.json";
  const auto exact = std::ranges::find(entries, preferred, &asset_browser_entry::asset_uri);
  if (exact != entries.end() && !exact->asset_id) {
    return &*exact;
  }
  const auto found = std::ranges::find_if(entries, [&prefix](const auto& entry) {
    return is_material_asset(entry) && !entry.asset_id &&
           (prefix.empty() || entry.asset_uri.starts_with(prefix + "/materials/"));
  });
  return found == entries.end() ? nullptr : &*found;
}

} // namespace gneiss::editor
