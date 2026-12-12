// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "disc_image.hpp"

#include <optional>

namespace cue {

// The supplied QuickTime movies use 600 Hz for both the movie and video
// clocks. Audio media offsets are in PCM samples. A media offset of -1
// denotes a blank interval on the presentation timeline.
struct MovieEdit {
    std::int64_t begin, end, media;
};

struct MovieEdits {
    static constexpr int rate = 600;
    static constexpr std::size_t max_edits = 32;
    std::int64_t duration = 0;
    int sample_rate = 0;
    std::vector<MovieEdit> video, audio;
};

// Returns empty for other layouts, which use FFmpeg's own edit handling.
std::optional<MovieEdits> read_movie_edits(disc::File& source, std::uint64_t& bytes_read);

} // namespace cue
