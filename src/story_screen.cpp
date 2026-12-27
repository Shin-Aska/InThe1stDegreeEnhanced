// SPDX-License-Identifier: GPL-3.0-only
#include "story_screen.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace story {
namespace {
constexpr SDL_Color gold{255, 219, 126, 255}, orange{255, 142, 35, 255}, white{255, 255, 255, 255};
constexpr SDL_Color black{0, 0, 0, 255};

void check(bool ok)
{
    if (!ok) throw std::runtime_error(SDL_GetError());
}

cue::Artwork upload(SDL_Renderer* renderer, const mohawk::Bitmap& b, const mohawk::IndexedPalette& palette,
                    cue::ArtKind kind = cue::ArtKind::control)
{
    cue::VideoFrame frame{b.width,b.height,0,{}};
    auto& rgba = frame.rgba;
    rgba.resize(b.pixels.size()*4);
    for (std::size_t i = 0; i < b.pixels.size(); ++i) {
        const auto& rgb = palette[b.pixels[i]];
        if (rgb) {
            std::copy_n(rgb->data(), 3, rgba.data()+4*i);
            rgba[4*i+3] = 255;
        }
    }
    Texture t(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, b.width, b.height),
              SDL_DestroyTexture);
    check(t && SDL_UpdateTexture(t.get(), nullptr, rgba.data(), b.width * 4));
    check(SDL_SetTextureBlendMode(t.get(), SDL_BLENDMODE_BLEND));
    check(SDL_SetTextureScaleMode(t.get(), SDL_SCALEMODE_NEAREST));
    return {std::move(t), std::move(frame), kind};
}

std::string theme_label(std::string_view text)
{
    // 32:0179 adds an extra blank after every non-space character.
    std::string result;
    for (unsigned char c : text) {
        result += static_cast<char>(std::toupper(c));
        if (c != ' ') result += ' ';
    }
    return result;
}
} // namespace

Screen::Screen(SDL_Renderer* r, cue::ArtRenderer& art_renderer, disc::Image& disc, std::shared_ptr<const Data> data)
    : game(std::move(data)), renderer(r), normal(disc, "QUESTI14.FON"), large(disc, "THEMES18.FON"),
      artwork(&art_renderer)
{
    mohawk::IndexedPalette ink{};
    ink[1] = std::array<Uint8, 3>{255, 255, 255};
    images.emplace(0, upload(r, normal.atlas, ink, cue::ArtKind::glyph));
    images.emplace(1, upload(r, large.atlas, ink, cue::ArtKind::glyph));
    mohawk::Archive shared(disc.open_file("RSRC1/SHARED.MHK"));
    mohawk::IndexedPalette palette{};
    mohawk::apply_palette(palette, shared.read("tPAL", 100));
    const auto ink_color = [&](int index) {
        const auto& rgb = palette.at(index).value();
        return SDL_Color{rgb[0], rgb[1], rgb[2], 255};
    };
    label_color = ink_color(238);
    selected_color = ink_color(239);
    disabled_color = ink_color(243);
    for (Id id : {100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114,
                  116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,
                  127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140,
                  141, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 152}) {
        images.emplace(id, upload(r, mohawk::decode_bitmap(shared.read("tBMP", id)), palette));
    }
    for (Id id : {11100, 11200, 11201, 11202, 11203, 11204, 11205}) {
        mohawk::IndexedPalette art{};
        mohawk::apply_palette(art, shared.read("tPAL", std::min<Id>(id, 11200)));
        images.emplace(id, upload(r, mohawk::decode_bitmap(shared.read("tBMP", id)), art));
    }
}

void Screen::rect(SDL_FRect box, SDL_Color c)
{
    check(SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a));
    check(SDL_RenderFillRect(renderer, &box));
}

SDL_Point Screen::dimensions(Id bitmap) const
{
    auto* t = images.at(bitmap).get();
    return {t->w, t->h};
}

void Screen::draw(Id bitmap, SDL_FRect destination)
{
    check(artwork->draw(images.at(bitmap), nullptr, destination));
}

void Screen::draw(Id bitmap, float x, float y)
{
    const auto size = dimensions(bitmap);
    draw(bitmap, {x, y, float(size.x), float(size.y)});
}

void Screen::load_portraits(disc::Image& disc)
{
    // The question cutaways have close-ups of all three office witnesses.
    // Load these from Disc 1 only when the new witness chooser is opened.
    constexpr SDL_Rect faces[]{{64, 51, 143, 143}, {80, 41, 95, 95}, {23, 59, 164, 164}};
    if (images.contains(portraits[2])) return;
    mohawk::Archive art(disc.open_file("RSRC1/AL236_1.MHK"));
    for (int i = 0; i < 3; ++i) {
        mohawk::IndexedPalette palette{};
        mohawk::apply_palette(palette, art.read("tPAL", game.data->profile.interviews[i].palette));
        const auto image = mohawk::decode_bitmap(art.read("tBMP", portraits[i]));
        const auto r = faces[i];
        if (image.width < r.x+r.w || image.height < r.y+r.h) continue;
        mohawk::Bitmap face{r.w, r.h, {}};
        for (int y = r.y; y < r.y+r.h; ++y) {
            const auto first = image.pixels.begin() + y*image.width + r.x;
            face.pixels.insert(face.pixels.end(), first, first+r.w);
        }
        images.emplace(portraits[i], upload(renderer, face, palette, cue::ArtKind::evidence));
    }
}

void Screen::print(float x, float y, std::string_view value, SDL_Color c, bool big, float size)
{
    const Font& font = big ? large : normal;
    const auto& atlas = images.at(big ? 1 : 0);
    auto* sheet = artwork->texture(atlas);
    const float scale = sheet == atlas.get() ? 1.f : 2.f;
    check(SDL_SetTextureColorMod(sheet, c.r, c.g, c.b));
    for (unsigned char ch : value) {
        const int n = ch < 32 || ch > 126 ? '?' : ch;
        const float w = float(font.width[n]);
        if (w == 0) continue;
        const float h = float(font.atlas.height);
        const SDL_FRect src{scale*font.x[n], 0, scale*w, scale*h};
        const SDL_FRect dest{x, y, size*w, size*h};
        check(SDL_RenderTexture(renderer, sheet, &src, &dest));
        x += dest.w;
    }
}

void Screen::menu_heading(float x, std::string_view label, SDL_Color ink, float top)
{
    // Scale just the initial, as on the lower shelf labels. The other
    // letters stay on the original THEMES18 pixel grid.
    const auto first = static_cast<unsigned char>(label.front());
    const auto& heading = images.at(1);
    auto* atlas = artwork->texture(heading);
    const float scale = atlas == heading.get() ? 1.f : 2.f;
    const SDL_FRect src{scale*large.x[first], 0, scale*large.width[first], scale*large.atlas.height};
    const SDL_FRect initial{x, top + 8, 18, 25};
    check(SDL_SetTextureColorMod(atlas, ink.r, ink.g, ink.b));
    check(SDL_RenderTexture(renderer, atlas, &src, &initial));
    print(x+21, top + 12, theme_label(label.substr(1)), ink, true);
}

void Screen::menu_shortcut(float right, float y, std::string_view label, SDL_Color ink)
{
    // QUESTI14 omits '+'. Borrow it from THEMES18 on the same baseline.
    const auto plus = label.find('+');
    if (plus == std::string_view::npos) {
        print(right-normal.measure(label), y, label, ink);
        return;
    }
    const auto modifier = label.substr(0, plus);
    const auto key = label.substr(plus+1);
    const float x = right - normal.measure(key);
    const float join = x - large.measure("+");
    print(join-normal.measure(modifier), y, modifier, ink);
    print(join, y-2, "+", ink, true);
    print(x, y, key, ink);
}

int Screen::hit(float x, float y) const
{
    const SDL_FPoint point{x, y};
    for (int i = 0; i < int(buttons.size()); ++i) if (SDL_PointInRectFloat(&point, &buttons[i].area)) return i;
    return -1;
}

void Screen::reset_focus()
{
    focus = -1;
    mouse = {-1, -1};
    buttons.clear();
}

void Screen::move(int direction)
{
    if (buttons.empty()) return;
    mouse = {-1, -1};
    const auto count = static_cast<int>(buttons.size());
    focus = focus < 0 ? (direction > 0 ? 0 : count - 1) : (focus + count + direction) % count;
}

bool Screen::add(SDL_FRect area, Action action, Id value)
{
    buttons.push_back({area, action, value});
    return focus == int(buttons.size()) - 1 || SDL_PointInRectFloat(&mouse, &area);
}

void Screen::item(float x, float y, float w, std::string_view label, Action action)
{
    const bool hot = add({x-4, y-4, w, 25}, action);
    if (hot) draw(102, x-16, y-4);
    print(x, y, label, hot ? white : gold);
}

void Screen::bar_action(std::string_view label, Action action)
{
    const float x = 621.f - normal.measure(label);
    const bool hot = add({x-21, 3, 640-x+21, 34}, action);
    draw(102, x-16, 9);
    print(x, 13, label, hot ? white : gold);
}

void Screen::icon(float x, Id image, Action action, bool active)
{
    auto* t = images.at(image).get();
    const bool hot = add({x, 368, float(t->w), float(t->h)}, action);
    const Id hover = image <= 108 ? image+37 : image == 138 ? 146 : image;
    const Id selected = image <= 108 ? image+6 : image;
    draw(hot ? hover : active ? selected : image, x, 368);
}

void Screen::menu_icon(Id id, Action action, bool active)
{
    const auto& menu = game.data->menus.at(id);
    const auto* t = images.at(menu.normal).get();
    const SDL_FRect area{float(menu.x), 40.f + menu.y, float(t->w), float(t->h)};
    draw(add(area, action) ? menu.hover : active ? menu.selected : menu.normal, area.x, area.y);
}

void Screen::disc_item(const ListLayout& layout, int index, std::string_view label, Action action, Id value,
                       bool active, bool enabled, bool menu)
{
    const bool theme = action == Action::topic || action == Action::confirm || action == Action::cancel;
    const auto& font = theme ? large : normal;
    const int rows = 1 + (460 - layout.y) / layout.row_height;
    const float x = float(layout.x + index / rows * layout.column_width);
    const float y = 40.f + layout.y + index % rows * layout.row_height;
    // 7:03fa measures the actual label plus one pixel. 15:1199 expands
    // menu rows vertically, keeping the marker at its original position.
    const int pad = menu ? std::max(0, (layout.row_height - font.atlas.height) / 2) : 0;
    const SDL_FRect area{x, y-pad, float(font.measure(label)+1), float(font.atlas.height+2*pad)};
    const bool hot = enabled && add(area, action, value);
    if (active || hot) draw(layout.marker, x + layout.marker_x, y + layout.marker_y);
    print(x, y-pad, label, !enabled ? disabled_color : (active || hot) ? selected_color : label_color, theme);
}

void Screen::prompt(std::string_view title, std::string_view accept)
{
    rect({0, 360, 640, 160}, black);
    print(36, 382, title, orange, true);
    item(48, 440, 224, accept, Action::confirm);
    item(333, 440, 237, "Go back", Action::cancel);
}

void Screen::confirmation(int index)
{
    const auto& p = game.data->profile;
    const auto& c = p.confirmations.at(index);
    print(float(c.x), 40.f + c.y - normal.atlas.height, c.question, label_color);
    disc_item({c.yes_x, c.button_y, 0, 1, 102, -16, -4}, 0, p.yes, Action::confirm, 0);
    disc_item({c.no_x, c.button_y, 0, 1, 102, -16, -4}, 0, p.no, Action::cancel, 0);
}

void Screen::spoken(const ListLayout& layout, int index, std::string_view label, Id command)
{
    const float x = float(layout.x), y = 40.f + layout.y + index*layout.row_height;
    const auto* speaker = images.at(127).get();
    const SDL_FRect area{x-29, y-3, float(speaker->w), float(speaker->h)};
    const bool preview = add(area, Action::preview, command);
    draw(preview || previewing == command ? 128 : 127, area.x, area.y);
    const bool hot = add({x, y, float(normal.measure(label)+1), float(normal.atlas.height)}, Action::choose, command);
    print(x, y, label, hot || preview ? selected_color : label_color);
}

void Screen::topics()
{
    if (game.active < 0) return;
    const auto& data = *game.data;
    const auto& witness = data.witnesses.at(game.active);
    int i = 0;
    for (auto t : witness.topics) {
        const auto choices = game.choices(t);
        if (choices.empty() && game.phase == Phase::defense && !game.current.contains(t)) continue;
        const int row = witness.side == 1 ? data.topic_rows.at(t)[game.in_court() ? 1 : 0] : i++;
        disc_item(data.profile.themes, row, theme_label(data.topics.at(t)), Action::topic, t, topic == t, !choices.empty());
        if (topic != t) continue;
        int j = 0;
        for (auto q : choices) {
            spoken(data.profile.questions, j++, data.questions.at(q).label, q);
        }
    }
}

void Screen::office(const Display& view)
{
    using Shelf = checkpoint::OfficeShelf;
    if (view.document) {
        const auto& doc = game.data->profile.document;
        const SDL_FRect exit{float(doc.exit_x), 40.f + doc.exit_y, 15, 45};
        draw(add(exit, Action::documents) ? 119 : 118, exit.x, exit.y);
        return;
    }
    const auto shelf = view.shelf;
    const auto& menus = game.data->menus;
    menu_icon(100, Action::witnesses, shelf == Shelf::witnesses);
    menu_icon(110, Action::tapes, shelf == Shelf::tapes);
    menu_icon(120, Action::documents, shelf == Shelf::documents);
    icon(460, 106, Action::trial);
    if (shelf == Shelf::documents) {
        for (Id i = 0; i < view.office.documents.size(); ++i) {
            disc_item(menus.at(120).entries, i, view.office.documents[i].title, Action::document, i, false, true, true);
        }
    } else if (shelf == Shelf::tapes && view.collection >= 0) {
        const auto& clips = view.office.tapes.at(view.collection).clips;
        // 30:03b1 creates one control per CLIP, including the three-part ASET 5520.
        for (Id i = 0, row = 0; i < clips.size(); ++row) {
            const auto first = i;
            bool playing = false;
            do {
                playing |= clips[i].path == view.current_movie;
                ++i;
            } while (i < clips.size() && clips[i].tape_asset == clips[first].tape_asset);
            disc_item(game.data->profile.clips, row, clips[first].title, Action::tape, first, playing);
        }
        const auto& p = game.data->profile;
        const auto* play = images.at(100).get();
        const SDL_FRect area{float(p.play_all_x), 40.f + p.play_all_y, float(play->w), float(play->h)};
        draw(add(area, Action::play_all) ? 101 : 100, area.x, area.y);
    } else if (shelf == Shelf::tapes || list || game.active < 0) {
        const auto& groups = shelf == Shelf::tapes ? view.office.tapes : view.office.witnesses;
        for (Id i = 0; i < groups.size(); ++i) {
            const auto& group = groups[i];
            const bool tapes = shelf == Shelf::tapes;
            const Id w = tapes ? 0 : group.id - 601;
            disc_item(menus.at(tapes ? 110 : 100).entries, i, group.title, tapes ? Action::collection : Action::choose,
                      tapes ? i : visit+w, false, tapes || game.has_questions(w), true);
        }
        if (shelf == Shelf::witnesses) item(401, 481, 227, "Play introduction", Action::intro);
    } else {
        topics();
        if (!game.has_questions(game.active)) item(270, 441, 300, "Return to witnesses", Action::witnesses);
    }
}

void Screen::court()
{
    const auto& p = game.data->profile;
    if (game.phase == Phase::prediction) {
        draw(117, 20, 377);
        for (Id i = 0; i < 4; ++i) spoken(p.predictions_list, i, p.predictions[i], predict+i);
    } else if (game.phase == Phase::opening) {
        draw(116, 15, 377);
        constexpr int columns[]{312, 448, 538};
        for (int row = 0; row < 2; ++row) {
            const Id first = row ? opening_jealousy : opening_theft;
            for (Id i = 0; i < 3; ++i)
                disc_item({columns[i], 402, 0, 33, 102, -16, -4}, row, p.opening[i],
                          Action::choose, first+i, game.promises[row] == i);
        }
        if (game.opening_ready()) {
            draw(add({551, 368, 71, 34}, Action::choose, submit_opening) ? 148 : 147, 551, 368);
        }
    } else if (game.phase == Phase::call) {
        const auto& menu = game.data->menus.at(200);
        draw(menu.selected, float(menu.x), 40.f + menu.y);
        if (game.regular_called()) icon(354, 107, Action::rest);
        int i = 0;
        for (const auto& [w, name] : game.data->call_list) {
            if (w == 3 && !game.looper_unlocked()) continue;
            disc_item(menu.entries, i++, name, Action::choose, call+w, false, game.available.contains(w), true);
        }
    } else if (game.phase == Phase::result) {
        static constexpr std::string_view grades[]{"Not guilty", "Manslaughter", "Second degree", "First degree"};
        if (game.directed_acquittal) {
            print(26, 375, "Directed acquittal", orange, true);
            print(26, 402, "The judge has dismissed the case.", white);
        } else {
            print(26, 375, "Grand theft", orange, true);
            print(26, 402, game.theft_verdict == 5401 ? "Guilty" : "Not guilty", white);
            print(286, 375, "Murder", orange, true);
            print(286, 402, grades[game.murder_verdict-5425], white);
        }
        print(490, 403, std::to_string(game.score)+" / 100", gold);
        item(26, 467, 200, game.directed_acquittal ? "Replay ruling" : "Replay verdict", Action::replay);
        item(262, 467, 130, "Credits", Action::credits);
        item(445, 467, 180, "New case", Action::new_case);
    } else {
        draw(129, 15, 377);
        draw(static_cast<Id>(129 + game.witness_number()), 118, 381);
        if (game.no_questions()) icon(427, 138, Action::dismiss);
        else icon(354, 108, Action::dismiss);
        topics();
    }
}

void Screen::render(const Display& view)
{
    buttons.clear();
    if (view.title) {
        const auto button = [&](int i, Id image, Id hover, Action action) {
            const float x = game.data->profile.title_buttons[i];
            const auto* t = images.at(image).get();
            draw(add({x, 484, float(t->w), float(t->h)}, action) ? hover : image, x, 484);
        };
        button(0, 151, 136, Action::intro);
        button(1, 152, 137, Action::resume);
        button(2, 149, 150, Action::quit);
        if (game.phase == Phase::result) bar_action("Case results", Action::results);
        else bar_action("Skip to office", Action::office);
    } else if (confirm == Action::new_case) {
        prompt("Leave this case and start over?", "New case");
    } else if (confirm == Action::trial) {
        confirmation(0);
    } else if (confirm == Action::rest) {
        confirmation(1);
    } else if (confirm == Action::dismiss) {
        confirmation(2);
    } else {
        if (view.playing) bar_action("Skip", Action::skip);
        if (!view.playing || previewing) {
            if (game.phase == Phase::office) office(view);
            else court();
        }
    }
    if (focus >= int(buttons.size())) focus = -1;
}

} // namespace story
