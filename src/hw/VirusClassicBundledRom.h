/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <cstddef>
#include <cstdint>

namespace virusclassic {

const uint8_t* bundledFirstMidData() noexcept;
size_t bundledFirstMidSize() noexcept;
const uint8_t* bundledSecondMidData() noexcept;
size_t bundledSecondMidSize() noexcept;

} // namespace virusclassic
