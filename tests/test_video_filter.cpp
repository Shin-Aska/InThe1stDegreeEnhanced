// SPDX-License-Identifier: GPL-3.0-only
#include "artwork.hpp"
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

void check(const cue::VideoFrame& source, const cue::VideoFrame& result, int scale = 2)
{
    require(result.width == source.width * scale && result.height == source.height * scale &&
        result.rgba.size() == source.rgba.size() * scale * scale &&
        result.seconds == source.seconds, "Incorrect frame scale or timestamp");
    require(result.rgba[0] < 90 && result.rgba[result.rgba.size()-4] > 140, "Wrong levels or orientation");
    for (std::size_t i = 3; i < result.rgba.size(); i += 4)
        require(result.rgba[i] == 255, "Output is not opaque");
}

// A moving diagonal tests all subpixel phases. At disc resolution
// the light and dark sides should remain in the same place after restoration.
void check_reconstruction(cue::VideoFilter& filter)
{
    filter.reset_history();
    auto frame = pattern(47, 33);
    const auto check_edge = [&](const cue::VideoFrame& result) {
        require(filter.mode() == cue::VideoMode::remastered, "Reconstruction fell back");
        constexpr int scale = 6;
        check(frame, result, scale);
        int total = 0;
        for (int y = 0; y < frame.height; ++y) {
            for (int x = 0; x < frame.width; ++x) {
                const int i = 4*(y*frame.width+x);
                const int j = 4*scale*(y*result.width+x);
                int mean = 0;
                for (int v = 0; v < scale; ++v)
                    for (int u = 0; u < scale; ++u)
                        mean += result.rgba[j+4*(v*result.width+u)+1];
                mean = (mean+scale*scale/2)/(scale*scale);
                const int original = frame.rgba[i+1];
                require((mean < 128) == (original < 128), "Reconstruction moved an edge");
                total += mean > original ? mean-original : original-mean;
            }
        }
        require(total < 8*frame.width*frame.height, "Reconstruction changed scene brightness");
    };
    for (int step = 0; step < 4; ++step) {
        frame.seconds += 1.0/15;
        for (int y = 0; y < frame.height; ++y) {
            for (int x = 0; x < frame.width; ++x) {
                const int i = 4*(y*frame.width+x);
                const auto level = static_cast<std::uint8_t>(x < 11+y/2+step ? 46 : 208);
                frame.rgba[i] = frame.rgba[i+1] = frame.rgba[i+2] = level;
            }
        }
        check_edge(filter.apply(frame));
        cue::VideoFrame still;
        bool face = false;
        require(filter.restore_still(frame, still, face) && !face, "Missing scene reconstruction");
        check_edge(still);
    }
}

void check_artwork()
{
    auto input = pattern(15, 13);
    for (std::size_t k=0; k<input.rgba.size(); ++k)
        input.rgba[k] = static_cast<std::uint8_t>((k*37+k/3)%256);
    const auto doc = cue::scale_art(input, cue::ArtKind::evidence);
    const auto overlay = cue::scale_art(input, cue::ArtKind::overlay);
    require(doc.width == 30 && doc.height == 26 && doc.rgba.size() == input.rgba.size()*4,
            "Wrong document size");
    for (int y=0; y<input.height; ++y) {
        for (int x=0; x<input.width; ++x) {
            const auto p = 4*(y*input.width+x);
            const auto q = 8*(2*y*input.width+x);
            const auto stride = doc.width*4;
            for (int c=0; c<4; ++c) {
                int sum = 0;
                for (int off : {0,4,stride,stride+4}) {
                    sum += doc.rgba[q+off+c];
                    require(overlay.rgba[q+off+3]==input.rgba[p+3], "Overlay alpha moved");
                }
                require(sum==input.rgba[p+c]*4, "Evidence is no longer reversible");
            }
        }
    }
    cue::VideoFrame ink{3,1,0,{0,0,0,0,255,255,255,255,0,0,0,0}};
    const auto glyph = cue::scale_art(ink, cue::ArtKind::glyph);
    for (int x=0; x<6; ++x) {
        require(glyph.rgba[x*4+3]==ink.rgba[(x/2)*4+3] && glyph.rgba[x*4]==255,
                "Vertical type stroke or transparent border changed");
    }
}
} // namespace

int main(int argc, char** argv) try
{
    const bool gpu = argc == 2 && std::string_view(argv[1]) == "--gpu";
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    {
        check_artwork();
        cue::VideoFilter filter;
        cue::VideoFrame still;
        bool face = false;
        require(!filter.restore_still(pattern(9, 5), still, face), "Original mode processed a still");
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
            require(filter.mode() == cue::VideoMode::ai && !filter.face_unavailable(), "Smart Upscale initialization failed");
            const auto denoised = filter.apply(input);
            check(input, denoised);
            require(!filter.face_applied() && denoised.rgba != soft.rgba, "Invalid Smart Upscale output");
            const auto next = pattern(48, 32);
            check(next, filter.apply(next));
            require(filter.apply(input).rgba == denoised.rgba, "Changing dimensions left stale pixels");
            require(filter.mode() == cue::VideoMode::ai, "Unexpected AI fallback");
        } else {
            require(filter.ai_unavailable() && filter.mode() == cue::VideoMode::soft &&
                filter.apply(input).rgba == soft.rgba, "Missing software fallback");
        }
        filter.select(cue::VideoMode::remastered);
        if (gpu) {
            const auto fresh = filter.apply(input);
            require(filter.mode() == cue::VideoMode::remastered && !filter.remastered_unavailable(),
                    "Neural Restoration GPU initialization failed");
            check(input, fresh, 6);
            require(!filter.face_unavailable(), "Neural Restoration lost its face model");
            require(!filter.face_applied(), "Unindexed image received face detail");
            // Exercise both history buffers. Display-only detail must never
            // accumulate when the decoded picture is stationary.
            auto repeat = input;
            for (int i = 0; i < 6; ++i) {
                repeat.seconds += 1.0/15;
                require(filter.apply(repeat).rgba == fresh.rgba, "Stationary movie detail drifted");
            }
            auto translucent = pixel;
            translucent.rgba[3] = 105;
            const auto& small = filter.apply(translucent);
            require(small.width == 6 && small.height == 6, "Wrong refinement size at a single pixel");
            for (std::size_t i = 3; i < small.rgba.size(); i += 4) {
                require(small.rgba[i] == 105, "Detail processing changed alpha");
                require(small.rgba[i-2] == small.rgba[1], "Constant input acquired a subpixel pattern");
            }
            filter.select(cue::VideoMode::ai);
            require(!filter.face_unavailable() && !filter.face_applied(), "Stale Smart Upscale portrait state");
            filter.select(cue::VideoMode::remastered);
            require(filter.apply(input).rgba == fresh.rgba,
                    "Returning to Neural Restoration changed the preset");
            require(fresh.rgba != soft.rgba, "Neural Restoration silently used the software filter");
            auto previous = input;
            previous.seconds -= 1.0/15;
            for (std::size_t i = 0; i < previous.rgba.size(); i += 4)
                previous.rgba[i] += 12;
            filter.apply(previous);
            const auto consecutive = filter.apply(input);
            require(consecutive.rgba != fresh.rgba, "No temporal input on consecutive frames");
            filter.reset_history();
            const auto& held = filter.apply(previous);
            const auto pixels = held.rgba;
            const auto photo = pattern(39,27);
            require(filter.restore_still(photo,still,face) && !face, "Missing still network");
            check(photo,still,6);
            cue::VideoFrame title;
            require(filter.restore_still(photo,title,face,false), "Missing title reconstruction");
            check(photo,title);
            // For a plain linear stretch each middle sample would match the 2x image.
            int different = 0;
            for (int y = 0; y < title.height; ++y) {
                for (int x = 0; x < title.width; ++x) {
                    const int i = 4*(y*title.width+x)+1;
                    const int j = 4*((3*y+1)*still.width+3*x+1)+1;
                    if (still.rgba[j] != title.rgba[i]) ++different;
                }
            }
            require(different > title.width, "Missing learned subpixel correction");
            require(held.rgba==pixels && filter.apply(input).rgba==consecutive.rgba,
                    "Still restoration changed a held movie frame or its history");
            const auto art = still.rgba;
            require(filter.restore_still(input,still,face) && filter.restore_still(photo,still,face) &&
                    art==still.rgba, "Still image inherited a different scene");
            auto other_shot = previous;
            for (std::size_t i = 0; i < other_shot.rgba.size(); i += 4)
                for (int c = 0; c < 3; ++c) other_shot.rgba[i+c] += 32;
            filter.apply(other_shot);
            require(filter.apply(input).rgba == fresh.rgba, "A hard cut inherited the preceding shot");
            filter.apply(previous);
            filter.reset_history();
            require(filter.apply(input).rgba == fresh.rgba, "New movie inherited history");
            previous.seconds = 0;
            filter.apply(previous);
            require(filter.apply(input).rgba == fresh.rgba, "Skipped frames retained history");
            filter.apply(pattern(48,32));
            require(filter.apply(input).rgba == fresh.rgba, "Resize inherited history");
            filter.select(cue::VideoMode::ai);
            check(input, filter.apply(input));
            filter.select(cue::VideoMode::remastered);
            require(filter.apply(input).rgba == fresh.rgba, "Switching filters changed the input");
            check_reconstruction(filter);
        } else {
            require(filter.remastered_unavailable() && filter.mode() == cue::VideoMode::soft &&
                filter.apply(input).rgba == soft.rgba, "Missing Neural Restoration software fallback");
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
