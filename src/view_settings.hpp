// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "video_filter.hpp"

#include <filesystem>
#include <optional>
#include <string_view>

namespace cue {

std::optional<VideoMode> parse_video_mode(std::string_view name);

// Keep user choices separate from session overrides and graphics fallbacks.
struct ViewSettings {
    VideoMode video = VideoMode::ai;
    bool denoise = true;
    bool fullscreen = false;

    static ViewSettings load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
};

} // namespace cue
