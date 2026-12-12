// SPDX-License-Identifier: GPL-3.0-only
#include "video_filter.hpp"

#include <SDL3/SDL.h>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

cue::VideoFrame pattern(int w, int h)
{
    cue::VideoFrame frame{w, h, 1.25, {}};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto lum = static_cast<std::uint8_t>((y < h/2 ? 36 : 190) + (x%2)*16);
            frame.rgba.insert(frame.rgba.end(), {lum, lum, lum, 255});
        }
    }
    return frame;
}

void check(const cue::VideoFrame& source, const cue::VideoFrame& result)
{
    require(result.width == source.width * 2 && result.height == source.height * 2 &&
        result.rgba.size() == source.rgba.size() * 4 && result.seconds == source.seconds, "Incorrect 2x frame");
    require(result.rgba[0] < 90 && result.rgba[result.rgba.size()-4] > 140, "Wrong levels or orientation");
    for (std::size_t i = 3; i < result.rgba.size(); i += 4)
        require(result.rgba[i] == 255, "Output is not opaque");
}
} // namespace

int main(int argc, char** argv) try
{
    const bool gpu = argc == 2 && std::string_view(argv[1]) == "--gpu";
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    {
        cue::VideoFilter filter;
        const auto input = pattern(31, 19);
        require(&filter.apply(input) == &input, "Original must pass through unchanged");
        filter.select(cue::VideoMode::soft);
        const auto soft = filter.apply(input);
        check(input, soft);
        const cue::VideoFrame pixel{1, 1, 0, {41, 77, 213, 255}};
        const auto& padded = filter.apply(pixel);
        for (int i = 0; i < 16; ++i) require(padded.rgba[i] == pixel.rgba[i%4], "Edge darkened");
        filter.select(cue::VideoMode::ai);
        if (gpu) {
            require(filter.mode() == cue::VideoMode::ai && filter.denoise, "AI initialization failed");
            const auto denoised = filter.apply(input);
            check(input, denoised);
            filter.denoise = false;
            const auto raw = filter.apply(input);
            check(input, raw);
            require(denoised.rgba != raw.rgba && raw.rgba != soft.rgba, "Missing neural filter or denoising");
            const auto next = pattern(48, 32);
            check(next, filter.apply(next));
            require(filter.apply(input).rgba == raw.rgba, "Changing dimensions left stale pixels");
            require(filter.mode() == cue::VideoMode::ai, "Unexpected AI fallback");
        } else {
            require(filter.ai_unavailable() && filter.mode() == cue::VideoMode::soft &&
                filter.apply(input).rgba == soft.rgba, "Missing software fallback");
        }
        filter.select(cue::VideoMode::original);
        require(filter.apply(input).rgba == pattern(31, 19).rgba, "Filter modified source");
    }
    SDL_Quit();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
