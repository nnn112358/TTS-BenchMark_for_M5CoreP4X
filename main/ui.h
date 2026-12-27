// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_state.h"

#include <string>

namespace corep4x {

void draw_ui();
void update_result_ui(const SynthResult &r, const std::string &status);
void handle_touch(int tx, int ty);

}  // namespace corep4x
