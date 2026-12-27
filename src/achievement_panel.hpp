// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "achievements.hpp"
#include "story_screen.hpp"

namespace cue {

// Returns the area that opens the case file when clicked.
SDL_FRect draw_achievement_notice(SDL_Renderer* renderer, story::Screen& screen,
                                  const story::Achievements& awards, float right);

class AchievementPanel {
public:
    AchievementPanel(SDL_Renderer* renderer, story::Screen* screen, const AchievementLog& log,
                     disc::Image* first, disc::Image* second, int canvas_width);
    void draw() const;
    void select(story::Achievement award);
    void resize(int width) { panel_.x = (width-panel_.w)/2; }
    // Consumes input while the panel is open. False closes it.
    bool handle(SDL_Event& event);

private:
    static constexpr int count = int(achievement_list.size());
    static constexpr int rows = 6;
    static_assert(count == 2*rows);
    static constexpr int previous = rows, next = rows+1, close = rows+2;
    SDL_Renderer* renderer_;
    story::Screen* screen_;
    const AchievementLog& log_;
    SDL_FRect panel_;
    std::array<std::vector<ArtTexture>, count> pictures_;
    int page_ = 0, focus_ = -1, detail_ = -1;

    bool earned(int index) const;
    bool secret(int index) const;
    SDL_FRect area(int control) const;
    int hit(SDL_FPoint mouse) const;
    bool activate(int control);
    void move(int direction);
    void label(float x, float y, std::string_view text, SDL_Color ink, bool large = false) const;
    int measure(std::string_view text, bool large = false) const;
    void picture(int index, SDL_FRect dest) const;
};

} // namespace cue
