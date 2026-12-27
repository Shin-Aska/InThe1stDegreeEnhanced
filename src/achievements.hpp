// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "disc_case.hpp"

#include <filesystem>
#include <string_view>

namespace cue {

struct AchievementInfo {
    story::Achievement id;
    std::string_view key, title, description;
};

inline constexpr std::array achievement_list{
    // Casework
    AchievementInfo{story::Achievement::three_sides, "three_sides", "Three Sides",
                    "Finish a topic with each witness before trial."},
    AchievementInfo{story::Achievement::surprise_witness, "surprise_witness", "Surprise Witness",
                    "Call Looper to the stand and question her."},
    AchievementInfo{story::Achievement::promises_kept, "promises_kept", "Promises Kept",
                    "Emphasize both motives in your opening and prove both."},
    AchievementInfo{story::Achievement::called_it, "called_it", "Called It",
                    "Predict the verdict. 'No comment' doesn't count."},
    AchievementInfo{story::Achievement::score_75, "score_75", "A Strong Case",
                    "Finish a case with a score of 75 or higher."},
    AchievementInfo{story::Achievement::score_100, "score_100", "Perfect Score",
                    "Finish a case with a score of 100 out of 100."},
    // Verdicts
    AchievementInfo{story::Achievement::dismissed, "dismissed", "Case Dismissed",
                    "Have the judge dismiss the case before the jury votes."},
    AchievementInfo{story::Achievement::verdict, "verdict", "The Verdict Is In",
                    "Get a jury verdict, whatever the outcome."},
    AchievementInfo{story::Achievement::acquitted, "acquitted", "Reasonable Doubt",
                    "Hear the jury return not guilty on both charges."},
    AchievementInfo{story::Achievement::manslaughter, "manslaughter", "A Lesser Charge",
                    "Get a manslaughter verdict."},
    AchievementInfo{story::Achievement::second_degree, "second_degree", "In the 2nd Degree",
                    "Secure a second-degree murder conviction."},
    AchievementInfo{story::Achievement::first_degree, "first_degree", "In the 1st Degree",
                    "Secure a first-degree murder conviction."},
};

class AchievementLog {
public:
    explicit AchievementLog(const std::filesystem::path& file);
    // Return only new awards so a single verdict can announce them together.
    story::Achievements record(const story::Achievements& earned);
    const story::Achievements& earned() const { return earned_; }
    bool unsaved() const { return unsaved_; }

private:
    std::filesystem::path file_;
    story::Achievements earned_;
    bool unsaved_ = false;
};

} // namespace cue
