// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cue_movie.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace cue {

// A movie often contains a second, differently encoded copy of the room.
// Estimate how much of the already-rendered still can show through the movie.
// The matte belongs to the presentation, never to the neural frame history.
class SceneComposite {
public:
    void reset();
    bool apply(const VideoFrame& backdrop, int x, int y, const VideoFrame& source,
               VideoFrame& display, const VideoFrame* before_character = nullptr, bool still = false);

private:
    using Color = std::array<int, 3>;
    struct Cell { int error, motion, weight, reach, peak; };
    struct History {
        Color color{};
        int weight = 0;
        int matches = 0;
    };
    int cols_ = 0, rows_ = 0;
    int x_ = 0, y_ = 0;
    double time_ = -1;
    std::vector<History> history_;
    std::vector<Cell> cells_;
    std::vector<int> line_;

    void feather(bool left, bool right, bool top, bool bottom);
    void write_alpha(VideoFrame& display);
};

} // namespace cue
