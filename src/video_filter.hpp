// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cue_movie.hpp"

namespace cue {

enum class VideoMode { original, soft, ai };

class VideoFilter {
public:
    VideoFilter();
    ~VideoFilter();
    void select(VideoMode mode);
    VideoMode mode() const { return mode_; }
    bool ai_unavailable() const { return unavailable_; }
    bool denoise = true;

    // The caller owns the original frame. Enhanced pixels live until the next call.
    const VideoFrame& apply(const VideoFrame& frame);

private:
    struct Network;
    void upscale(const VideoFrame& input);
    void fallback(const char* reason);

    VideoMode mode_ = VideoMode::original;
    bool unavailable_ = false;
    std::unique_ptr<Network> network_;
    VideoFrame smoothed_, output_;
    std::vector<float> horizontal_;
};

} // namespace cue
