// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "capability_fixture.hpp"

namespace capability_test {
m::type type_from_view_in_other_unit() {
  const capability_subject subject;
  return m::view(m::registry_ref{}, subject).type();
}
}
