// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "artwork.hpp"
#include "case_checkpoint.hpp"
#include "disc_case.hpp"
#include "disc_font.hpp"

#include <SDL3/SDL.h>

namespace story {

using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

enum class Action {
    choose, preview, topic, witnesses, tapes, documents, collection, tape, document, play_all,
    trial, dismiss, rest, confirm, cancel, skip, replay, new_case, intro, office, resume, credits, quit, results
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
    void draw(Id bitmap, float x, float y);
    void menu_heading(float x, std::string_view label, SDL_Color color);
    void menu_shortcut(float right, float y, std::string_view label, SDL_Color color);
    void print(float x, float y, std::string_view value, SDL_Color color, bool big = false);
    [[nodiscard]] int text_width(std::string_view value) const { return normal.measure(value); }
    [[nodiscard]] int hit(float x, float y) const;
    void reset_focus();
    void move(int direction);

private:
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
