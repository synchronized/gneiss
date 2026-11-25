// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/access_mode.hpp>

namespace gneiss::meta::cap {
struct sequence_ops;
struct representation_ops;
template <class T> struct sequence_traits;
template <class T> struct representation_traits;
class sequence_facade;
class representation_facade;
template <access_mode Access> class basic_sequence_view;

/** 具有逻辑元素的序列。元素地址与写入权限由模型决定。 */
struct sequence {
  using ops_type = sequence_ops;
  using facade_type = sequence_facade;
  template <class T> using traits_type = sequence_traits<T>;
  template <access_mode Access> using view_type = basic_sequence_view<Access>;
};

/** 类型级表示转换。编码与解码在调用期间借用实际值。 */
struct representation {
  using ops_type = representation_ops;
  using facade_type = representation_facade;
  template <class T> using traits_type = representation_traits<T>;
};

using const_sequence_view = basic_sequence_view<access_mode::read_only>;
using sequence_view = basic_sequence_view<access_mode::read_write>;
}
