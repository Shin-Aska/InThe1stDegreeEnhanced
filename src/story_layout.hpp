// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "view_settings.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace story {

// SDL maps this space to the output, including the inverse mapping for events.
// Limit the span on 32:9 so the case file stays within reach.
inline SDL_Point canvas_size(cue::Layout layout, int width, int height)
{
    if (layout == cue::Layout::classic) return {640, 520};
    if (layout == cue::Layout::widescreen || height <= 0 || width <= 0) return {960, 540};
    return {std::clamp(int(std::lround(540.0 * width / height)), 675, 1290), 540};
}

inline SDL_FRect fit(float width, float height, const SDL_FRect& bounds)
{
    const auto scale = std::min(bounds.w / width, bounds.h / height);
    const auto w = width * scale;
    const auto h = height * scale;
    return {bounds.x + (bounds.w - w) / 2, bounds.y + (bounds.h - h) / 2, w, h};
}

struct WideLayout {
    static constexpr float top = 40, bottom = 540, height = bottom-top;
    float width = 0;
    SDL_FRect picture{}, file{}, controls{};
    bool horizontal = false, side = false;

    // Keep navigation anchored to the canvas. Size the picture area for a
    // 2:1 interview, even when showing a narrower movie, page or verdict.
    void arrange(int canvas, float w, float h, bool full_height, bool document = false)
    {
        width = float(canvas);
        horizontal = width < 750;
        side = width >= 1220;
        if (horizontal) {
            file = {0, bottom-34, width, 34};
        } else {
            const float split = side ? 2*height : std::min(width-184, 768.f);
            file = {split, top, width-split, height};
        }

        SDL_FRect area{0, top, horizontal ? width : file.x, horizontal ? height-file.h : height};
        controls = {};
        if (side && !full_height) {
            controls = {file.x, top+146, file.w, height-206};
        } else if (!full_height || (horizontal && document)) {
            // Compact readers keep the document list above the bottom bar.
            const float picture_h = horizontal ? std::min(area.w/2,368.f) : area.w/2;
            controls = {0, top+picture_h, area.w, area.h-picture_h};
            area.h = picture_h;
        }
        if (document) area.w -= 20; // Include the scrollbar in the centered page.
        picture = fit(w,h,area);
    }
};

} // namespace story
