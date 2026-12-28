// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "scale.slangh"

public float4 shade(float4 value) {
  return value * factor();
}
