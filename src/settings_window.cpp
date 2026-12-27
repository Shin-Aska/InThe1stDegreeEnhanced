// SPDX-License-Identifier: GPL-3.0-only
#include "settings_window.hpp"

#include "disc_font.hpp"
#include "display.hpp"
#include "menu_theme.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <memory>
#include <stdexcept>

namespace cue {
namespace {
using namespace menu;
constexpr int width = 592, row = 30, skyline = 96;
#include "settings_font.inc"

void check(bool ok)
{
    if (!ok) throw std::runtime_error(std::string("Player dialog: ") + SDL_GetError());
}

using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

Texture upload(SDL_Renderer* renderer, int w, int h, std::span<const Uint32> pixels)
{
    Texture t(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h),
              SDL_DestroyTexture);
    check(t && SDL_UpdateTexture(t.get(), nullptr, pixels.data(), w*4) &&
          SDL_SetTextureBlendMode(t.get(), SDL_BLENDMODE_BLEND) &&
          SDL_SetTextureScaleMode(t.get(), SDL_SCALEMODE_NEAREST));
    return t;
}

// Build the same lettering on the startup renderer or the game renderer.
struct Lettering {
    Texture ink{nullptr, SDL_DestroyTexture};
    std::array<int, 128> offset{}, advance{};
    int height = 0;

    Lettering(SDL_Renderer* r, const story::Font& font)
        : height(font.atlas.height)
    {
        std::copy_n(font.x.begin(), offset.size(), offset.begin());
        std::copy_n(font.width.begin(), advance.size(), advance.begin());
        std::vector<Uint32> pixels;
        pixels.reserve(font.atlas.pixels.size());
        for (auto v : font.atlas.pixels) pixels.push_back(v ? 0xffffffffu : 0);
        ink = upload(r, font.atlas.width, height, pixels);
    }

    Lettering(SDL_Renderer* r, int h, std::span<const unsigned> widths, std::span<const unsigned> columns)
        : height(h)
    {
        int w = 0;
        for (int c = 32; c <= 126; ++c) {
            offset[c] = w;
            advance[c] = int(widths[c-32]);
            w += advance[c];
        }
        std::vector<Uint32> pixels(w*h);
        for (int x = 0; x < w; ++x)
            for (int y = 0; y < h; ++y)
                if (columns[x] & (1u << y)) pixels[y*w+x] = 0xffffffffu;
        ink = upload(r, w, h, pixels);
    }
};

// The same office background the player uses, read from the user's disc.
// Only the view across the bay is visible in the short window header.
Texture office_view(SDL_Renderer* r, disc::Image& disc)
{
    mohawk::Archive assets(disc.open_file("RSRC1/ASSETLI1.MHK"));
    const auto office = mohawk::read_still_asset(assets.read("ASET", 251));
    mohawk::Archive art(disc.open_file("RSRC1/AL236_1.MHK"));
    mohawk::IndexedPalette palette{};
    mohawk::apply_palette(palette, art.read("tPAL", office.palette));
    const auto image = mohawk::decode_bitmap(art.read("tBMP", office.bitmap));
    constexpr int start = 16;
    if (image.width < width || image.height < start+skyline) return Texture(nullptr, SDL_DestroyTexture);
    std::vector<Uint32> pixels(width*skyline);
    for (int i = 0; i < int(pixels.size()); ++i) {
        const auto& rgb = palette[image.pixels[(start+i/width)*image.width + (image.width-width)/2 + i%width]];
        if (rgb) pixels[i] = 0xff000000u | (*rgb)[0]<<16 | (*rgb)[1]<<8 | (*rgb)[2];
    }
    return upload(r, width, skyline, pixels);
}

class Canvas {
    SDL_Renderer* renderer;
    std::optional<Lettering> normal, large;
    Texture office{nullptr, SDL_DestroyTexture};
    int tracking = 5;

    void glyph(const Lettering& letters, int code, SDL_FRect dst, SDL_Color color)
    {
        const SDL_FRect src{float(letters.offset[code]), 0, float(letters.advance[code]), float(letters.height)};
        SDL_SetTextureColorMod(letters.ink.get(), color.r, color.g, color.b);
        SDL_RenderTexture(renderer, letters.ink.get(), &src, &dst);
    }

public:
    Canvas(SDL_Renderer* r, disc::Image* first, bool startup) : renderer(r)
    {
        if (first) {
            try {
                normal.emplace(r, story::Font(*first, "QUESTI14.FON"));
                large.emplace(r, story::Font(*first, "THEMES18.FON"));
                if (startup) office = office_view(r, *first);
            } catch (const std::exception& e) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Dialog artwork unavailable: %s", e.what());
            }
        }
        if (!normal) normal.emplace(r, 15, normal_widths, normal_pixels);
        if (!large) {
            large.emplace(r, 19, large_widths, large_pixels);
            tracking -= 2; // The generated glyphs already include two spacing columns.
        }
    }

    void box(SDL_FRect rect, SDL_Color color, bool outline = false)
    {
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, 255);
        if (outline) SDL_RenderRect(renderer, &rect);
        else SDL_RenderFillRect(renderer, &rect);
    }

    void banner()
    {
        const SDL_FRect area{0,44,width,skyline};
        if (office) {
            SDL_RenderTexture(renderer,office.get(),nullptr,&area);
            return;
        }
        // A small original bay skyline for setup before locating Disc 1.
        for (int y = 0; y < skyline; ++y)
            box({0,float(44+y),width,1}, {Uint8(6+y/3),Uint8(34+y),Uint8(68+y),255});
        for (int x = 0; x < width; x += 8) {
            const int h = 9 + ((x*13) % 17);
            box({float(x),float(140-h),8,float(h)}, {12,54,83,255});
        }
        for (int i = 0; i < 21; ++i) {
            const int x = i < 13 ? i*17 : 514+(i-13)*17;
            const int h = 16 + (i*37)%42;
            box({float(x),float(140-h),16,float(h)}, {2,19,34,255});
            for (int y = 0; y+7 < h; y += 6)
                for (int j = 0; j < 3; ++j)
                    if ((x+y+3*j)%7 < 2) box({float(x+3+4*j),float(144-h+y),2,2},bar_gold);
        }
        for (const int x : {238, 470}) {
            box({float(x-3),61,7,79},bar_black);
            box({float(x-2),58,4,3},bar_red);
        }
        for (int x = 128; x <= 580; ++x) {
            const int dx = (x < 238 ? 238-x : x > 470 ? x-470 : std::min(x-238,470-x));
            const int y = 67 + dx*(232-dx)*39/(116*116);
            box({float(x),float(y),1,2},bar_black);
            if (x%8 == 0) box({float(x),float(y+1),1,float(114-y)},bar_black);
        }
        box({128,115,452,4},bar_black);
        for (int x=139; x < 580; x+=12) box({float(x),113,2,2},bar_gold);
    }

    void arrow(float x, float y, SDL_Color color)
    {
        for (int i = 0; i < 10; ++i) box({x+i,y+i,1,20.f-i*2},color);
    }

    void label(std::string_view value, float x, float y, SDL_Color ink, int limit = 590, bool right = false)
    {
        std::string ascii;
        int length = 0;
        for (unsigned char c : value) {
            if (c < 32 || c > 126) continue;
            const int next = normal->advance[c] ? normal->advance[c] : large->advance[c];
            if (length+next > limit) {
                const int dots = normal->advance['.']*3;
                while (!ascii.empty() && length+dots > limit) {
                    const auto ch = ascii.back();
                    length -= normal->advance[ch] ? normal->advance[ch] : large->advance[ch];
                    ascii.pop_back();
                }
                ascii += "...";
                length += dots;
                break;
            }
            length += next;
            ascii += char(c);
        }
        if (right) x -= length;
        for (char ch : ascii) {
            const auto& face = normal->advance[ch] ? *normal : *large;
            const float w = float(face.advance[ch]);
            glyph(face,ch,{x,y+(15-face.height)/2,w,float(face.height)},ink);
            x += w;
        }
    }

    // Same oversized initial, blue tab and letter spacing as Screen::menu_heading.
    void heading(std::string_view value, float x, float y, bool active = false, bool hot = false, bool compact = false)
    {
        const auto color = hot ? bar_white : active ? bar_gold : bar_amber;
        box({x+5,y,14,28},active ? bar_red : bar_blue);
        glyph(*large,value.front(),{x,y+2,18,25},color);
        x += 21;
        for (unsigned char c : value.substr(1)) {
            const int ch = std::toupper(c);
            const float w = float(large->advance[ch]);
            glyph(*large,ch,{x,y+6,w,19},color);
            x += w + (c == ' ' ? 5 : tracking - (compact ? 2 : 0));
        }
    }
};

enum Control { gpu, remember,
#ifdef _WIN32
               windows,
#endif
               restoration, mode, monitor, layout, cancel, apply, count };
constexpr std::array displays{DisplayMode::windowed, DisplayMode::borderless, DisplayMode::fullscreen};
constexpr std::array display_labels{"Windowed", "Borderless", "Fullscreen"};
constexpr std::array layouts{Layout::classic, Layout::widescreen, Layout::adaptive};
constexpr std::array layout_labels{"Classic (4:3)", "Widescreen (fixed 16:9)", "Adaptive"};
constexpr float item_height = 28;
constexpr int page_size = 5;

struct Dialog {
    std::span<const GraphicsDevice> devices;
    SettingsDraft& draft;
    std::string_view active;
    const VideoFilter* filter;
    bool startup, missing;
    int index, first = 0;
    Control cursor = gpu;
    bool keyboard = false, remember_edited = false;
    int hover = -1;
    std::vector<Monitor> screens = monitors();
    Control popup = count;
    int highlight = 0, scroll = 0;

    const int top = 93 + (startup ? skyline : 0);
    const int rows = std::min(int(devices.size())+1, 4);
    const float end_rows = float(top + row*rows);
#ifdef _WIN32
    const float lower = end_rows + 32;
#else
    const float lower = end_rows;
#endif
    const float footer = lower + 14 + 44*(layout-restoration+1);
    const int height = int(footer) + 63;

    std::string_view id() const
    {
        if (index) return devices[index-1].id;
        return "auto";
    }

    void select(int value)
    {
        value = std::clamp(value, 0, int(devices.size()));
        if (!startup && value != index && !remember_edited) draft.remember = true;
        index = value;
        first = std::clamp(first, std::max(0, index-rows+1), index);
    }

    SDL_FRect area(Control control, int sub = 0) const
    {
        switch (control) {
        case gpu: return {18, float(top+row*sub), 556, row};
        case remember: return {312, float(top-40), 262, 30};
#ifdef _WIN32
        case windows: return {246, lower-32, 328, 30};
#endif
        case restoration: case mode: case monitor: case layout:
            return {206, lower+12+44*(control-restoration), 368, 34};
        case cancel: return {258, footer+12, 115, 40};
        case apply: return {383, footer+12, 191, 40};
        default: return {};
        }
    }

    int hit(SDL_FPoint mouse) const
    {
        for (int i = 0; i < count; ++i) {
            for (int j = 0; j < (i == gpu ? rows : 1); ++j) {
                const auto box = area(Control(i), j);
                if (SDL_PointInRectFloat(&mouse, &box)) return 10*i+j;
            }
        }
        return -1;
    }

    static bool dropdown(Control c) { return c >= restoration && c <= layout; }

    int choices(Control c) const
    {
        if (c == restoration) return int(filter_choices.size());
        if (c == mode) return int(displays.size());
        if (c == layout) return int(layouts.size());
        return int(screens.size())+1;
    }

    int selected(Control c) const
    {
        if (c == restoration)
            return int(std::ranges::find(filter_choices, draft.values.video, &FilterChoice::mode) - filter_choices.begin());
        if (c == mode) return int(std::ranges::find(displays, draft.values.display)-displays.begin());
        if (c == layout) return int(std::ranges::find(layouts, draft.values.layout)-layouts.begin());
        for (int i = 0; i < int(screens.size()); ++i)
            if (screens[i].key == draft.values.monitor) return i+1;
        return 0;
    }

    std::string_view label(Control c, int i) const
    {
        if (c == restoration) return filter_choices[i].label;
        if (c == mode) return display_labels[i];
        if (c == layout) return layout_labels[i];
        if (i) return screens[i-1].label;
        return "Automatic (current monitor)";
    }

    void choose(Control c, int i)
    {
        if (c == restoration) {
            draft.values.video = filter_choices[i].mode;
            draft.video_selected = true;
        } else if (c == mode) {
            draft.values.display = displays[i];
        } else if (c == layout) {
            draft.values.layout = layouts[i];
        } else {
            draft.values.monitor = i ? screens[i-1].key : "";
            draft.monitor_selected = true;
        }
        popup = count;
    }

    void focus_item(int value)
    {
        const int n = choices(popup);
        highlight = std::clamp(value, 0, n-1);
        scroll = std::clamp(scroll, std::max(0, highlight-page_size+1), std::min(highlight,std::max(0,n-page_size)));
    }

    void expand(Control c)
    {
        popup = cursor = c;
        scroll = 0;
        focus_item(selected(c));
    }

    SDL_FRect list_box() const
    {
        const auto r = area(popup);
        const float h = item_height*std::min(page_size, choices(popup)) + 4;
        // Keep the action labels visible when the list is near the bottom.
        const float y = popup == restoration ? r.y+r.h : r.y-h;
        return {r.x,y,r.w,h};
    }

    int list_item(SDL_FPoint p) const
    {
        const auto b = list_box();
        if (!SDL_PointInRectFloat(&p,&b) || p.y < b.y+2 || p.y >= b.y+b.h-2) return -1;
        return scroll + int((p.y-b.y-2)/item_height);
    }

    void draw(Canvas& c) const
    {
        const auto hot = [&](Control item, int sub = 0) {
            if (popup != count) return item == popup;
            return keyboard ? cursor == item : hover == int(item)*10+sub;
        };
        c.box({0,0,width,float(height)}, bar_black);
        c.heading(startup ? "Graphics setup" : "Settings",18,8,true);
        const auto renderer = filter ? filter->renderer_name() : std::string_view{};
        if (missing) c.label("Previous GPU unavailable",572,15,bar_gold,315,true);
        else if (startup) c.label("In the 1st Degree",572,15,bar_gold,300,true);
        else if (renderer.empty()) c.label("Neural processing off",572,15,bar_gold,380,true);
        else {
            const auto card = choose_gpu(devices,active).index;
            const bool mismatch = card && gpu_mismatch(devices[card-1],renderer);
            auto name = renderer.substr(0,renderer.find('/'));
            if (name.starts_with("Mesa ")) name.remove_prefix(5);
            c.label((mismatch ? "Driver override: " : "Active GPU: ") + std::string(name),
                    572,15,mismatch ? bar_amber : bar_gold,405,true);
        }
        if (startup) c.banner();
        else c.box({18,44,556,1},bar_rule);

        c.heading("Graphics processor",18,float(top-39));
        const auto r = area(remember);
        const auto ink = hot(remember) ? bar_white : bar_gold;
        if (hot(remember)) c.box(r,bar_hover);
        c.label("Remember my GPU choice",543,r.y+8,ink,228,true);
        const float x = 553, y = r.y+7;
        c.box({x,y,16,16},draft.remember ? bar_blue : bar_amber,!draft.remember);
        if (draft.remember) {
            for (int i = 0; i < 4; ++i) c.box({x+2+i,y+7+i,2,3},ink);
            for (int i = 0; i < 8; ++i) c.box({x+6+i,y+9-i,2,3},ink);
        }
        for (int i = 0; i < rows; ++i) {
            const int n = first+i;
            const auto box = area(gpu,i);
            const char* hint = !n ? "System default" :
                devices[n-1].performance && devices.size() > 1 ? "Recommended" :
                devices[n-1].low_power ? "Power saving" : "";
            const bool over = hot(gpu,i) && (!keyboard || index == n);
            if (over) c.box(box,bar_hover);
            if (index == n) c.arrow(box.x+7,box.y+5,bar_red);
            c.label(n ? devices[n-1].name : "Automatic",43,box.y+8,over || index == n ? bar_white : bar_gold,
                    *hint ? 372 : 516);
            c.label(hint,569,box.y+8,bar_amber,146,true);
        }
        if (int(devices.size())+1 > rows) {
            const float size = row*rows/float(devices.size()+1);
            c.box({580,top+size*first,3,size*rows},bar_blue);
        }
#ifdef _WIN32
        if (hot(windows)) c.box(area(windows),bar_hover);
        c.label("Open Windows Graphics Settings",569,lower-24,hot(windows) ? bar_white : bar_gold,318,true);
#endif
        c.box({18,lower+2,556,1},bar_rule);
        constexpr std::array headings{"Filter", "Video mode", "Monitor", "Layout"};
        for (auto item : {restoration, mode, monitor, layout}) {
            const auto field = area(item);
            c.heading(headings[item-restoration],18,field.y+3,popup == item);
            c.box(field,hot(item) ? bar_hover : SDL_Color{9,19,27,255});
            c.box(field,hot(item) ? bar_amber : SDL_Color{95,68,34,255},true);
            const auto value = selected(item);
            c.label(label(item,value),field.x+12,field.y+9,hot(item) ? bar_white : bar_gold,
                    int(field.w)-(item == restoration ? 88 : 52));
            if (item == restoration)
                c.label(SDL_GetKeyName(filter_choices[value].key),field.x+field.w-46,field.y+9,bar_amber,32,true);
            c.box({field.x+field.w-34,field.y+1,33,field.h-2},popup == item ? bar_blue : bar_hover);
            for (int i = 0; i < 7; ++i)
                c.box({field.x+field.w-24+i,field.y+(popup == item ? 20-i : 14+i),13.f-i*2,1},bar_amber);
        }
        c.box({18,footer,556,1},bar_rule);
        const bool changed = !startup && id() != active;
        const char* note = !draft.remember ? "Ask again at startup." :
                           changed ? "Restart to use this GPU." :
#ifdef _WIN32
                           "Windows can pick the GPU.";
#else
                           startup ? "F10 opens Settings." : "Restart after GPU changes.";
#endif
        if (!draft.values.monitor.empty() && !selected(monitor)) note = "Saved monitor unavailable.";
        else if (screens.size() > 1 && selected(monitor) && draft.values.display == DisplayMode::windowed &&
                 std::string_view(SDL_GetCurrentVideoDriver()) == "wayland") note = "Drag window to monitor.";
        else if (filter && filter->remastered_unavailable()) note = "Restoration unavailable.";
        else if (filter && filter->ai_unavailable()) note = "Smart Upscale unavailable.";
        c.label(note,20,footer+25,changed ? bar_amber : bar_gold,230);
        for (auto item : {cancel, apply}) {
            const auto box = area(item);
            const char* title = item == cancel ? (startup ? "Quit" : "Cancel") : startup ? "Start game" : "Save changes";
            if (hot(item)) c.box(box,bar_hover);
            c.heading(title,box.x+6,box.y+6,item == apply,hot(item),true);
        }

        if (!startup) {
            c.box({0,0,width,float(height)},SDL_Color{157,82,23,255},true);
            c.box({0,0,width,2},bar_amber);
        }
        if (popup == count) return;
        const auto b = list_box();
        c.box({b.x+4,b.y+4,b.w,b.h},bar_black);
        c.box(b,bar_black);
        c.box(b,bar_amber,true);
        const int n = choices(popup);
        for (int i = scroll; i < std::min(scroll+page_size,n); ++i) {
            const float line = b.y+2+(i-scroll)*item_height;
            if (i == highlight) c.box({b.x+2,line,b.w-4,item_height},bar_hover);
            if (i == selected(popup)) c.arrow(b.x+9,line+4,bar_red);
            c.label(label(popup,i),b.x+28,line+7,i == highlight ? bar_white : bar_gold,
                    int(b.w)-(popup == restoration ? 76 : 40));
            if (popup == restoration)
                c.label(SDL_GetKeyName(filter_choices[i].key),b.x+b.w-12,line+7,bar_amber,32,true);
        }
        if (n > page_size) {
            const float unit = (b.h-4)/n;
            c.box({b.x+b.w-6,b.y+2+scroll*unit,4,page_size*unit},bar_blue);
        }
    }

    std::optional<DialogResult> activate(int sub = 0)
    {
        switch (cursor) {
        case gpu: select(first+sub); break;
        case remember: draft.remember = !draft.remember; remember_edited = true; break;
        case restoration: case mode: case monitor: case layout: expand(cursor); break;
#ifdef _WIN32
        case windows:
            if (!SDL_OpenURL("ms-settings:display-advancedgraphics"))
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Graphics settings",
                    "Open Windows Settings > System > Display > Graphics to set the player preference.", nullptr);
            break;
#endif
        case cancel: return DialogResult::cancel;
        case apply: draft.values.gpu = id(); return DialogResult::apply;
        default: break;
        }
        return {};
    }

    std::optional<DialogResult> point(SDL_FPoint mouse, bool click)
    {
        keyboard = false;
        hover = hit(mouse);
        if (popup != count) {
            const int item = list_item(mouse);
            if (item >= 0) {
                highlight = item;
                if (click) choose(popup,item);
            } else if (click) {
                const auto old = popup;
                popup = count;
                if (hover >= 0 && dropdown(Control(hover/10)) && Control(hover/10) != old)
                    expand(Control(hover/10));
            }
            return {};
        }
        if (!click || hover < 0) return {};
        cursor = Control(hover/10);
        return activate(hover%10);
    }

    void displays_changed()
    {
        screens = monitors();
        popup = count;
    }

    void wheel(SDL_FPoint mouse, int direction)
    {
        if (popup != count) focus_item(highlight + direction);
        else if (mouse.y >= top && mouse.y < end_rows && mouse.x >= 0 && mouse.x < width)
            select(index + direction);
    }

    std::optional<DialogResult> key(const SDL_KeyboardEvent& event)
    {
        keyboard = true;
        hover = -1;
        const auto k = event.key;
        const bool enter = k == SDLK_RETURN || k == SDLK_KP_ENTER;
        const int d = k == SDLK_UP || k == SDLK_LEFT ? -1 : k == SDLK_DOWN || k == SDLK_RIGHT ? 1 : 0;
        if (event.repeat && !d) return {};
        if (const auto shortcut = filter_shortcut(k, event.mod)) {
            cursor = restoration;
            choose(restoration, *shortcut);
            return {};
        }
        if (k == SDLK_F10 && !startup) return DialogResult::cancel;
        if (k == SDLK_TAB) {
            popup = count;
            cursor = Control((cursor + ((event.mod & SDL_KMOD_SHIFT) ? count-1 : 1)) % count);
        } else if (popup != count) {
            if (k == SDLK_ESCAPE) popup = count;
            else if (k == SDLK_HOME) focus_item(0);
            else if (k == SDLK_END) focus_item(choices(popup)-1);
            else if (d) focus_item(highlight+d);
            else if (enter || k == SDLK_SPACE) choose(popup,highlight);
        } else if (k == SDLK_ESCAPE) {
            return DialogResult::cancel;
        } else if (enter) {
            if (cursor != cancel
#ifdef _WIN32
                && cursor != windows
#endif
            ) cursor = apply;
            return activate();
        } else if (k == SDLK_SPACE && cursor != gpu) {
            return activate();
        } else if (d && cursor == gpu) {
            select(index+d);
        } else if (d && dropdown(cursor)) {
            if (k == SDLK_UP || k == SDLK_DOWN) expand(cursor);
            else choose(cursor,(selected(cursor)+d+choices(cursor))%choices(cursor));
        }
        return {};
    }
};

struct Shortcuts {
    static constexpr int height = 486;
    static constexpr SDL_FRect close{436,441,138,40};
    std::string_view tip;
    int hover = -1;

    void draw(Canvas& c) const
    {
        c.box({0,0,width,height},bar_black);
        c.box({0,0,width,height},{157,82,23,255},true);
        c.box({0,0,width,2},bar_amber);
        c.heading("Keyboard shortcuts",18,8,true);
        c.label("F1",574,15,bar_gold,40,true);
        c.box({18,44,556,1},bar_rule);
        c.box({296,54,1,374},bar_rule);

        constexpr float left = 18, right = 314;
        const auto group = [&](float x, float y, std::string_view name) {
            c.heading(name,x,y,false,false,true);
            return [&,x,y](std::string_view action, std::string_view keys) mutable {
                c.label(action,x+2,y+34,bar_white);
                c.label(keys,x+258,y+34,bar_gold,200,true);
                y += 19;
            };
        };
        auto navigation = group(left,52,"Navigation");
        navigation("Move focus","Arrows / Tab");
        navigation("Select","Enter");
        navigation("Back or cancel","Esc");
        navigation("Menus","Alt+F / Alt+P / Alt+V");

        auto playback = group(right,52,"Playback");
        playback("Pause or resume","Space");
        playback("Restart","R");
        playback("Skip current part","Esc / Enter");
        playback("Skip whole sequence","S");

        auto files = group(left,168,"Files");
        files("Open discs","Ctrl+O");
        files("New case","Ctrl+N");
        files("Save case","Ctrl+S");
        files("Load case","Ctrl+L");
        files("Browse movies","M");
        files("Browse tapes","Ctrl+T");

        auto picture = group(right,168,"Picture");
        for (const auto& choice : filter_choices) picture(choice.label,SDL_GetKeyName(choice.key));
        picture("Settings","F10");
        picture("Toggle fullscreen","F11");

        auto office = group(left,322,"Office");
        office("Office / Interviews","F2 / F3");
        office("Witnesses","W or 1");
        office("Tapes","T or 2");
        office("Documents","D or 3");

        auto trial = group(right,322,"Trial");
        trial("Go to trial","G or F4");
        trial("Finish witness or rest","C");
        trial("Results at The End","Esc");
        trial("New case at results","N");

        c.box({18,438,556,1},bar_rule);
        c.label(tip,20,454,bar_gold,400);
        if (hover >= 0) c.box(close,bar_hover);
        c.label("Esc",close.x+5,close.y+12,bar_amber);
        c.heading("Close",close.x+48,close.y+6,false,hover>=0);
    }

    void displays_changed() {}
    void wheel(SDL_FPoint, int) {}

    std::optional<DialogResult> key(const SDL_KeyboardEvent& event)
    {
        if (event.repeat) return {};
        const auto k = event.key;
        if (k == SDLK_F1 || k == SDLK_ESCAPE || k == SDLK_RETURN || k == SDLK_KP_ENTER)
            return DialogResult::cancel;
        if (k == SDLK_TAB) hover = 0;
        return {};
    }

    std::optional<DialogResult> point(SDL_FPoint mouse, bool click)
    {
        hover = SDL_PointInRectFloat(&mouse,&close) ? 0 : -1;
        if (click && hover >= 0) return DialogResult::cancel;
        return {};
    }
};

DialogResult run_dialog(SDL_Window* parent, auto& dialog, disc::Image* first,
                        const std::function<void()>& paint_game)
{
    // Only the pre-launch GPU picker needs its own window, before the driver
    // has been selected. In a running case keep the same SDL window and GPU.
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> setup(nullptr, SDL_DestroyWindow);
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> software(nullptr, SDL_DestroyRenderer);
    if (!parent) {
        SDL_Rect desktop{};
        const bool wide = SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &desktop) &&
                          desktop.w >= width*3/2 && desktop.h >= dialog.height*3/2+64;
        setup.reset(SDL_CreateWindow("In the 1st Degree Enhanced - Graphics setup",
            wide ? width*3/2 : width, wide ? dialog.height*3/2 : dialog.height,
            SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY));
        check(bool(setup));
        set_window_icon(setup.get());
        software.reset(SDL_CreateRenderer(setup.get(), "software"));
        check(software && SDL_SetRenderLogicalPresentation(software.get(), width, dialog.height,
              SDL_LOGICAL_PRESENTATION_LETTERBOX));
    }
    auto* window = parent ? parent : setup.get();
    auto* paint = SDL_GetRenderer(window);
    check(paint != nullptr);
    Texture panel(SDL_CreateTexture(paint, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                                    width, dialog.height), SDL_DestroyTexture);
    check(panel && SDL_SetTextureScaleMode(panel.get(), SDL_SCALEMODE_NEAREST));
    Canvas canvas(paint, first, !parent);
    if (setup) check(SDL_ShowWindow(window));
    const auto id = SDL_GetWindowID(window);
    while (true) {
        check(SDL_SetRenderTarget(paint, panel.get()));
        dialog.draw(canvas);
        check(SDL_SetRenderTarget(paint, nullptr));
        if (paint_game) paint_game();
        int w, h;
        check(SDL_GetRenderLogicalPresentation(paint, &w, &h, nullptr));
        const SDL_FRect dest{float((w-width)/2),float((h-dialog.height)/2),width,float(dialog.height)};
        if (parent) {
            SDL_BlendMode blend;
            check(SDL_GetRenderDrawBlendMode(paint,&blend));
            check(SDL_SetRenderDrawBlendMode(paint,SDL_BLENDMODE_BLEND));
            SDL_SetRenderDrawColor(paint,0,0,0,155);
            SDL_RenderFillRect(paint,nullptr);
            SDL_FRect shadow{dest.x+5,dest.y+6,dest.w,dest.h};
            SDL_RenderFillRect(paint,&shadow);
            check(SDL_SetRenderDrawBlendMode(paint,blend));
        }
        check(SDL_RenderTexture(paint, panel.get(), nullptr, &dest));
        check(SDL_RenderPresent(paint));
        SDL_Event e;
        check(SDL_WaitEvent(&e));
        if (e.type == SDL_EVENT_QUIT) return DialogResult::quit;
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == id)
            return parent ? DialogResult::quit : DialogResult::cancel;
        if (e.type == SDL_EVENT_DISPLAY_ADDED || e.type == SDL_EVENT_DISPLAY_REMOVED ||
            e.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED) {
            dialog.displays_changed();
        }
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
            dialog.hover = -1;
        if (e.type == SDL_EVENT_KEY_DOWN && (!e.key.windowID || e.key.windowID == id)) {
            if (auto result = dialog.key(e.key)) return *result;
        } else if (e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.windowID == id && e.wheel.y &&
                   SDL_ConvertEventToRenderCoordinates(paint, &e)) {
            const bool up = (e.wheel.y > 0) != (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
            dialog.wheel({e.wheel.mouse_x - dest.x,e.wheel.mouse_y - dest.y},up ? -1 : 1);
        } else if ((e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                   SDL_GetWindowFromEvent(&e) == window && SDL_ConvertEventToRenderCoordinates(paint, &e)) {
            const bool click = e.type == SDL_EVENT_MOUSE_BUTTON_UP;
            if (click && e.button.button != SDL_BUTTON_LEFT) continue;
            const SDL_FPoint point{(click ? e.button.x : e.motion.x) - dest.x,
                                   (click ? e.button.y : e.motion.y) - dest.y};
            if (auto result = dialog.point(point, click)) return *result;
        }
    }
}
} // namespace

DialogResult settings_window(SDL_Window* parent, std::span<const GraphicsDevice> devices,
                             SettingsDraft& draft, std::string_view active_gpu, const VideoFilter* filter,
                             disc::Image* first, const std::function<void()>& paint_game)
{
    const auto choice = choose_gpu(devices, draft.values.gpu);
    Dialog dialog{devices, draft, active_gpu, filter, !parent, choice.missing, choice.index};
    dialog.select(choice.index);
    return run_dialog(parent, dialog, first, paint_game);
}

DialogResult shortcuts_window(SDL_Window* parent, disc::Image* first, std::string_view tip,
                              const std::function<void()>& paint_game)
{
    Shortcuts guide{tip};
    return run_dialog(parent, guide, first, paint_game);
}
} // namespace cue
