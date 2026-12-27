// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "graphics_device.hpp"
#include "view_settings.hpp"

#include <SDL3/SDL_keycode.h>
#include <array>
#include <functional>
#include <optional>

struct SDL_Window;
namespace disc { class Image; }

namespace cue {

struct FilterChoice {
    VideoMode mode;
    const char* label;
    SDL_Keycode key;
};

inline constexpr std::array filter_choices{
    FilterChoice{VideoMode::original, "Original", SDLK_F5},
    FilterChoice{VideoMode::soft, "Soft", SDLK_F6},
    FilterChoice{VideoMode::ai, "Smart Upscale", SDLK_F7},
    FilterChoice{VideoMode::remastered, "Neural Restoration", SDLK_F8},
};

inline std::optional<int> filter_shortcut(SDL_Keycode key, SDL_Keymod mod)
{
    if (mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI)) return {};
    for (int i = 0; i < int(filter_choices.size()); ++i)
        if (key == filter_choices[i].key) return i;
    return {};
}

struct SettingsDraft {
    ViewSettings values;
    bool remember = true;
    bool video_selected = false;
    bool monitor_selected = false;
};

enum class DialogResult { apply, cancel, quit };

// The first-run picker precedes OpenGL. During play we draw on the existing
// renderer, with the paused scene underneath the settings panel.
DialogResult settings_window(SDL_Window* parent, std::span<const GraphicsDevice> devices,
                             SettingsDraft& draft, std::string_view active_gpu = {},
                             const VideoFilter* filter = nullptr, disc::Image* first = nullptr,
                             const std::function<void()>& paint_game = {});

DialogResult shortcuts_window(SDL_Window* parent, disc::Image* first, std::string_view tip,
                              const std::function<void()>& paint_game);

} // namespace cue
