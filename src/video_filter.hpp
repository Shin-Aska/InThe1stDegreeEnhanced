// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cue_movie.hpp"

namespace cue {

enum class VideoMode { original, soft, ai, remastered };

class VideoFilter {
public:
    VideoFilter();
    ~VideoFilter();
    void select(VideoMode mode);
    VideoMode mode() const { return mode_; }
    bool ai_unavailable() const { return unavailable_; }
    bool remastered_unavailable() const { return remastered_unavailable_; }
    void reset_history();
    bool neural() const { return mode_ == VideoMode::ai || mode_ == VideoMode::remastered; }
#ifdef IN1D_FILTER_STUDY
    bool face_detail = true; // Used only by the offline comparison tools.
#endif
    bool face_applied() const;
    bool face_unavailable() const;

    // Still restoration must not advance movie history or overwrite a prepared frame.
    bool restore_still(const VideoFrame& source, VideoFrame& result, bool& portrait,
                       bool full_resolution = true);

    // The caller owns the original frame. Enhanced pixels live until the next call.
    const VideoFrame& apply(const VideoFrame& frame);

private:
#ifndef IN1D_FILTER_STUDY
    static constexpr bool face_detail = true;
#endif
    struct Network;
    const VideoFrame& denoised(const VideoFrame& source);
    void upscale(const VideoFrame& input);
    void resolve(VideoFrame& image);
    void fallback(const char* reason);

    VideoMode mode_ = VideoMode::original;
    bool unavailable_ = false;
    bool remastered_unavailable_ = false;
    std::unique_ptr<Network> network_;
    std::unique_ptr<Network> remaster_, still_;
    bool still_unavailable_ = false;
    std::unique_ptr<Network> resolution_;
    bool resolution_unavailable_ = false;
    VideoFrame resolved_;
    VideoFrame smoothed_, output_;
    std::vector<float> horizontal_;
};

} // namespace cue
