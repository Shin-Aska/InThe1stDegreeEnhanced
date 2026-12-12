// SPDX-License-Identifier: GPL-3.0-only
#include "disc_font.hpp"

#include <stdexcept>

namespace story {
namespace {

void verify(bool ok)
{
    if (!ok) throw std::runtime_error("Invalid bitmap font on Disc 1");
}

int octet(std::span<const std::byte> b, std::size_t i)
{
    verify(i < b.size());
    return std::to_integer<int>(b[i]);
}

int word(std::span<const std::byte> b, std::size_t i)
{
    return octet(b, i) | (octet(b, i + 1) << 8);
}

std::span<const std::byte> font_resource(std::span<const std::byte> b)
{
    // FON files store a FONT resource (type 8) in a New Executable directory.
    const auto ne = word(b, 0x3c);
    verify(word(b, ne) == 0x454e);
    const std::size_t table = ne + word(b, ne + 0x24);
    const auto shift = word(b, table);
    verify(shift <= 16);
    for (std::size_t i = table + 2; word(b, i); i += 8 + 12 * word(b, i+2)) {
        if (word(b, i) != 0x8008 || word(b, i+2) == 0) continue;
        const auto at = std::size_t(word(b, i+8)) << shift;
        const auto size = std::size_t(word(b, i+10)) << shift;
        verify(at <= b.size() && size <= b.size() - at);
        return b.subspan(at, size);
    }
    throw std::runtime_error("Disc font has no bitmap data");
}

} // namespace

Font::Font(disc::Image& image, std::string_view path)
{
    auto file = image.open_file(path);
    verify(file.size() <= 65536);
    std::vector<std::byte> bytes(static_cast<std::size_t>(file.size()));
    verify(file.read(bytes) == bytes.size());
    const auto b = font_resource(bytes);
    verify(word(b, 0) == 0x200);
    const int first = octet(b, 95), last = octet(b, 96);
    atlas.height = word(b, 88);
    verify(first <= 32 && last >= 126 && atlas.height > 0 && atlas.height <= 32);
    atlas.width = 0;
    for (int c = 32; c <= 126; ++c) {
        width[c] = word(b, 118 + 4 * (c - first));
        verify(width[c] <= 32);
        x[c] = atlas.width;
        atlas.width += width[c] + 2;
    }
    atlas.pixels.resize(atlas.height * atlas.width);
    for (int c = 32; c <= 126; ++c) {
        const int at = word(b, 120 + 4 * (c - first));
        for (int y = 0; y < atlas.height; ++y) {
            for (int i = 0; i < width[c]; ++i) {
                const auto mask = octet(b, at + (i / 8) * atlas.height + y);
                atlas.pixels[y * atlas.width + x[c] + i] = (mask >> (7 - i % 8)) & 1;
            }
        }
    }
}

} // namespace story
