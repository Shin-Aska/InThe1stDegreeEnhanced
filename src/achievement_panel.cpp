// SPDX-License-Identifier: GPL-3.0-only
#include "achievement_panel.hpp"
#include "menu_theme.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace cue {
namespace {
using namespace menu;
constexpr float width = 592, height = 436, row_height = 58;
constexpr SDL_Color outline{157,82,23,255}, muted{190,176,154,255}, shade{11,19,24,255};

void box(SDL_Renderer* renderer, SDL_FRect r, SDL_Color ink, bool border = false)
{
    SDL_SetRenderDrawColor(renderer, ink.r, ink.g, ink.b, ink.a);
    if (border) SDL_RenderRect(renderer, &r);
    else SDL_RenderFillRect(renderer, &r);
}

void checkbox(SDL_Renderer* renderer, float x, float y, bool checked)
{
    box(renderer,{x,y,16,16},checked ? bar_blue : outline,!checked);
    if (!checked) return;
    for (int j = 0; j < 4; ++j) box(renderer,{x+2+j,y+7+j,2,3},bar_gold);
    for (int j = 0; j < 8; ++j) box(renderer,{x+6+j,y+9-j,2,3},bar_gold);
}

bool needs_trial_disc(story::Achievement id)
{
    using enum story::Achievement;
    return id == verdict || id == surprise_witness || id == dismissed;
}

ArtTexture upload(SDL_Renderer* renderer, int w, int h, std::vector<Uint8> rgba, bool locked)
{
    if (locked) {
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            const auto grey = Uint8((3*rgba[i] + 6*rgba[i+1] + rgba[i+2])/15);
            rgba[i] = rgba[i+1] = rgba[i+2] = grey;
        }
    }
    ArtTexture texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h),
                       SDL_DestroyTexture);
    if (!texture || !SDL_UpdateTexture(texture.get(), nullptr, rgba.data(), w*4))
        throw std::runtime_error(SDL_GetError());
    SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_LINEAR);
    return texture;
}

// Combine the original poster and backdrop before cropping so the full
// face fits even when the poster is narrower than the portrait.
ArtTexture portrait(SDL_Renderer* renderer, mohawk::Archive& art, const story::Portrait& pose,
                    SDL_Rect crop, bool locked)
{
    mohawk::IndexedPalette palette{};
    mohawk::apply_palette(palette, art.read("tPAL", pose.palette));
    auto bitmap = mohawk::decode_bitmap(art.read("tBMP", pose.background));
    if (pose.foreground) {
        const auto poster = mohawk::decode_bitmap(art.read("tBMP", pose.foreground));
        if (pose.x < 0 || pose.y < 0 || pose.x + poster.width > bitmap.width || pose.y + poster.height > bitmap.height)
            throw std::runtime_error("Invalid achievement portrait layout");
        for (int y = 0; y < poster.height; ++y)
            std::copy_n(poster.pixels.data() + y*poster.width, poster.width,
                        bitmap.pixels.data() + (pose.y+y)*bitmap.width + pose.x);
    }
    if (crop.x < 0 || crop.y < 0 || crop.x+crop.w > bitmap.width || crop.y+crop.h > bitmap.height)
        throw std::runtime_error("Invalid portrait bounds");
    std::vector<Uint8> rgba;
    rgba.reserve(crop.w*crop.h*4);
    for (int y = crop.y; y < crop.y+crop.h; ++y) {
        for (int x = crop.x; x < crop.x+crop.w; ++x) {
            const auto& color = palette[bitmap.pixels[y*bitmap.width+x]];
            if (!color) throw std::runtime_error("Missing portrait color");
            rgba.insert(rgba.end(), {(*color)[0], (*color)[1], (*color)[2], 255});
        }
    }
    return upload(renderer,crop.w,crop.h,std::move(rgba),locked);
}
} // namespace

SDL_FRect draw_achievement_notice(SDL_Renderer* renderer, story::Screen& screen,
                                  const story::Achievements& awards, float right)
{
    const auto heading = awards.size() == 1 ? "New achievement" :
                         std::to_string(awards.size()) + " new achievements";
    const float w = std::max(202, screen.text_width(heading)+66);
    const SDL_FRect area{right-w,48,w,34+22.f*awards.size()};
    box(renderer,area,bar_black);
    box(renderer,area,outline,true);
    box(renderer,{area.x,area.y,w,2},bar_amber);
    screen.print(area.x+10,area.y+7,heading,bar_gold);
    box(renderer,{right-49,area.y+5,43,20},bar_hover);
    screen.print(right-27-screen.text_width("View")/2,area.y+7,"View",bar_white);
    float y = area.y+29;
    for (const auto& entry : achievement_list) {
        if (!awards.contains(entry.id)) continue;
        checkbox(renderer,area.x+10,y,true);
        screen.print(area.x+34,y,entry.title,bar_white);
        y += 22;
    }
    return area;
}

AchievementPanel::AchievementPanel(SDL_Renderer* renderer, story::Screen* screen, const AchievementLog& log,
                                   disc::Image* first, disc::Image* second, int canvas_width)
    : renderer_(renderer), screen_(screen), log_(log), panel_{(canvas_width-width)/2, 58, width, height}
{
    using enum story::Achievement;
    // Keep only the small crops for this visit. A missing disc never prevents
    // the player from reading the list or requires a disc selection dialog.
    std::optional<mohawk::Archive> office, court;
    for (int i = 0; i < count; ++i) {
        if (secret(i)) continue;
        try {
            const auto id = achievement_list[i].id;
            auto& pictures = pictures_[i];
            if (id == first_degree) {
                const auto* icon = window_icon_pixels();
                pictures.push_back(upload(renderer_,64,64,{icon,icon+64*64*4},!earned(i)));
                continue;
            }
            if (!screen_) continue;
            const auto& profile = screen_->game.data->profile;
            const bool trial = needs_trial_disc(id);
            if (trial && !court && second) court.emplace(second->open_file("RSRC2/AL236_2.MHK"));
            if (!trial && !office && first) office.emplace(first->open_file("RSRC1/AL236_1.MHK"));
            auto& archive = trial ? court : office;
            if (!archive) continue;
            const auto add = [&](const story::Portrait& pose, SDL_Rect crop) {
                pictures.push_back(portrait(renderer_,*archive,pose,crop,!earned(i)));
            };
            const auto still = [&](story::Id bitmap, story::Id palette, SDL_Rect crop) {
                add({0,0,0,bitmap,palette,0},crop);
            };
            switch (id) {
            case three_sides:
                // Use the close-ups shown during question prompts. The idle
                // portraits show the whole room, with very small faces.
                still(2027, profile.interviews[0].palette, {64, 0, 143, 264});  // Ruby
                still(3015, profile.interviews[2].palette, {23, 0, 164, 304});  // Simon
                still(2502, profile.interviews[1].palette, {80, 8, 95, 176});   // Yvonne
                break;
            case surprise_witness:
                still(profile.testimony[3].foreground,profile.testimony[3].palette,{7,0,247,152});
                break;
            case promises_kept:
                still(profile.statement.foreground,profile.statement.palette,{0,0,168,104});
                break;
            case verdict: {
                auto room = profile.courtroom;
                room.y -= 4; // The idle backdrop starts at y=4 on the playfield.
                add(room,{60,0,520,320});
                break;
            }
            case called_it: add(profile.prediction, {0, 80, 247, 152}); break;
            // City Hall and the illuminated courthouse from the closing scenes.
            case score_75: still(1006,1006,{52,16,520,320}); break;
            case score_100: still(1009,1009,{60,4,520,320}); break;
            // The directed ruling and the reactions to the jury's decisions.
            case dismissed: still(7012,7000,{10,0,299,184}); break;
            case acquitted: add({0,24,7203,7224,7200,0},{0,20,325,200}); break;
            case manslaughter: add({408,0,7206,7226,7200,0},{250,0,390,240}); break;
            case second_degree: add({432,0,7208,7221,7200,0},{250,0,390,240}); break;
            case first_degree: break;
            }
        } catch (const std::exception& e) {
            pictures_[i].clear();
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Achievement portrait unavailable: %s", e.what());
        }
    }
}

bool AchievementPanel::earned(int i) const
{
    return log_.earned().contains(achievement_list[i].id);
}

bool AchievementPanel::secret(int i) const
{
    return achievement_list[i].id == story::Achievement::surprise_witness && !earned(i);
}

void AchievementPanel::select(story::Achievement award)
{
    for (int i = 0; i < count; ++i) {
        if (achievement_list[i].id != award) continue;
        page_ = i / rows;
        focus_ = i % rows;
        return;
    }
}

SDL_FRect AchievementPanel::area(int control) const
{
    if (control == close) return {panel_.x+438, panel_.y+394, 137, 40};
    if (control == previous || control == next) {
        if (detail_ < 0) return {panel_.x+(control == previous ? 18 : 198), panel_.y+396, 172, 36};
        return {panel_.x+(control == previous ? 18 : 110), panel_.y+394, 36, 40};
    }
    return {panel_.x+18, panel_.y+44+control*row_height, 556, row_height};
}

int AchievementPanel::hit(SDL_FPoint mouse) const
{
    for (int i = detail_ < 0 ? 0 : previous; i <= close; ++i) {
        const auto r = area(i);
        if (SDL_PointInRectFloat(&mouse,&r)) return i;
    }
    return -1;
}

void AchievementPanel::move(int direction)
{
    if (detail_ >= 0) detail_ = (detail_ + count + direction) % count;
    else if (focus_ < 0 || focus_ >= rows) focus_ = direction < 0 ? rows-1 : 0;
    else {
        const int index = (page_*rows + focus_ + count + direction) % count;
        page_ = index / rows;
        focus_ = index % rows;
    }
}

bool AchievementPanel::activate(int control)
{
    if (control == close) {
        if (detail_ < 0) return false;
        page_ = detail_ / rows;
        focus_ = std::exchange(detail_, -1) % rows;
    } else if (control == previous || control == next) {
        if (detail_ >= 0) move(control == previous ? -1 : 1);
        else {
            page_ = control - previous;
            focus_ = 0;
        }
    } else if (control >= 0) {
        detail_ = page_*rows + control;
        focus_ = -1;
    }
    return true;
}

bool AchievementPanel::handle(SDL_Event& event)
{
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN: {
        const auto k = event.key.key;
        if (k == SDLK_UP || k == SDLK_DOWN) move(k == SDLK_UP ? -1 : 1);
        else if (k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_PAGEUP || k == SDLK_PAGEDOWN) {
            if (detail_ >= 0) move(k == SDLK_LEFT || k == SDLK_PAGEUP ? -1 : 1);
            else if (!event.key.repeat) {
                page_ = 1-page_;
                if (focus_ < 0 || focus_ >= rows) focus_ = 0;
            }
        } else if (event.key.repeat) break;
        else if (k == SDLK_ESCAPE) return activate(close);
        else if (k == SDLK_TAB) {
            const int direction = event.key.mod & SDL_KMOD_SHIFT ? -1 : 1;
            const int first = detail_ < 0 ? 0 : previous;
            const int controls = close+1-first;
            if (focus_ < 0) focus_ = direction < 0 ? close : first;
            else focus_ = first + (focus_-first+controls+direction)%controls;
        } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
            if (focus_ >= 0) return activate(focus_);
            return activate(detail_ < 0 ? 0 : close);
        }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (SDL_ConvertEventToRenderCoordinates(renderer_, &event))
            focus_ = hit({event.motion.x,event.motion.y});
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT && SDL_ConvertEventToRenderCoordinates(renderer_, &event))
            return activate(hit({event.button.x,event.button.y}));
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.y) move((event.wheel.y > 0) != (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) ? -1 : 1);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: case SDL_EVENT_WINDOW_MOUSE_LEAVE: focus_ = -1; break;
    }
    return true;
}

void AchievementPanel::label(float x, float y, std::string_view text, SDL_Color ink, bool large) const
{
    if (screen_) screen_->print(x,y,text,ink,large);
    else {
        SDL_SetRenderDrawColor(renderer_,ink.r,ink.g,ink.b,255);
        SDL_RenderDebugText(renderer_,x,y+4,std::string(text).c_str());
    }
}

int AchievementPanel::measure(std::string_view text, bool large) const
{
    return screen_ ? screen_->text_width(text,large) : int(text.size())*8;
}

void AchievementPanel::picture(int i, SDL_FRect dest) const
{
    box(renderer_,dest,shade);
    const auto& pictures = pictures_[i];
    if (pictures.empty()) {
        const auto id = achievement_list[i].id;
        const auto text = secret(i) ? "?" : needs_trial_disc(id) ? "Disc 2" : "Disc 1";
        label(dest.x+(dest.w-measure(text,true))/2,dest.y+dest.h/2-9,text,muted,true);
    } else {
        auto part = dest;
        part.w /= float(pictures.size());
        if (achievement_list[i].id == story::Achievement::first_degree) {
            part.x += (part.w-part.h)/2;
            part.w = part.h;
        }
        for (const auto& texture : pictures) {
            SDL_RenderTexture(renderer_,texture.get(),nullptr,&part);
            part.x += part.w;
        }
    }
    box(renderer_,dest,earned(i) ? outline : bar_rule,true);
}

void AchievementPanel::draw() const
{
    const auto [x,y,w,h] = panel_;
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode(renderer_,&blend);
    SDL_SetRenderDrawBlendMode(renderer_,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_,0,0,0,155);
    SDL_RenderFillRect(renderer_,nullptr);
    box(renderer_,{x+5,y+6,w,h},{0,0,0,155});
    SDL_SetRenderDrawBlendMode(renderer_,blend);
    box(renderer_,panel_,bar_black);
    box(renderer_,panel_,outline,true);
    box(renderer_,{x,y,w,2},bar_amber);
    const auto heading = [&](float left, float top, std::string_view text, bool active, bool hot) {
        const auto ink = hot ? bar_white : active ? bar_gold : bar_amber;
        box(renderer_,{left+5,top+6,14,28},active ? bar_red : bar_blue);
        if (screen_) screen_->menu_heading(left,text,ink,top);
        else label(left+8,top+12,text,ink);
    };
    heading(x+18,y+2,"Achievements",true,false);
    const auto total = log_.unsaved() ? "Progress could not be saved" :
                       std::to_string(log_.earned().size())+" of "+std::to_string(count)+" earned";
    label(x+574-measure(total),y+15,total,log_.unsaved() ? bar_amber : bar_gold);
    box(renderer_,{x+18,y+43,556,1},outline);
    const auto description = [&](int i) -> std::string_view {
        return secret(i) ? "Question a witness beyond the original list." : achievement_list[i].description;
    };
    if (detail_ < 0) {
        for (int row = 0; row < rows; ++row) {
            const int i = page_*rows + row;
            const auto r = area(row);
            if (row == focus_) box(renderer_,r,bar_hover);
            box(renderer_,{r.x,r.y+r.h-1,r.w,1},bar_rule);
            picture(i,{r.x+3,r.y+5,78,48});
            label(r.x+94,r.y+8,achievement_list[i].title,row == focus_ ? bar_white : earned(i) ? bar_gold : muted,true);
            label(r.x+94,r.y+31,description(i),bar_white);
            checkbox(renderer_,r.x+535,r.y+21,earned(i));
        }
        for (int page : {0,1}) {
            const auto r = area(previous+page);
            const bool hot = focus_ == previous+page, active = page == page_;
            int unlocked = 0;
            for (int row = 0; row < rows; ++row) unlocked += earned(page*rows+row);
            const auto progress = std::to_string(unlocked)+" / "+std::to_string(rows);
            if (active || hot) box(renderer_,r,bar_hover);
            if (active) box(renderer_,{r.x,r.y+r.h-2,r.w,2},bar_amber);
            label(r.x+10,r.y+7,page ? "Verdicts" : "Casework",hot ? bar_white : active ? bar_gold : bar_amber,true);
            label(r.x+r.w-10-measure(progress),r.y+10,progress,active ? bar_white : muted);
        }
    } else {
        const auto& entry = achievement_list[detail_];
        picture(detail_,{x+101,y+64,390,240});
        label(x+(w-measure(entry.title,true))/2,y+320,entry.title,bar_gold,true);
        const auto text = description(detail_);
        label(x+(w-measure(text))/2,y+351,text,bar_white);
        for (int control : {previous,next}) {
            const auto a = area(control);
            if (focus_ == control) box(renderer_,a,bar_hover);
            const float dx = control == previous ? 5 : -5;
            const SDL_FColor ink{1,bar_amber.g/255.f,bar_amber.b/255.f,1};
            const SDL_Vertex arrow[]{{{a.x+18+dx,a.y+11},ink,{}}, {{a.x+18+dx,a.y+29},ink,{}},
                                     {{a.x+18-dx,a.y+20},ink,{}}};
            SDL_RenderGeometry(renderer_,nullptr,arrow,3,nullptr,0);
        }
        const auto page = std::to_string(detail_+1)+" / "+std::to_string(count);
        label(x+82-measure(page)/2,y+405,page,bar_gold);
        label(x+265,y+405,earned(detail_) ? "Earned" : "Locked",bar_gold);
    }
    box(renderer_,{x+18,y+392,556,1},outline);
    const auto button = area(close);
    if (focus_ == close) box(renderer_,button,bar_hover);
    label(button.x+5,button.y+12,"Esc",bar_amber);
    heading(button.x+48,button.y,detail_ < 0 ? "Close" : "Back",false,focus_ == close);
}

} // namespace cue
