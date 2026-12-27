// SPDX-License-Identifier: GPL-3.0-only
#include "video_filter.hpp"

#include <algorithm>
#include <stdexcept>

namespace cue {
namespace {

void resize(VideoFrame& target, const VideoFrame& input, int scale)
{
    target.width = input.width * scale;
    target.height = input.height * scale;
    target.seconds = input.seconds;
    target.rgba.resize(static_cast<std::size_t>(target.width) * target.height * 4);
}

std::uint8_t channel(float value)
{
    return static_cast<std::uint8_t>(std::clamp(value + 0.5f, 0.f, 255.f));
}

// Give neighboring pixels less weight across color boundaries. This is spatial
// only, so a cut, a skipped frame or a tape change leaves no image history.
void smooth(const VideoFrame& frame, VideoFrame& target, VideoMode mode)
{
    const int w = frame.width, h = frame.height, stride = 4 * w;
    // The restoration models already suppress compression artifacts. Restrict
    // the extra smoothing to small color differences to preserve facial edges.
    const float range = mode == VideoMode::remastered ? 512.f : 8400.f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int i = y * stride + 4 * x;
            const auto* p = frame.rgba.data() + i;
            float dr = 0, dg = 0, db = 0, weight = 1, edge = 0;
            for (const int offset : {x ? -4 : 0, x+1 < w ? 4 : 0, y ? -stride : 0, y+1 < h ? stride : 0}) {
                const float r = float(p[offset] - p[0]), g = float(p[offset+1] - p[1]), b = float(p[offset+2] - p[2]);
                const float distance = 1 + (r*r + 2*g*g + b*b) / range;
                const float amount = 1.1f / (distance * distance);
                dr += r * amount;
                dg += g * amount;
                db += b * amount;
                weight += amount;
                edge -= .299f*r + .587f*g + .114f*b;
            }
            // The network already restores local contrast.
            const float detail = mode == VideoMode::soft ? .0125f * edge : 0.f;
            auto* out = target.rgba.data() + i;
            out[0] = channel(p[0] + dr/weight + detail);
            out[1] = channel(p[1] + dg/weight + detail);
            out[2] = channel(p[2] + db/weight + detail);
            out[3] = p[3];
        }
    }
}

// At 2x every destination center is a quarter pixel to one side of its
// nearest original. These are the two mirrored Catmull-Rom kernels.
template<class Input, class Store>
void double_line(const Input* line, int count, int step, Store store)
{
    for (int i = 0; i < count; ++i) {
        const float a = line[std::max(0, i-2)*step], b = line[std::max(0, i-1)*step];
        const float c = line[i*step];
        const float d = line[std::min(count-1, i+1)*step], e = line[std::min(count-1, i+2)*step];
        store(i*2,   (-3*a + 29*b + 111*c - 9*d) / 128);
        store(i*2+1, (-9*b + 111*c + 29*d - 3*e) / 128);
    }
}

} // namespace

const VideoFrame& VideoFilter::denoised(const VideoFrame& source)
{
    resize(smoothed_, source, 1);
    smooth(source, smoothed_, mode_);
    return smoothed_;
}

const VideoFrame& VideoFilter::apply(const VideoFrame& frame, MovieKind kind)
{
    character_applied_ = false;
    redraw_applied_ = false;
    if (mode_ == VideoMode::original) return frame;
    // Bound scratch memory for unrelated movies opened through the browser.
    if (frame.width <= 0 || frame.height <= 0 || frame.width > 2048 || frame.height > 2048 ||
        frame.width * frame.height > 1024 * 1024) return frame;

    // Keep the stabilized movie before display-only hair and fabric detail.
    // Rotate the buffers here, before overwriting the 2x intermediate.
    if (mode_ == VideoMode::remastered) std::swap(previous_display_, output_);
    resize(output_, frame, 2);
    if (neural()) {
        try {
            return upscale(frame, kind);
        } catch (const std::runtime_error& error) {
            fallback(error.what());
        }
    }

    resize(smoothed_, frame, 1);
    smooth(frame, smoothed_, VideoMode::soft);
    const int stride = output_.width * 4;
    horizontal_.resize(stride * frame.height);
    for (int y = 0; y < frame.height; ++y) {
        for (int ch = 0; ch < 4; ++ch) {
            double_line(smoothed_.rgba.data() + y * frame.width * 4 + ch, frame.width, 4,
                [&](int x, float value) { horizontal_[y*stride + 4*x + ch] = value; });
        }
    }
    for (int i = 0; i < stride; ++i) {
        double_line(horizontal_.data() + i, frame.height, stride,
            [&](int y, float value) { output_.rgba[y*stride + i] = channel(value); });
    }
    return output_;
}

} // namespace cue
