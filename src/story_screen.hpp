// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "artwork.hpp"
#include "case_checkpoint.hpp"
#include "disc_case.hpp"
#include "disc_font.hpp"
#include "story_layout.hpp"

#include <SDL3/SDL.h>

namespace story {

using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

enum class Symbol { degree, gear, people, tape, document, court, speaker, listening };

enum class Action {
    choose, preview, topic, witnesses, tapes, documents, collection, tape, document, play_all,
    trial, dismiss, rest, confirm, cancel, skip, replay, new_case, intro, office, resume, credits, quit, results,
    play_pause, restart
};

struct Button {
    SDL_FRect area;
    Action action;
    Id value;
};

struct Display {
    const mohawk::OfficeCatalog& office;
    checkpoint::OfficeShelf shelf;
    int collection;
    bool document;
    bool playing;
    bool title;
    std::string_view current_movie;
    Id document_id = 0;
    bool paused = false;
    Id question = 0;
};

class Screen {
public:
    Screen(SDL_Renderer* renderer, cue::ArtRenderer& artwork, disc::Image& disc, std::shared_ptr<const Data> data);
    Game game;
    std::optional<Game> next;
    std::optional<Action> confirm;
    bool resume_tape = false;
    bool list = true;
    Id topic = 0;
    Id previewing = 0;
    Id next_office_track = 1103;
    std::set<Id> heard;
    std::vector<Button> buttons;
    int focus = -1;
    SDL_FPoint mouse{-1, -1};

    void render(const Display& view);
    void render_wide(const Display& view, const WideLayout& layout, disc::Image& first);
    void symbol(Symbol icon, SDL_FRect destination);
    SDL_Point dimensions(Id bitmap) const;
    void draw(Id bitmap, SDL_FRect destination);
    void draw(Id bitmap, float x, float y);
    void menu_heading(float x, std::string_view label, SDL_Color color, float top = 0);
    void menu_shortcut(float right, float y, std::string_view label, SDL_Color color);
    void print(float x, float y, std::string_view value, SDL_Color color, bool big = false, float size = 1);
    [[nodiscard]] int text_width(std::string_view value, bool big = false) const
    {
        return (big ? large : normal).measure(value);
    }
    [[nodiscard]] int hit(float x, float y) const;
    void reset_focus();
    void move(int direction);

private:
    friend class WideScreen;
    static constexpr std::array<Id,3> portraits{2027,2502,3015};
    Texture bridge{nullptr, SDL_DestroyTexture}, symbols{nullptr, SDL_DestroyTexture};
    void load_portraits(disc::Image& disc);
    SDL_Renderer* renderer;
    Font normal, large;
    cue::ArtRenderer* artwork;
    std::map<Id, cue::Artwork> images;
    SDL_Color label_color{}, selected_color{}, disabled_color{};
    void rect(SDL_FRect box, SDL_Color color);
    bool add(SDL_FRect box, Action action, Id value = 0);
    void item(float x, float y, float w, std::string_view label, Action action);
    void bar_action(std::string_view label, Action action);
    void icon(float x, Id image, Action action, bool active = false);
    void menu_icon(Id id, Action action, bool active);
    void disc_item(const ListLayout& layout, int index, std::string_view label, Action action, Id value,
                   bool active = false, bool enabled = true, bool menu = false);
    void prompt(std::string_view title, std::string_view accept);
    void confirmation(int index);
    void spoken(const ListLayout& layout, int index, std::string_view label, Id command);
    void topics();
    void office(const Display& view);
    void court();
};

} // namespace story
