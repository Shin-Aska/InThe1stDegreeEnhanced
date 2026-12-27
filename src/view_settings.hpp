// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "video_filter.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cue {

std::optional<VideoMode> parse_video_mode(std::string_view name);
const char* video_mode_name(VideoMode mode);

enum class DisplayMode { windowed, borderless, fullscreen };
enum class Layout { classic, widescreen, adaptive };

// Keep user choices separate from session overrides and graphics fallbacks.
struct ViewSettings {
    VideoMode video = VideoMode::ai;
    DisplayMode display = DisplayMode::windowed;
    std::string monitor; // Empty follows the game window. SDL display IDs are session-local.
    std::string gpu; // Empty asks on multi-GPU systems. "auto" delegates to the OS.
    Layout layout = Layout::classic;

    static ViewSettings load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;
};

} // namespace cue
