// SPDX-License-Identifier: GPL-3.0-only
#include "view_settings.hpp"
#include "graphics_device.hpp"
#include "save_stage.hpp"

#include <SDL3/SDL.h>

#include <fstream>
#include <stdexcept>
#include <string>

namespace cue {
namespace fs = std::filesystem;

std::optional<VideoMode> parse_video_mode(std::string_view name)
{
    if (name == "original") return VideoMode::original;
    if (name == "soft") return VideoMode::soft;
    if (name == "ai") return VideoMode::ai;
    if (name == "remastered") return VideoMode::remastered;
    return std::nullopt;
}

const char* video_mode_name(VideoMode mode)
{
    return mode == VideoMode::remastered ? "remastered" :
           mode == VideoMode::ai ? "ai" : mode == VideoMode::soft ? "soft" : "original";
}

ViewSettings ViewSettings::load(const fs::path& file)
{
    ViewSettings settings;
    if (file.empty()) return settings;
    std::ifstream input(file, std::ios::binary);
    if (!input) return settings;
    // Ignore unknown keys and leave malformed fields at their defaults.
    char line[512];
    while (input.getline(line, sizeof line)) {
        std::string_view entry(line);
        if (entry.ends_with('\r')) entry.remove_suffix(1);
        if (entry.starts_with("video=")) {
            if (auto mode = parse_video_mode(entry.substr(6))) settings.video = *mode;
        } else if (entry == "layout=widescreen") {
            settings.layout = Layout::widescreen;
        } else if (entry == "layout=adaptive") {
            settings.layout = Layout::adaptive;
        } else if (entry == "layout=classic") {
            settings.layout = Layout::classic;
        } else if (entry == "display=windowed" || entry == "fullscreen=off") {
            settings.display = DisplayMode::windowed;
        } else if (entry == "display=borderless" || entry == "fullscreen=on") {
            // The old checkbox used SDL's fullscreen desktop mode.
            settings.display = DisplayMode::borderless;
        } else if (entry == "display=fullscreen") {
            settings.display = DisplayMode::fullscreen;
        } else if (entry.starts_with("monitor=")) {
            settings.monitor = entry.substr(8);
        } else if (entry.starts_with("gpu=") && valid_gpu_id(entry.substr(4))) {
            settings.gpu = entry.substr(4);
        }
    }
    return settings;
}

bool ViewSettings::save(const fs::path& file) const
{
    if (file.empty()) return false;
    try {
        const storage::SaveStage stage(file);
        const auto temporary = stage.directory / "save";
        std::ofstream output(temporary, std::ios::binary);
        const char* mode = display == DisplayMode::fullscreen ? "fullscreen" :
                           display == DisplayMode::borderless ? "borderless" : "windowed";
        output << "video=" << video_mode_name(video) << "\ndisplay=" << mode << '\n';
        output << "layout=" << (layout == Layout::adaptive ? "adaptive" :
                                layout == Layout::widescreen ? "widescreen" : "classic") << '\n';
        if (!monitor.empty() && monitor.find_first_of("\r\n") == std::string::npos)
            output << "monitor=" << monitor << '\n';
        if (valid_gpu_id(gpu)) output << "gpu=" << gpu << '\n';
        output.close();
        if (!output) throw std::runtime_error("Could not write the settings file");
        fs::rename(temporary, file);
        return true;
    } catch (const std::exception& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not save settings: %s", error.what());
        return false;
    }
}

} // namespace cue
