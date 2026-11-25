// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "instance_access.hpp"

#include <gneiss/engine/core/meta/any.hpp>

#include <memory>
#include <new>
#include <utility>

namespace gneiss::meta {
any::any(any&& other) noexcept
    : value_(std::exchange(other.value_, {})), owned_ops_(std::exchange(other.owned_ops_, nullptr)),
      writable_(std::exchange(other.writable_, false)) {}

any& any::operator=(any&& other) noexcept {
  if (this != &other) {
    reset();
    value_ = std::exchange(other.value_, {});
    owned_ops_ = std::exchange(other.owned_ops_, nullptr);
    writable_ = std::exchange(other.writable_, false);
  }
  return *this;
}

any::~any() { reset(); }

any any::borrow(const const_instance& source) noexcept {
  any out;
  if (source.data_) {
    out.value_.type_ = source.type_;
    out.value_.data_ = source.data_;
  }
  return out;
}

any any::borrow(const instance& source) noexcept {
  auto out = borrow(source.as_const());
  out.writable_ = source.mutable_data() != nullptr;
  return out;
}

result<any> any::materialize(const const_instance& source) {
  if (!source.type_)
    return error::invalid_state;
  const auto* ops = source.access();
  if (!ops || !ops->size || !ops->alignment || !ops->destroy ||
      !detail::instance_access::can_construct_read(source))
    return error::unsupported;

  const auto alignment = std::align_val_t{ops->alignment};
  auto release = [alignment](void* data) noexcept { ::operator delete(data, alignment); };
  std::unique_ptr<void, decltype(release)> storage{::operator new(ops->size, alignment), release};
  const auto status = detail::instance_access::construct_read(source, storage.get());
  if (status.failed())
    return status;

  any out;
  out.value_.type_ = source.type_;
  out.value_.data_ = storage.release();
  out.owned_ops_ = ops;
  out.writable_ = true;
  return out;
}

result<any> any::clone() const { return materialize(value_); }

instance any::try_borrow() & noexcept {
  if (!writable_)
    return {};
  instance out;
  out.type_ = value_.type_;
  out.data_ = value_.data_;
  return out;
}

void any::reset() noexcept {
  if (owned_ops_) {
    auto* data = const_cast<void*>(value_.data_);
    owned_ops_->destroy(data);
    ::operator delete(data, std::align_val_t{owned_ops_->alignment});
  }
  owned_ops_ = nullptr;
  writable_ = false;
  value_ = {};
}
}
