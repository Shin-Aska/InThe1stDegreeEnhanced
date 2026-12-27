// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "view_settings.hpp"

#include <SDL3/SDL_video.h>
#include <vector>

namespace cue {

struct Monitor {
    SDL_DisplayID id;
    std::string key, label;
};

std::vector<Monitor> monitors();
DisplayMode window_mode(SDL_Window* window);
DisplayMode apply_display(SDL_Window* window, DisplayMode mode, std::string_view monitor);

} // namespace cue
