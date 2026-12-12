// SPDX-License-Identifier: GPL-3.0-only
#include "view_settings.hpp"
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
    return std::nullopt;
}

ViewSettings ViewSettings::load(const fs::path& file)
{
    ViewSettings settings;
    if (file.empty()) return settings;
    std::ifstream input(file, std::ios::binary);
    if (!input) return settings;
    // Ignore unknown keys and leave malformed fields at their defaults.
    char line[128];
    while (input.getline(line, sizeof line)) {
        std::string_view entry(line);
        if (entry.ends_with('\r')) entry.remove_suffix(1);
        if (entry.starts_with("video=")) {
            if (auto mode = parse_video_mode(entry.substr(6))) settings.video = *mode;
        } else if (entry == "denoise=on" || entry == "denoise=off") {
            settings.denoise = entry == "denoise=on";
        } else if (entry == "fullscreen=on" || entry == "fullscreen=off") {
            settings.fullscreen = entry == "fullscreen=on";
        }
    }
    return settings;
}

void ViewSettings::save(const fs::path& file) const
{
    if (file.empty()) return;
    try {
        const storage::SaveStage stage(file);
        const auto temporary = stage.directory / "save";
        std::ofstream output(temporary, std::ios::binary);
        output << "video=" << (video == VideoMode::ai ? "ai" : video == VideoMode::soft ? "soft" : "original")
               << "\ndenoise=" << (denoise ? "on" : "off")
               << "\nfullscreen=" << (fullscreen ? "on" : "off") << '\n';
        output.close();
        if (!output) throw std::runtime_error("Could not write the settings file");
        fs::rename(temporary, file);
    } catch (const std::exception& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not save View settings: %s", error.what());
    }
}

} // namespace cue
