// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/core/meta/any.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

#include <memory>
#include <new>
#include <utility>

namespace gneiss::meta {
any::any(any&& other) noexcept
    : type_(std::exchange(other.type_, {})), address_(std::exchange(other.address_, nullptr)),
      mode_(std::exchange(other.mode_, mode::empty)) {}

any& any::operator=(any&& other) noexcept {
  if (this != &other) {
    reset();
    type_ = std::exchange(other.type_, {});
    address_ = std::exchange(other.address_, nullptr);
    mode_ = std::exchange(other.mode_, mode::empty);
  }
  return *this;
}

any::~any() { reset(); }

any any::borrow(const const_instance& source) noexcept {
  return source.type_ ? any{source.type_, source.data_, mode::const_borrowed} : any{};
}

any any::borrow(const instance& source) noexcept {
  return source.type_ ? any{source.type_, source.data_, mode::borrowed} : any{};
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

  return any{source.type_, storage.release(), mode::heap_owned};
}

result<any> any::clone() const { return materialize(try_borrow_const()); }

instance any::try_borrow() & noexcept {
  if (mode_ != mode::heap_owned && mode_ != mode::borrowed)
    return {};
  return {type_, const_cast<void*>(address_)};
}

void any::reset() noexcept {
  if (owns_value()) {
    const auto* ops = type_.access_;
    auto* data = const_cast<void*>(address_);
    ops->destroy(data);
    ::operator delete(data, std::align_val_t{ops->alignment});
  }
  type_ = {};
  address_ = nullptr;
  mode_ = mode::empty;
}
}
