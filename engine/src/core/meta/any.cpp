// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/core/meta/any.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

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
  if (source.type_)
    out.value_ = source;
  return out;
}

any any::borrow(const instance& source) noexcept {
  auto out = borrow(source.as_const());
  out.writable_ = bool(out);
  return out;
}

result<any> any::materialize(const const_instance& source) {
  return materialize(const_value_ref::from_instance(source), source);
}

result<any> any::materialize(const const_value_ref& source, const const_instance& borrowed) {
  if (!source)
    return error::invalid_state;
  const auto* ops = source.type_.access_;
  if (!ops || !ops->size || !ops->alignment || !ops->destroy)
    return error::unsupported;
  if (borrowed.data_ ? !ops->copy_construct : !source.binding_ || !source.binding_->read_construct)
    return error::unsupported;

  const auto alignment = std::align_val_t{ops->alignment};
  auto release = [alignment](void* data) noexcept { ::operator delete(data, alignment); };
  std::unique_ptr<void, decltype(release)> storage{::operator new(ops->size, alignment), release};
  if (borrowed.data_)
    ops->copy_construct(storage.get(), borrowed.data_);
  else {
    const auto status =
        source.binding_->read_construct(source.binding_->state, source.address_, storage.get());
    if (status.failed())
      return status;
  }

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
