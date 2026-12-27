// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "disc_image.hpp"

#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace cue {

inline constexpr int audio_rate = 48000;
inline constexpr int audio_channels = 2;

struct VideoFrame {
    int width = 0;
    int height = 0;
    double seconds = 0;
    std::vector<std::uint8_t> rgba;
    // Keep the source format after conversion. Palette movies can share
    // the same dithered pixels as the bitmaps displayed during questions.
    bool indexed = false;
};

class Movie {
public:
    explicit Movie(disc::File source);
    ~Movie();
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;

    // Keep a short compressed clip in RAM before starting its playback clock.
    void preload();
    // Decode one packet or drain the decoders at the end of the movie.
    bool advance(std::deque<VideoFrame>& video, std::vector<float>& audio);
    [[nodiscard]] bool has_audio() const;
    [[nodiscard]] double duration() const;
    [[nodiscard]] std::pair<int, int> video_size() const;
    [[nodiscard]] std::uint64_t bytes_read() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace cue
