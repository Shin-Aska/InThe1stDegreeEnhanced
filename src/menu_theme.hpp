// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <SDL3/SDL.h>

namespace cue::menu {
// Colors sampled from the two states of the office shelf artwork.
inline constexpr SDL_Color bar_black{0,0,0,255}, bar_blue{12,115,180,255}, bar_red{255,51,0,255};
inline constexpr SDL_Color bar_amber{255,156,57,255}, bar_gold{255,224,141,255}, bar_white{255,255,255,255};
inline constexpr SDL_Color bar_hover{6,49,78,255}, bar_rule{83,49,20,255};

inline Uint8* window_icon_pixels()
{
    static Uint8 pixels[] = {
#include "window_icon.inc"
    };
    static_assert(sizeof(pixels) == 64 * 64 * 4);
    return pixels;
}

inline void set_window_icon(SDL_Window* window)
{
    if (auto* icon = SDL_CreateSurfaceFrom(64, 64, SDL_PIXELFORMAT_RGBA32, window_icon_pixels(), 64 * 4)) {
        SDL_SetWindowIcon(window, icon);
        SDL_DestroySurface(icon);
    }
}
} // namespace cue::menu
