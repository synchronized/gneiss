// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "ui/panels/material_editor_model.hpp"
#include <gneiss/engine/core/meta/view.hpp>
#include <gneiss/engine/core/meta/resolve_path.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/resource/asset_uri.hpp>
#include <gneiss/engine/resource/material/material_description.hpp>
namespace gneiss::editor {
using namespace gneiss;
error material_editor_model::open(std::string uri, std::string content) {
  if (saving() || is_dirty()) {
    return error::invalid_state;
  }
  if (!uri.starts_with("asset://") || validate_uri(uri).failed()) {
    return error::invalid_argument;
  }
  if (!registry_) {
    auto registry = asset::create_builtin_loader_registry();
    if (!registry) {
      return registry.error();
    }
    registry_ = std::move(*registry);
  }
  auto decoded = asset::decode_material_source(registry_, std::as_bytes(std::span{content}));
  if (!decoded) {
    return decoded.error().error;
  }
  auto encoded = serialization::json::encode(serialization::write_context{registry_}, *decoded);
  if (!encoded) {
    return encoded.error().error;
  }
  auto next =
      std::make_shared<snapshot>(snapshot{.description = *decoded, .encoded = std::move(*encoded)});
  auto baseline = std::make_shared<const std::string>(std::move(content));
  auto status = history_.clear();
  if (status.failed()) {
    return status;
  }
  uri_ = std::move(uri);
  current_ = saved_ = std::move(next);
  baseline_ = std::move(baseline);
  save_status_ = error::success;
  return error::success;
}
error material_editor_model::set_value(const material_property_path& path, const value& input,
                                       std::uint64_t serial) {
  return apply(path, &input, nullptr, serial);
}
error material_editor_model::replace_object(const property_path& path,
                                            const meta::const_instance& source) {
  return apply(path, nullptr, &source, 0);
}
error material_editor_model::apply(const property_path& path, const value* input,
                                   const meta::const_instance* source, std::uint64_t serial) {
  if ((input != nullptr) && input->kind() == value_kind::object) {
    return error::unsupported;
  }
  if (!current_ || path.empty()) {
    return error::invalid_argument;
  }
  auto candidate = current_->description;
  auto root = meta::view(registry_, candidate);
  std::string key = gneiss::property_path_text(path);
  error status;
  if (source != nullptr) {
    auto target = meta::resolve_path(root, path);
    if (!target) {
      return target.error();
    }
    if (target->type().kind() != meta::type_kind::object ||
        source->type().kind() != meta::type_kind::object) {
      return error::unsupported;
    }
    status = target->set(*source);
  } else if (input->kind() == value_kind::guid) {
    auto location = meta::resolve_path(root, path);
    if (!location) {
      return location.error();
    }
    auto written = asset::cap::set_reference_id(*location, std::get<guid>(input->payload));
    status = written ? error::success : written.error();
  } else {
    status = meta::write_path(root, path, *input);
  }
  if (status.failed()) {
    return status;
  }
  const auto diagnostic = validate_material_parameters(candidate.parameters);
  if (diagnostic.error.failed()) {
    return diagnostic.error;
  }
  auto encoded = serialization::json::encode(serialization::write_context{registry_}, candidate);
  if (!encoded) {
    return encoded.error().error;
  }
  auto next = std::make_shared<const snapshot>(
      snapshot{.description = candidate, .encoded = std::move(*encoded)});
  if (next->encoded == current_->encoded) {
    return error::success;
  }
  return history_.execute({
      .label = "修改材质属性",
      .undo =
          [this, before = current_] {
            current_ = before;
            return error::success;
          },
      .redo =
          [this, next] {
            current_ = next;
            return error::success;
          },
      .merge_key = (serial != 0U) ? std::to_string(serial) + key : std::string{},
  });
}
bool material_editor_model::is_dirty() const noexcept {
  return current_ && saved_ && current_->encoded != saved_->encoded;
}
error material_editor_model::discard() noexcept {
  if (saving()) {
    return error::not_ready;
  }
  auto status = history_.clear();
  if (status.ok()) {
    current_ = saved_;
  }
  return status;
}
error material_editor_model::begin_save(files::service& files) {
  if (!current_ || saving()) {
    return error::invalid_state;
  }
  auto status = begin_author_file_save(
      files, {.path = uri_.substr(8), .baseline = *baseline_, .replacement = current_->encoded},
      receipt_);
  save_status_ = status;
  if (status.ok()) {
    pending_ = current_;
    save_status_ = error::not_ready;
  }
  return status;
}
bool material_editor_model::advance() {
  if (!receipt_ || !receipt_->complete) {
    return false;
  }
  save_status_ = receipt_->status;
  if (save_status_.ok()) {
    saved_ = pending_;
    baseline_ = std::shared_ptr<const std::string>(saved_, &saved_->encoded);
  }
  pending_.reset();
  receipt_.reset();
  return save_status_.ok();
}
}
