// SPDX-License-Identifier: GPL-3.0-only
#include "display.hpp"

#include <SDL3/SDL_log.h>
#include <algorithm>
#include <map>
#include <memory>

namespace cue {

std::vector<Monitor> monitors()
{
    int count = 0;
    std::unique_ptr<SDL_DisplayID[], decltype(&SDL_free)> ids(SDL_GetDisplays(&count), SDL_free);
    std::vector<Monitor> result;
    std::map<std::string, int> occurrences;
    for (int i = 0; ids && i < count; ++i) {
        const auto id = ids[i];
        const auto* reported = SDL_GetDisplayName(id);
        std::string name = reported && *reported ? reported : "Monitor";
        std::replace_if(name.begin(), name.end(), [](unsigned char ch) { return ch < 32; }, ' ');
        if (name.find_first_not_of(' ') == std::string::npos) name = "Monitor";
        if (name.size() > 400) name.resize(400);
        // Names survive restarts and changes to display order. Only identical
        // names need an ordinal. Resolution changes must not change the key.
        auto key = name + "#" + std::to_string(++occurrences[name]);
        std::string label = std::to_string(i+1) + ". " + name;
        if (const auto* mode = SDL_GetDesktopDisplayMode(id))
            label += "  (" + std::to_string(mode->w) + " x " + std::to_string(mode->h) + ")";
        result.push_back({id, std::move(key), std::move(label)});
    }
    return result;
}

DisplayMode window_mode(SDL_Window* window)
{
    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) return DisplayMode::windowed;
    return SDL_GetWindowFullscreenMode(window) ? DisplayMode::fullscreen : DisplayMode::borderless;
}

DisplayMode apply_display(SDL_Window* window, DisplayMode mode, std::string_view monitor)
{
    auto target = SDL_GetDisplayForWindow(window);
    if (!target) target = SDL_GetPrimaryDisplay();
    if (!monitor.empty()) {
        for (const auto& screen : monitors())
            if (screen.key == monitor) target = screen.id;
    }
    const auto warn = [] {
        SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "Display change: %s", SDL_GetError());
    };
    const auto center = [&] {
        if (target && target != SDL_GetDisplayForWindow(window)) {
            const int pos = SDL_WINDOWPOS_CENTERED_DISPLAY(target);
            if (!SDL_SetWindowPosition(window, pos, pos) || !SDL_SyncWindow(window)) warn();
        }
    };
    // On Wayland, a new position alone can leave a borderless window on
    // the old output. Re-enter desktop fullscreen when changing outputs.
    const bool retarget = mode == DisplayMode::borderless && target != SDL_GetDisplayForWindow(window) &&
                          std::string_view(SDL_GetCurrentVideoDriver()) == "wayland";
    if (mode == DisplayMode::windowed || retarget) {
        if (window_mode(window) != DisplayMode::windowed) {
            if (!SDL_SetWindowFullscreen(window, false) || !SDL_SyncWindow(window)) warn();
            if (!SDL_SetWindowFullscreenMode(window, nullptr)) warn();
        }
        if (mode == DisplayMode::windowed) {
            if (!monitor.empty()) center();
            return window_mode(window);
        }
    }

    // Request exclusive fullscreen only at the desktop's native dimensions.
    // Compositors without a matching mode can still use fullscreen desktop.
    SDL_DisplayMode exclusive{};
    const SDL_DisplayMode* requested = nullptr;
    if (mode == DisplayMode::fullscreen) {
        const auto* desktop = SDL_GetDesktopDisplayMode(target);
        if (desktop && SDL_GetClosestFullscreenDisplayMode(target, desktop->w, desktop->h,
                desktop->refresh_rate, true, &exclusive) && exclusive.w == desktop->w && exclusive.h == desktop->h)
            requested = &exclusive;
    }
    if (window_mode(window) == DisplayMode::windowed) center();
    if (!SDL_SetWindowFullscreenMode(window, requested) || !SDL_SetWindowFullscreen(window, true)) {
        warn();
        if (requested && (!SDL_SetWindowFullscreenMode(window, nullptr) || !SDL_SetWindowFullscreen(window, true)))
            warn();
    }
    if (!SDL_SyncWindow(window)) warn();
    // Desktop fullscreen can be moved even on systems that place windowed
    // applications themselves. Exclusive modes already include a display ID.
    if (window_mode(window) == DisplayMode::borderless) center();
    return window_mode(window);
}

} // namespace cue
