// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "instance_access.hpp"
#include <gneiss/engine/core/meta/resolve_path.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

namespace gneiss::meta {
namespace {
result<value> read_at(const const_value_ref& root, std::span<const property_step> path,
                      bool persistent) {
  auto current = root.get();
  if (!current)
    return current.error();
  const auto source = current->try_borrow_const();
  if (path.empty())
    return source.read_value();
  auto child = resolve_path(source, path.first(1), persistent);
  return child ? read_at(detail::instance_access::locate(std::move(*child)), path.subspan(1),
                         persistent)
               : result<value>{child.error()};
}

error write_at(const value_ref& root, std::span<const property_step> path, const value& input,
               bool persistent) {
  if (path.empty())
    return root.set(input);
  auto descend = [&](const instance& object) {
    auto child = resolve_path(object, path.first(1), persistent);
    return child ? write_at(detail::instance_access::locate(std::move(*child)), path.subspan(1),
                            input, persistent)
                 : child.error();
  };
  if (auto direct = root.try_borrow(); direct.type())
    return descend(direct);
  return detail::instance_access::edit(root, descend);
}
}

result<value> read_path(const const_instance& root, std::span<const property_step> path,
                        bool persistent) {
  if (!root.type())
    return error::invalid_argument;
  return read_at(detail::instance_access::locate(root), path, persistent);
}

error write_path(const instance& root, std::span<const property_step> path, const value& input,
                 bool persistent) {
  if (!root.type())
    return error::invalid_argument;
  return write_at(detail::instance_access::locate(root), path, input, persistent);
}
}
