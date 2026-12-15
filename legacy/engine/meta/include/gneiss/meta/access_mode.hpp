// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <cstdint>
#include <type_traits>

namespace gneiss::meta {
/** 实例与能力视图的访问权限上限；具体操作由对象的操作表决定。 */
enum class access_mode : std::uint8_t { read_only, read_write };

template <access_mode Access>
inline constexpr bool is_mutable_v = Access == access_mode::read_write;
template <access_mode Access> inline constexpr bool is_const_v = Access == access_mode::read_only;

template <access_mode Access>
concept mutable_access = is_mutable_v<Access>;

template <class T, access_mode Access>
using access_type_t = std::conditional_t<is_mutable_v<Access>, T, std::add_const_t<T>>;
template <class T, access_mode Access> using access_pointer_t = access_type_t<T, Access>*;
template <class T, access_mode Access> using access_reference_t = access_type_t<T, Access>&;
template <class T>
inline constexpr access_mode access_mode_of_v =
    std::is_const_v<std::remove_reference_t<T>> ? access_mode::read_only : access_mode::read_write;
}
