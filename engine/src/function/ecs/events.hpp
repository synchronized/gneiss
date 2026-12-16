// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <list>
#include <map>
#include <memory>
#include <typeindex>
#include <vector>

namespace gneiss::ecs::detail {
struct batch {
  virtual ~batch() = default;
  virtual void append(batch& other) = 0;
};
template <class T> struct events final : batch {
  std::vector<T> values;
  void append(batch& other) override {
    auto& source = static_cast<events&>(other).values;
    values.insert(values.end(), std::make_move_iterator(source.begin()),
                  std::make_move_iterator(source.end()));
  }
};
using mailbox = std::map<std::type_index, std::unique_ptr<batch>>;
struct publication {
  mailbox payload;
  std::size_t count{};
};
using publications = std::list<publication>;
inline void merge(mailbox& target, mailbox& batch_values) {
  for (auto& [key, source] : batch_values) {
    auto& dest = target[key];
    if (dest)
      dest->append(*source);
    else
      dest = std::move(source);
  }
}
}
