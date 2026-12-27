// SPDX-License-Identifier: GPL-3.0-only
#include "artwork.hpp"
#include "mohawk.hpp"
#include "scene_composite.hpp"
#include "video_filter.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
static_assert(cue::movie_kind("MOVIES1/NIS/140.MOV") == cue::MovieKind::travel);
static_assert(cue::movie_kind("MOVIES1/NIS/141.MOV") == cue::MovieKind::travel);
static_assert(cue::movie_kind("MOVIES1/NIS/142.MOV") == cue::MovieKind::travel);
static_assert(cue::movie_kind("MOVIES1/NIS/RUBY1.MOV") == cue::MovieKind::scenery);
static_assert(cue::movie_kind("MOVIES2/NEWSNIS2/441.MOV") == cue::MovieKind::scenery);
static_assert(cue::movie_kind("MOVIES1/YVOVISIT/101.MOV") == cue::MovieKind::standard);

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

cue::VideoFrame pattern(int w, int h)
{
    cue::VideoFrame frame{w, h, 1.25, {}};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto lum = static_cast<std::uint8_t>((y < h/2 ? 36 : 190) + (x%2)*16);
            frame.rgba.insert(frame.rgba.end(), {lum, lum, lum, 255});
        }
    }
    return frame;
}

void check(const cue::VideoFrame& source, const cue::VideoFrame& result, int scale = 2)
{
    require(result.width == source.width * scale && result.height == source.height * scale &&
        result.rgba.size() == source.rgba.size() * scale * scale &&
        result.seconds == source.seconds, "Incorrect frame scale or timestamp");
    require(result.rgba[0] < 90 && result.rgba[result.rgba.size()-4] > 140, "Wrong levels or orientation");
    for (std::size_t i = 3; i < result.rgba.size(); i += 4)
        require(result.rgba[i] == 255, "Output is not opaque");
}

void check_scene_composite()
{
    const auto solid = [](int w, int h, std::uint8_t v){
        cue::VideoFrame f{w,h,0,{}};
        f.rgba.resize(4*w*h,v);
        for (std::size_t k=3; k<f.rgba.size(); k+=4) f.rgba[k]=255;
        return f;
    };
    auto room = solid(128,96,255);
    auto movie = solid(96,96,254);
    for (std::size_t k=1; k<movie.rgba.size(); k+=4) movie.rgba[k]=240;
    const auto restored = solid(576,576,237);
    auto display = restored;
    const auto alpha = [&](int x, int y){return display.rgba[4*((6*y+3)*display.width+6*x+3)+3];};
    cue::SceneComposite composite;
    require(!composite.apply(movie,0,0,movie,display), "Full-frame movie acquired a matte");
    require(!composite.apply(room,128,0,movie,display), "Offscreen movie acquired a matte");
    require(!composite.apply(room,32,0,movie,movie), "Unscaled movie acquired a matte");
    require(composite.apply(room,32,0,movie,display) && !alpha(0,20),
            "The white window and pink movie highlight still meet at a hard edge");
    for (std::size_t i=0; i<display.rgba.size(); ++i)
        if (i%4!=3) require(display.rgba[i]==restored.rgba[i], "Compositing changed neural RGB");

    // A solid foreground splits the frame. The matching patch on its right
    // does not touch any visible join and must retain the movie.
    for (int j=0; j<96; ++j) for (int i=42; i<54; ++i)
        movie.rgba[(j*96+i)*4] = 60;
    const auto cut = movie;
    display = restored;
    require(composite.apply(room,32,0,movie,display) && !alpha(0,32) &&
            alpha(48,32)==255 && alpha(86,32)==255 && alpha(34,32)>0 && alpha(34,32)<255,
            "Incorrect transition beside foreground");
    display = restored;
    require(composite.apply(room,0,0,movie,display) && !alpha(95,40) && alpha(5,40)==255,
            "Right-hand join used the wrong coordinates");

    // Motion overrides a good colour match. A cut must discard that veto.
    for (int j=0; j<96; ++j) for (int i=42; i<54; ++i)
        movie.rgba[(j*96+i)*4] = 254;
    movie.seconds=1./15;
    display = restored;
    require(composite.apply(room,0,0,movie,display) && alpha(48,48)==255,
            "Moving edge replaced by still");
    composite.reset();
    display = restored;
    require(composite.apply(room,0,0,movie,display) && !alpha(48,48), "Movement persisted across cut");
    display = restored;
    const int changed = 4*(200*display.width+127);
    display.rgba[changed]++;
    require(composite.apply(room,32,0,movie,display,&restored) &&
            display.rgba[changed+3]==255 && !alpha(0,20), "Redrawn character detail lost opacity");
    display = restored;
    require(composite.apply(room,16,1,cut,display,nullptr,true) &&
            !alpha(0,40) && !alpha(95,40) && alpha(48,40)==255, "Clipped poster alignment failed");
    const auto saved = display.rgba;
    require(!composite.apply(solid(128,96,0),16,0,cut,display) && display.rgba==saved,
            "Unrelated background affected the movie");

    // A single changed codeword cannot dislodge the entire matching patch.
    // The moving block itself, including all four corners, must be opaque.
    auto patch = solid(96,96,255);
    const auto paint = [&](int value) {
        for (int j=48; j<50; ++j) for (int i=48; i<50; ++i)
            patch.rgba[(j*patch.width+i)*4] = static_cast<std::uint8_t>(value);
    };
    const auto step = [&](int frame, int offset = 16, bool still = false) {
        patch.seconds = frame/15.;
        display = restored;
        require(composite.apply(room,offset,0,patch,display,nullptr,still), "Lost the matched room");
    };
    const auto check_block = [&] {
        for (int y=288; y<300; ++y) for (int x=288; x<300; ++x)
            require(display.rgba[(y*display.width+x)*4+3]==255, "Blend leaked into a protected block");
    };
    step(0);
    paint(227);
    step(1);
    check_block();
    require(alpha(44,48)<48, "One moving block switched off a stationary neighbor");
    step(2);
    require(alpha(48,48)>180, "A stationary patch flashed back in one frame");
    for (int i=3; i<=14; ++i) step(i);
    require(alpha(48,48)<128, "A motion veto permanently covered the room");
    paint(255);
    step(15);
    check_block();
    step(17);
    require(!alpha(48,48), "A skipped frame retained the old matte");
    paint(227);
    step(18);
    check_block();
    paint(255);
    step(19,24);
    require(!alpha(48,48), "A new aperture inherited motion from the previous one");
    paint(227);
    step(20,24);
    paint(255);
    step(21,24,true);
    require(!alpha(48,48), "Still image inherited movie motion");

    // Without a tracked subject there is no evidence that a detail change
    // is a spill from a nearby shoulder. Keep it even after a long hold.
    for (int i=0; i<8; ++i) step(i);
    patch.seconds=8./15;
    display=restored;
    display.rgba[4*(288*display.width+288)]++;
    require(composite.apply(room,16,0,patch,display,&restored), "Lost the room behind a hold");
    check_block();
    composite.reset();
    patch=solid(96,96,30);
    display=restored;
    require(!composite.apply(room,16,0,patch,display), "Unrelated scene matched the whole room");
    patch=solid(96,96,255);
    step(1);
    require(!alpha(48,48), "New shot inherited a rejected mask");

    // A cut inside one movie can keep the same clock, size and placement.
    // Leave the border matched so the previous mask is still active.
    for (int y=8; y<88; ++y) for (int x=8; x<88; ++x)
        patch.rgba[(y*patch.width+x)*4]=60;
    step(2);
    check_block();
    patch=solid(96,96,255);
    step(3);
    require(!alpha(48,48), "Cut inside a continuous movie retained the old foreground");

    // At low brightness Simon's jacket can match the wood behind it.
    // Keep the edge blended without cutting a hole in the sleeve.
    display=restored;
    require(composite.apply(solid(128,96,39),32,0,solid(96,96,36),display) &&
            !alpha(0,20) && alpha(36,20)>0 && alpha(36,20)<255 && alpha(48,20)==255,
            "Shadow match removed the dark foreground or exposed the join");
}

// A moving diagonal tests all subpixel phases. At disc resolution
// the light and dark sides should remain in the same place after restoration.
void check_reconstruction(cue::VideoFilter& filter)
{
    filter.reset_history();
    // Cover every output phase, including boundaries between adjacent cells.
    // A solid field must stay solid even when the 2x model has a phase bias.
    auto flat = pattern(19, 13);
    for (std::size_t p = 0; p < flat.rgba.size(); p += 4) {
        flat.rgba[p] = 41;
        flat.rgba[p+1] = 77;
        flat.rgba[p+2] = 213;
        flat.rgba[p+3] = 105;
    }
    const auto& solid = filter.apply(flat);
    require(solid.width == 6*flat.width && solid.height == 6*flat.height, "Flat picture lost 6x output");
    for (std::size_t i = 0; i < solid.rgba.size(); ++i)
        require(solid.rgba[i] == solid.rgba[i%4], "Solid color acquired a visible grid");
    require(solid.rgba[3] == 105, "Flat picture lost opacity");
    cue::VideoFrame flat_art;
    bool portrait = false;
    require(filter.restore_still(flat, flat_art, portrait) && !portrait &&
            flat_art.width == 6*flat.width && flat_art.height == 6*flat.height,
            "Flat artwork lost 6x output");
    for (std::size_t i = 0; i < flat_art.rgba.size(); ++i)
        require(flat_art.rgba[i] == flat.rgba[i%4], "Solid artwork changed color or opacity");

    auto frame = pattern(47, 33);
    const auto check_edge = [&](const cue::VideoFrame& result) {
        require(filter.mode() == cue::VideoMode::remastered, "Reconstruction fell back");
        constexpr int scale = 6;
        check(frame, result, scale);
        int total = 0;
        for (int y = 0; y < frame.height; ++y) {
            for (int x = 0; x < frame.width; ++x) {
                const int i = 4*(y*frame.width+x);
                const int j = 4*scale*(y*result.width+x);
                int mean = 0;
                for (int v = 0; v < scale; ++v)
                    for (int u = 0; u < scale; ++u)
                        mean += result.rgba[j+4*(v*result.width+u)+1];
                mean = (mean+scale*scale/2)/(scale*scale);
                const int original = frame.rgba[i+1];
                require((mean < 128) == (original < 128), "Reconstruction moved an edge");
                total += mean > original ? mean-original : original-mean;
            }
        }
        require(total < 8*frame.width*frame.height, "Reconstruction changed scene brightness");
    };
    for (int step = 0; step < 4; ++step) {
        frame.seconds += 1.0/15;
        for (int y = 0; y < frame.height; ++y) {
            for (int x = 0; x < frame.width; ++x) {
                const int i = 4*(y*frame.width+x);
                const auto level = static_cast<std::uint8_t>(x < 11+y/2+step ? 46 : 208);
                frame.rgba[i] = frame.rgba[i+1] = frame.rgba[i+2] = level;
            }
        }
        check_edge(filter.apply(frame));
        cue::VideoFrame still;
        bool face = false;
        require(filter.restore_still(frame, still, face) && !face, "Missing scene reconstruction");
        check_edge(still);
    }
}

cue::VideoFrame bitmap_frame(mohawk::Archive& art, int id, int palette_id)
{
    mohawk::IndexedPalette palette{};
    mohawk::apply_palette(palette, art.read("tPAL", palette_id));
    const auto bitmap = mohawk::decode_bitmap(art.read("tBMP", id));
    cue::VideoFrame image{bitmap.width, bitmap.height, 0, {}};
    for (auto index : bitmap.pixels) {
        const auto rgb = palette[index].value();
        image.rgba.insert(image.rgba.end(), {rgb[0], rgb[1], rgb[2], 255});
    }
    return image;
}

// Reduce the restored image to the original grid and compare the signed
// brightness steps across strong edges. The general still model averaged
// over six levels of error on the street and courthouse photographs.
void check_scenery(cue::VideoFilter& filter, mohawk::Archive& art, int id)
{
    const auto src = bitmap_frame(art, id, id);
    cue::VideoFrame out;
    bool portrait = false;
    require(filter.restore_still(src, out, portrait) && !portrait &&
            out.width == src.width*6 && out.height == src.height*6, "Missing 6x scenery");
    const auto brightness = [](const cue::VideoFrame& f, int x, int y) {
        const auto* p = f.rgba.data() + 4*(y*f.width+x);
        return .299f*p[0]+.587f*p[1]+.114f*p[2];
    };
    std::vector<float> reduced(src.width*src.height);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            float sum = 0;
            for (int v = 0; v < 6; ++v)
                for (int u = 0; u < 6; ++u)
                    sum += brightness(out, 6*x+u, 6*y+v);
            reduced[y*src.width+x] = sum/36;
        }
    }
    double error = 0;
    int edges = 0;
    for (int y = 1; y+1 < src.height; ++y) {
        for (int x = 1; x+1 < src.width; ++x) {
            const auto measure = [&](int dx, int dy) {
                const float source = brightness(src,x+dx,y+dy) - brightness(src,x-dx,y-dy);
                if (std::abs(source) <= 24) return;
                const int p = y*src.width+x, d = dy*src.width+dx;
                error += std::abs(reduced[p+d] - reduced[p-d] - source);
                ++edges;
            };
            measure(1,0);
            measure(0,1);
        }
    }
    require(edges > 100000 && error < 5*edges, "Scenery lost the source edges");
}

// The seated Ruby question screen is two indexed bitmaps sharing a palette.
// Check the actual image pair, including the marks that used to appear on
// the floor even when the foreground portrait wasn't present.
void check_studio(cue::VideoFilter& filter, disc::Image& disc)
{
    mohawk::Archive art(disc.open_file("RSRC1/AL236_1.MHK"));
    const auto ruby = bitmap_frame(art, 2001, 2000);
    const auto studio = bitmap_frame(art, 2054, 2000);
    cue::VideoFrame first, room, repeat;
    bool face = false;
    require(filter.restore_still(ruby, first, face) && face && first.width == 6*ruby.width,
            "Missing seated Ruby portrait");
    require(filter.restore_still(studio, room, face) && !face &&
            room.width == 6*640 && room.height == 6*320, "Incorrect studio restoration");
    check_scenery(filter, art, 2100);
    require(filter.restore_still(ruby, repeat, face) && face && repeat.rgba == first.rgba,
            "Seated portrait inherited scene history");

    // Measure the horizontal luma difference one disc pixel apart in the
    // shadow below the mural. The old 6x pass averaged over 4 levels here.
    const auto luma = [](const cue::VideoFrame& image, int x, int y) {
        const auto* p = image.rgba.data() + 4*(y*image.width+x);
        return (299*p[0]+587*p[1]+114*p[2]+500)/1000;
    };
    int variation = 0, drift = 0, samples = 0;
    for (int y = 6*251; y < 6*275; ++y) {
        for (int x = 6*370; x < 6*419; ++x) {
            const int value = luma(room, x, y);
            variation += std::abs(value - luma(room, x+6, y));
            drift += value - luma(studio, x/6, y/6);
            ++samples;
        }
    }
    require(variation < 3*samples && std::abs(drift) < 2*samples,
            "Studio floor acquired a texture or changed brightness");
}

void check_travel(cue::VideoFilter& filter, const char* path)
{
    disc::Image disc(path);
    for (const char* name : {"MOVIES1/NIS/140.MOV", "MOVIES1/NIS/141.MOV", "MOVIES1/NIS/142.MOV"}) {
        cue::Movie movie(disc.open_file(name));
        std::deque<cue::VideoFrame> frames;
        std::vector<float> audio;
        const int index = std::string_view(name).ends_with("140.MOV") ? 76 : 30;
        while (frames.size() <= std::size_t(index+1) && movie.advance(frames, audio)) audio.clear();
        require(frames.size() > std::size_t(index+1), "Travel footage is incomplete");
        const auto& original = frames[index];
        const auto kind = cue::movie_kind(name);
        filter.reset_history();
        const auto general = filter.apply(original, cue::MovieKind::scenery);
        require(!filter.travel_applied(), "Normal exterior movie used the travel filter");
        const auto restored = filter.apply(original, kind);
        require(filter.travel_applied() && !filter.character_applied() && !filter.redraw_applied() &&
                restored.width == 1536 && restored.height == 1152 && restored.seconds == original.seconds &&
                restored.rgba != general.rgba, "Missing 6x travel restoration");
        for (std::size_t i = 3; i < restored.rgba.size(); i += 4)
            require(restored.rgba[i] == 255, "Travel filter changed opacity");
        filter.apply(frames[index+1], kind);
        filter.reset_history();
        require(!filter.travel_applied() && filter.apply(original, kind).rgba == restored.rgba,
                "Travel filter kept stale history after a seek");
        require(filter.apply(original, cue::MovieKind::scenery).rgba == general.rgba && !filter.travel_applied(),
                "Travel filter changed the general exterior pass");
        filter.select(cue::VideoMode::ai);
        const auto smart = filter.apply(original);
        filter.reset_history();
        require(filter.apply(original, kind).rgba == smart.rgba && !filter.travel_applied(),
                "Travel filtering leaked into Smart Upscale");
        filter.select(cue::VideoMode::remastered);
    }
}

// Optional hardware test with the user's first disc. This shot has a small
// portrait track, but no ordinary 2x face match.
void check_small_portrait(cue::VideoFilter& filter, const char* path)
{
    disc::Image disc(path);
    cue::Movie movie(disc.open_file("MOVIES1/YVOVISIT/101.MOV"));
    std::deque<cue::VideoFrame> frames;
    std::vector<float> audio;
    while (frames.empty() && movie.advance(frames, audio)) audio.clear();
    require(!frames.empty(), "Missing Yvonne frame");
    const auto& original = frames.front();
    filter.select(cue::VideoMode::ai);
    filter.apply(original);
    require(!filter.face_applied() && !filter.small_portrait_applied(),
            "Small portrait changed Smart Upscale");
    filter.select(cue::VideoMode::remastered);
    const auto restored = filter.apply(original);
    require(!filter.face_applied() && filter.small_portrait_applied() &&
            restored.width == 6*original.width &&
            restored.height == 6*original.height && restored.seconds == original.seconds,
            "Small portrait model or track unavailable");

    // Break the lookup outside the portrait and its receptive field.
    auto other = original;
    const int sample = (23*other.height/24)*other.width + other.width/32;
    other.rgba[4*sample] ^= 1;
    filter.reset_history();
    const auto& plain = filter.apply(other);
    require(!filter.face_applied() && !filter.small_portrait_applied() && !filter.character_applied() &&
            !filter.redraw_applied() &&
            plain.width == restored.width && plain.height == restored.height,
            "Unmatched frame received a portrait");
    int changed = 0;
    for (int y = 0; y < 6*100; ++y) {
        for (int x = 0; x < restored.width; ++x) {
            const int p = 4*(y*restored.width+x);
            require(restored.rgba[p+3] == plain.rgba[p+3], "Small portrait changed opacity");
            if (std::equal(restored.rgba.begin()+p, restored.rgba.begin()+p+3, plain.rgba.begin()+p)) continue;
            require(x >= 6*60 && x < 6*135 && y < 6*65, "Portrait changed the surrounding artwork");
            ++changed;
        }
    }
    require(changed > 100, "Small portrait had no visible correction");
    filter.reset_history();
    require(!filter.small_portrait_applied(), "Portrait state survived a seek");
    require(filter.apply(original).rgba == restored.rgba, "Small portrait inherited stale history");
    filter.reset_history();
    require(filter.apply(original, cue::MovieKind::scenery).rgba == restored.rgba,
            "Scenery processing changed a small face");
    filter.reset_history();
    require(filter.apply(original, cue::MovieKind::travel).rgba == restored.rgba && !filter.travel_applied(),
            "Travel processing changed a small face");

    // Close-ups keep the shared face model. Check the additional display
    // pass independently, including mode switches and stale movie history.
    cue::Movie interview(disc.open_file("MOVIES1/RQARTTH/RA0025.MOV"));
    frames.clear();
    while (frames.empty() && interview.advance(frames, audio)) audio.clear();
    require(!frames.empty(), "Missing Ruby frame");
    filter.reset_history();
    const auto close = filter.apply(frames.front());
    require(filter.face_applied() && !filter.small_portrait_applied(), "Wrong face model for a close-up");
    require(filter.character_applied() && filter.redraw_applied(), "No hair redraw on the Ruby close-up");
    for (std::size_t p = 3; p < close.rgba.size(); p += 4)
        require(close.rgba[p] == 255, "Close-up changed opacity");
    filter.select(cue::VideoMode::ai);
    filter.apply(frames.front());
    require(filter.face_applied() && !filter.small_portrait_applied(), "Smart Upscale changed the face match");
    require(!filter.character_applied() && !filter.redraw_applied(), "Character model leaked into Smart Upscale");
    filter.select(cue::VideoMode::remastered);
    require(filter.apply(frames.front()).rgba == close.rgba, "Reopening a portrait changed its appearance");
    filter.reset_history();
    require(!filter.character_applied() && !filter.redraw_applied(), "Character processing survived a seek");
    require(filter.apply(frames.front(), cue::MovieKind::scenery).rgba == close.rgba,
            "Scenery processing changed a close-up");
    filter.reset_history();
    require(filter.apply(frames.front(), cue::MovieKind::travel).rgba == close.rgba && !filter.travel_applied(),
            "Travel processing changed a close-up");
    check_studio(filter, disc);
    filter.reset_history();
    require(filter.apply(frames.front()).rgba == close.rgba, "Studio art changed the movie portrait");

    // Alternate between the dense study and the compact motion tracks.
    // Seeking to the same disc pixels must restore the same material phase.
    for (const char* name : {"MOVIES1/SQGUN/SA0007.MOV", "MOVIES1/YQARTTH/YA0002.MOV",
                             "MOVIES1/RQARTTH/RA0030.MOV"}) {
        cue::Movie shot(disc.open_file(name));
        std::deque<cue::VideoFrame> poses;
        while (poses.empty() && shot.advance(poses, audio)) audio.clear();
        require(!poses.empty(), "Missing cast frame");
        filter.reset_history();
        const auto first = filter.apply(poses.front());
        require(filter.redraw_applied(), "Missing cast-wide redraw");
        filter.reset_history();
        require(filter.apply(frames.front()).rgba == close.rgba, "Another actor changed Ruby");
        filter.reset_history();
        require(filter.apply(poses.front()).rgba == first.rgba, "Material phase changed after seeking");
    }
}

void check_testimony(cue::VideoFilter& filter, const char* path)
{
    disc::Image disc(path);
    mohawk::Archive art(disc.open_file("RSRC2/AL236_2.MHK"));
    check_scenery(filter, art, 1007);
    const auto frame_at = [&](const char* name, int index = 0) {
        cue::Movie movie(disc.open_file(name));
        std::deque<cue::VideoFrame> frames;
        std::vector<float> audio;
        for (;;) {
            while (frames.empty() && movie.advance(frames, audio)) audio.clear();
            require(!frames.empty(), "Missing testimony frame");
            if (index-- == 0) return std::move(frames.front());
            frames.pop_front();
        }
    };

    const auto street = frame_at("MOVIES2/NEWSNIS2/441.MOV", 65);
    filter.reset_history();
    const auto normal = filter.apply(street);
    filter.reset_history();
    const auto outside = filter.apply(street, cue::MovieKind::scenery);
    require(!filter.redraw_applied(), "Scenery acquired character texture");
    require(outside.width == street.width*6 && outside.seconds == street.seconds &&
            outside.rgba != normal.rgba, "Exterior movie missed the adaptive pass");
    filter.reset_history();
    require(filter.apply(street).rgba == normal.rgba, "Exterior filter survived a scene change");
    for (const char* name : {"MOVIES2/JQARTTH/JA0011.MOV", "MOVIES2/LQCRIME/LA0002.MOV",
                             "MOVIES2/HQHAND/HA0003.MOV", "MOVIES2/OPENSTMT/223.MOV"}) {
        const auto actor = frame_at(name, 12);
        filter.reset_history();
        const auto& image = filter.apply(actor);
        require(filter.redraw_applied() && image.width == actor.width*6, "Missing courtroom redraw");
    }

    // The movie starts 400 pixels into the courtroom. The same white
    // window is pale pink inside the movie, even when Looper moves.
    {
        const auto room = bitmap_frame(art, 6509, 6500);
        const auto frame = frame_at("MOVIES2/LQCRIME/LA0005.MOV", 125);
        filter.reset_history();
        const auto& restored = filter.apply(frame);
        auto display = restored;
        const auto* base = filter.before_character();
        require(filter.redraw_applied() && base, "Expected Looper's hair redraw");
        require(cue::SceneComposite{}.apply(room,400,0,frame,display,base),
                "Missing Looper backdrop");
        require(display.rgba[4*(120*display.width+12)+3]==0, "Movie tint survived on the window");
        std::size_t changed = 0;
        for (std::size_t i=0; i<display.rgba.size(); i+=4) {
            const auto* rgb = restored.rgba.data()+i;
            require(std::equal(rgb,rgb+3,display.rgba.data()+i), "Compositing altered restored RGB");
            if (std::equal(rgb,rgb+3,base->rgba.data()+i)) continue;
            require(display.rgba[i+3]==255, "Compositing faded Looper's redraw");
            ++changed;
        }
        require(changed>0, "No character detail to protect");
    }

    // At 8.2s the garment pass switches on over the spectator behind Ruby.
    // The already matched blouse should still come from the room. Keep
    // Ruby's tracked face opaque and the entire model output bit-exact.
    {
        const auto room = bitmap_frame(art,4041,4000);
        cue::SceneComposite composite;
        filter.reset_history();
        for (int t=117; t<=123; ++t) {
            const auto frame = frame_at("MOVIES2/RQARTTH/RA0041.MOV",t);
            const auto& restored = filter.apply(frame);
            auto display = restored;
            require(composite.apply(room,0,0,frame,display,filter.before_character()), "Missing Ruby room");
            if (t<122) continue;
            require(filter.redraw_applied()==(t==123), "Wrong character transition");
            int opacity = 0;
            for (int y=304*6; y<320*6; ++y) for (int x=224*6; x<240*6; ++x)
                opacity += display.rgba[4*(y*display.width+x)+3];
            require(opacity < 96*96*24, "Spectator's blouse flashed behind Ruby");
            const auto faces = cue::VideoFilter::subjects(frame,false);
            for (int y=0; y<display.height; ++y) for (int x=0; x<display.width; ++x) {
                const int p = 4*(y*display.width+x);
                require(std::equal(display.rgba.data()+p,display.rgba.data()+p+3,restored.rgba.data()+p),
                        "Matte changed character RGB");
                if (display.rgba[p+3]==255) continue;
                for (auto face : faces) if (face.spacing>0) {
                    const float dx = x+.5f-6*face.x, dy = y+.5f-6*face.y;
                    require(dx*dx+.65f*dy*dy>36*face.spacing*face.spacing, "Matte reached Ruby's face");
                }
            }
        }
    }

    // The room is visible right up to the moving profile. A wide feather
    // here used to leave a strip of bright stippling on the papers.
    {
        const auto room = bitmap_frame(art,6000,6000);
        cue::SceneComposite composite;
        filter.reset_history();
        for (int t=104; t<=110; ++t) {
            const auto frame = frame_at("MOVIES2/JQGUN/JT00010.MOV",t);
            auto display = filter.apply(frame);
            require(composite.apply(room,408,0,frame,display,filter.before_character()), "Missing James room");
            if (t!=110) continue;
            int opacity = 0;
            for (int y=174*6; y<186*6; ++y) for (int x=0; x<12*6; ++x)
                opacity += display.rgba[4*(y*display.width+x)+3];
            require(opacity<72*72*32, "Visible stippling on the papers beside James");
        }
    }

    // Let the background match settle. Simon's dark jacket resembles the
    // wood panel, and James's hair overlaps a shadow in the painting.
    constexpr struct {
        const char* movie;
        int frame, bitmap, palette, x, y;
        SDL_Rect detail;
    } shadows[] = {
        {"MOVIES2/SQGUN/SA0026.MOV",227,5026,5000,172,44,{144,181,76,84}},
        {"MOVIES2/JQGUN/JA0019C.MOV",74,6020,6000,164,48,{123,16,32,12}},
    };
    for (const auto& shot : shadows) {
        const auto room = bitmap_frame(art,shot.bitmap,shot.palette);
        cue::SceneComposite composite;
        filter.reset_history();
        for (int t=shot.frame-4; t<=shot.frame; ++t) {
            const auto frame = frame_at(shot.movie,t);
            auto display = filter.apply(frame);
            require(composite.apply(room,shot.x,shot.y,frame,display,filter.before_character()),
                    "Missing backdrop in a shadowed shot");
            if (t!=shot.frame) continue;
            require(filter.redraw_applied(), "Missing shadowed character detail");
            const auto& r = shot.detail;
            for (int y=6*r.y; y<6*(r.y+r.h); ++y) for (int x=6*r.x; x<6*(r.x+r.w); ++x)
                require(display.rgba[4*(y*display.width+x)+3]==255,
                        "A dark part of the room replaced the witness");
        }
    }

    // The question and the start of the response are the same exposure.
    // Changing the decoder must not cause a flash or a shift in the eyes.
    constexpr struct { int bitmap, palette; const char* movie; } shots[] = {
        {4002, 4000, "MOVIES2/RQGUN/RA0012.MOV"},
        {4012, 4000, "MOVIES2/RQARTTH/RA0042.MOV"},
        {4016, 4000, "MOVIES2/RQZACK/RA0070.MOV"},
        {4501, 4500, "MOVIES2/YQARTTH/YA0009.MOV"},
        {4514, 4500, "MOVIES2/YQGUN/YA0030.MOV"},
    };
    for (auto [id, palette, movie] : shots) {
        const auto poster = bitmap_frame(art, id, palette);
        const auto frame = frame_at(movie);
        require(frame.indexed && poster.rgba == frame.rgba, "Wrong courtroom poster or palette");
        cue::VideoFrame still;
        bool portrait = false;
        require(filter.restore_still(poster, still, portrait) && portrait && still.width == 6*frame.width,
                "Missing courtroom portrait");
        auto displayed = filter.apply(frame);
        require(displayed.rgba == still.rgba && filter.small_portrait_applied(),
                "Picture changed at the start of testimony");
        const auto room = bitmap_frame(art, palette == 4000 ? 4042 : 4545, palette);
        require(cue::SceneComposite{}.apply(room,140,52,poster,still,nullptr,true) &&
                cue::SceneComposite{}.apply(room,140,52,frame,displayed) && displayed.rgba==still.rgba,
                "Backdrop changed at the start of testimony");
    }

    const auto hayes = frame_at("MOVIES2/HQBRUISE/HA0001.MOV", 30);
    const auto& picture = filter.apply(hayes);
    require(picture.width == 6*hayes.width && filter.small_portrait_applied(), "Missing Hayes portrait");
    for (std::size_t p = 3; p < picture.rgba.size(); p += 4)
        require(picture.rgba[p] == 255, "Transparent Hayes testimony");

    // Frames 141-155 also match a person behind Ruby. Break both lookups
    // outside the shot's face regions to isolate the correction at her seat.
    auto group = frame_at("MOVIES2/RQARTTH/RT00021.MOV", 148);
    filter.reset_history();
    const auto tracked = filter.apply(group);
    require(!filter.redraw_applied(), "Ambiguous group shot received a redraw");
    require(filter.face_applied() && filter.small_portrait_applied() && tracked.width == 6*group.width,
            "Missing overlapping face tracks");
    group.rgba[4*((23*group.height/24)*group.width + group.width/32)] ^= 1;
    filter.reset_history();
    const auto& plain = filter.apply(group);
    require(plain.width == tracked.width && !filter.face_applied() && !filter.small_portrait_applied(),
            "Unexpected face on unrecognized testimony");
    int changed = 0;
    for (int y = 6*56; y < 6*75; ++y)
        for (int x = 6*226; x < 6*246; ++x) {
            const auto p = 4*(y*tracked.width+x);
            if (tracked.rgba[p+1] != plain.rgba[p+1]) ++changed;
        }
    require(changed > 100, "Small portrait jumped to the background");
}

void check_artwork()
{
    auto input = pattern(15, 13);
    for (std::size_t k=0; k<input.rgba.size(); ++k)
        input.rgba[k] = static_cast<std::uint8_t>((k*37+k/3)%256);
    const auto doc = cue::scale_art(input, cue::ArtKind::evidence);
    const auto overlay = cue::scale_art(input, cue::ArtKind::overlay);
    require(doc.width == 30 && doc.height == 26 && doc.rgba.size() == input.rgba.size()*4,
            "Wrong document size");
    for (int y=0; y<input.height; ++y) {
        for (int x=0; x<input.width; ++x) {
            const auto p = 4*(y*input.width+x);
            const auto q = 8*(2*y*input.width+x);
            const auto stride = doc.width*4;
            for (int c=0; c<4; ++c) {
                int sum = 0;
                for (int off : {0,4,stride,stride+4}) {
                    sum += doc.rgba[q+off+c];
                    require(overlay.rgba[q+off+3]==input.rgba[p+3], "Overlay alpha moved");
                }
                require(sum==input.rgba[p+c]*4, "Evidence is no longer reversible");
            }
        }
    }
    cue::VideoFrame ink{3,1,0,{0,0,0,0,255,255,255,255,0,0,0,0}};
    const auto glyph = cue::scale_art(ink, cue::ArtKind::glyph);
    for (int x=0; x<6; ++x) {
        require(glyph.rgba[x*4+3]==ink.rgba[(x/2)*4+3] && glyph.rgba[x*4]==255,
                "Vertical type stroke or transparent border changed");
    }
}
} // namespace

int main(int argc, char** argv) try
{
    const bool gpu = argc >= 2 && std::string_view(argv[1]) == "--gpu";
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    {
        check_artwork();
        check_scene_composite();
        cue::VideoFilter filter;
        cue::VideoFrame still;
        bool face = false;
        require(!filter.restore_still(pattern(9, 5), still, face), "Original mode processed a still");
        const auto input = pattern(31, 19);
        require(&filter.apply(input) == &input, "Original must pass through unchanged");
        filter.select(cue::VideoMode::soft);
        const auto soft = filter.apply(input);
        check(input, soft);
        const cue::VideoFrame pixel{1, 1, 0, {41, 77, 213, 255}};
        const auto& padded = filter.apply(pixel);
        for (int i = 0; i < 16; ++i) require(padded.rgba[i] == pixel.rgba[i%4], "Edge darkened");
        filter.select(cue::VideoMode::ai);
        if (gpu) {
            require(filter.mode() == cue::VideoMode::ai && !filter.face_unavailable(), "Smart Upscale initialization failed");
            const auto denoised = filter.apply(input);
            check(input, denoised);
            require(!filter.face_applied() && denoised.rgba != soft.rgba, "Invalid Smart Upscale output");
            const auto next = pattern(48, 32);
            check(next, filter.apply(next));
            require(filter.apply(input).rgba == denoised.rgba, "Changing dimensions left stale pixels");
            require(filter.mode() == cue::VideoMode::ai, "Unexpected AI fallback");
        } else {
            require(filter.ai_unavailable() && filter.mode() == cue::VideoMode::soft &&
                filter.apply(input).rgba == soft.rgba, "Missing software fallback");
        }
        filter.select(cue::VideoMode::remastered);
        if (gpu) {
            const auto fresh = filter.apply(input);
            require(filter.mode() == cue::VideoMode::remastered && !filter.remastered_unavailable(),
                    "Neural Restoration GPU initialization failed");
            check(input, fresh, 6);
            require(!filter.face_unavailable(), "Neural Restoration lost its face model");
            require(!filter.face_applied(), "Unindexed image received face detail");
            // Exercise both history buffers. Display-only detail must never
            // accumulate when the decoded picture is stationary.
            auto repeat = input;
            for (int i = 0; i < 6; ++i) {
                repeat.seconds += 1.0/15;
                require(filter.apply(repeat).rgba == fresh.rgba, "Stationary movie detail drifted");
            }
            auto translucent = pixel;
            translucent.rgba[3] = 105;
            const auto& small = filter.apply(translucent);
            require(small.width == 6 && small.height == 6, "Wrong refinement size at a single pixel");
            for (std::size_t i = 3; i < small.rgba.size(); i += 4) {
                require(small.rgba[i] == 105, "Detail processing changed alpha");
                require(small.rgba[i-2] == small.rgba[1], "Constant input acquired a subpixel pattern");
            }
            filter.select(cue::VideoMode::ai);
            require(!filter.face_unavailable() && !filter.face_applied(), "Stale Smart Upscale portrait state");
            filter.select(cue::VideoMode::remastered);
            require(filter.apply(input).rgba == fresh.rgba,
                    "Returning to Neural Restoration changed the preset");
            require(fresh.rgba != soft.rgba, "Neural Restoration silently used the software filter");
            auto previous = input;
            previous.seconds -= 1.0/15;
            for (std::size_t i = 0; i < previous.rgba.size(); i += 4)
                previous.rgba[i] += 12;
            filter.apply(previous);
            const auto consecutive = filter.apply(input);
            require(consecutive.rgba != fresh.rgba, "No temporal input on consecutive frames");
            filter.reset_history();
            const auto& held = filter.apply(previous);
            const auto pixels = held.rgba;
            const auto photo = pattern(39,27);
            require(filter.restore_still(photo,still,face) && !face, "Missing still network");
            check(photo,still,6);
            cue::VideoFrame title;
            require(filter.restore_still(photo,title,face,false), "Missing title reconstruction");
            check(photo,title);
            // For a plain linear stretch each middle sample would match the 2x image.
            int different = 0;
            for (int y = 0; y < title.height; ++y) {
                for (int x = 0; x < title.width; ++x) {
                    const int i = 4*(y*title.width+x)+1;
                    const int j = 4*((3*y+1)*still.width+3*x+1)+1;
                    if (still.rgba[j] != title.rgba[i]) ++different;
                }
            }
            require(different > title.width, "Missing learned subpixel correction");
            require(held.rgba==pixels && filter.apply(input).rgba==consecutive.rgba,
                    "Still restoration changed a held movie frame or its history");
            const auto art = still.rgba;
            require(filter.restore_still(input,still,face) && filter.restore_still(photo,still,face) &&
                    art==still.rgba, "Still image inherited a different scene");
            auto other_shot = previous;
            for (std::size_t i = 0; i < other_shot.rgba.size(); i += 4)
                for (int c = 0; c < 3; ++c) other_shot.rgba[i+c] += 32;
            filter.apply(other_shot);
            require(filter.apply(input).rgba == fresh.rgba, "A hard cut inherited the preceding shot");
            filter.apply(previous);
            filter.reset_history();
            require(filter.apply(input).rgba == fresh.rgba, "New movie inherited history");
            previous.seconds = 0;
            filter.apply(previous);
            require(filter.apply(input).rgba == fresh.rgba, "Skipped frames retained history");
            filter.apply(pattern(48,32));
            require(filter.apply(input).rgba == fresh.rgba, "Resize inherited history");
            filter.select(cue::VideoMode::ai);
            check(input, filter.apply(input));
            filter.select(cue::VideoMode::remastered);
            require(filter.apply(input).rgba == fresh.rgba, "Switching filters changed the input");
            check_reconstruction(filter);
            if (argc >= 3) {
                check_travel(filter, argv[2]);
                check_small_portrait(filter, argv[2]);
            }
            if (argc >= 4) check_testimony(filter, argv[3]);
        } else {
            require(filter.remastered_unavailable() && filter.mode() == cue::VideoMode::soft &&
                filter.apply(input).rgba == soft.rgba, "Missing Neural Restoration software fallback");
        }
        filter.select(cue::VideoMode::original);
        require(filter.apply(input).rgba == pattern(31, 19).rgba, "Filter modified source");
    }
    SDL_Quit();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
