// SPDX-License-Identifier: GPL-3.0-only
#include "achievements.hpp"
#include "save_stage.hpp"

#include <SDL3/SDL_log.h>
#include <fstream>
#include <stdexcept>

namespace cue {
namespace fs = std::filesystem;

AchievementLog::AchievementLog(const fs::path& file) : file_(file)
{
    if (file_.empty()) return;
    std::ifstream input(file_, std::ios::binary);
    char buffer[128];
    while (input.getline(buffer, sizeof buffer)) {
        std::string_view line(buffer);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (!line.ends_with("=1")) continue;
        line.remove_suffix(2);
        for (const auto& entry : achievement_list)
            if (entry.key == line) earned_.insert(entry.id);
    }
}

story::Achievements AchievementLog::record(const story::Achievements& earned)
{
    story::Achievements added;
    for (const auto& entry : achievement_list) {
        if (earned.contains(entry.id) && earned_.insert(entry.id).second) added.insert(entry.id);
    }
    if (added.empty()) return {};
    unsaved_ = true;
    if (!file_.empty()) {
        try {
            const storage::SaveStage stage(file_);
            const auto temporary = stage.directory / "save";
            std::ofstream output(temporary, std::ios::binary);
            for (const auto& entry : achievement_list)
                if (earned_.contains(entry.id)) output << entry.key << "=1\n";
            output.close();
            if (!output) throw std::runtime_error("Could not write the achievement file");
            fs::rename(temporary, file_);
            unsaved_ = false;
        } catch (const std::exception& e) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not save achievements: %s", e.what());
        }
    }
    return added;
}

} // namespace cue
