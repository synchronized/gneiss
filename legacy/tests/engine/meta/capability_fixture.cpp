// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "capability_fixture.hpp"
#include <gneiss/meta/view.hpp>
#include <gneiss/meta/instance.hpp>

namespace capability_test {
m::type sequence_type_from_module() {
  const subject_sequence subject;
  return m::view(m::registry_ref{}, subject).type();
}
}
