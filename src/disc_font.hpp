// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mohawk.hpp"

#include <array>
#include <string_view>

namespace story {

// One horizontal strip of monochrome glyphs, decoded without GDI.
struct Font {
    mohawk::Bitmap atlas;
    std::array<int, 256> x{}, width{};
    Font(disc::Image& image, std::string_view path);
    [[nodiscard]] int measure(std::string_view text) const
    {
        int pixels = 0;
        for (unsigned char c : text) pixels += width[c < 32 || c > 126 ? '?' : c];
        return pixels;
    }
};

} // namespace story
