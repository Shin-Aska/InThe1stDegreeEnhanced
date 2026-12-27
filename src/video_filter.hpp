// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cue_movie.hpp"

#include <array>
#include <string_view>

namespace cue {

enum class VideoMode { original, soft, ai, remastered };
enum class MovieKind { standard, scenery, travel };

// Disc lookup keys have uppercase names and forward slashes.
constexpr MovieKind movie_kind(std::string_view path)
{
    if (path == "MOVIES1/NIS/140.MOV" || path == "MOVIES1/NIS/141.MOV" || path == "MOVIES1/NIS/142.MOV")
        return MovieKind::travel;
    if (path.starts_with("MOVIES1/NIS/") || path.starts_with("MOVIES1/NEWSNIS1/") ||
        path.starts_with("MOVIES2/NEWSNIS2/")) return MovieKind::scenery;
    return MovieKind::standard;
}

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
    // The aligned 2x model is shared. Only Neural Restoration runs the 6x portrait pass.
    bool face_applied() const;
    bool small_portrait_applied() const;
    bool travel_applied() const;
    bool character_applied() const { return character_applied_; }
    bool redraw_applied() const { return redraw_applied_; }
    // At the display boundary the compositor can protect both tracked faces
    // and every sample touched by the final hair and clothing pass.
    struct Subject { float x, y, spacing; };
    static std::array<Subject, 2> subjects(const VideoFrame& frame, bool still);
    const VideoFrame* before_character() const { return character_applied_ ? &output_ : nullptr; }
    bool face_unavailable() const;
    std::string_view renderer_name() const;

    // Still restoration must not advance movie history or overwrite a prepared frame.
    bool restore_still(const VideoFrame& source, VideoFrame& result, bool& portrait,
                       bool full_resolution = true, const VideoFrame** before_detail = nullptr);

    // The caller owns the original frame. Enhanced pixels live until the next call.
    const VideoFrame& apply(const VideoFrame& frame, MovieKind kind = MovieKind::standard);

private:
#ifndef IN1D_FILTER_STUDY
    static constexpr bool face_detail = true;
#endif
    struct Network;
    enum class Finish { standard, smart, artwork, backdrop, exterior, travel };
    const VideoFrame& denoised(const VideoFrame& source);
    const VideoFrame& upscale(const VideoFrame& input, MovieKind kind);
    void resolve(const VideoFrame& source, VideoFrame& image, Finish finish);
    void fallback(const char* reason);

    VideoMode mode_ = VideoMode::original;
    bool unavailable_ = false;
    bool remastered_unavailable_ = false;
    std::unique_ptr<Network> network_;
    std::unique_ptr<Network> remaster_, still_;
    bool still_unavailable_ = false;
    std::unique_ptr<Network> scenery_;
    bool scenery_unavailable_ = false;
    std::unique_ptr<Network> resolution_;
    bool resolution_unavailable_ = false;
    bool character_applied_ = false;
    bool redraw_applied_ = false;
    VideoFrame resolved_;
    VideoFrame previous_disc_, previous_display_, character_output_;
    VideoFrame smoothed_, output_;
    std::vector<float> horizontal_;
};

} // namespace cue
