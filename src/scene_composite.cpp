// SPDX-License-Identifier: GPL-3.0-only
#include "scene_composite.hpp"
#include "video_filter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cue {
namespace {

bool valid(const VideoFrame& image)
{
    return image.width > 0 && image.height > 0 && image.width <= 4096 && image.height <= 4096 &&
           image.rgba.size() == std::size_t(image.width)*image.height*4;
}

// Average over the disc's 2x2 colour blocks. An individual palette dot is
// a poor predictor of whether two encodings depict the same surface.
std::array<int, 3> color(const VideoFrame& image, int x, int y)
{
    const auto* p = image.rgba.data()+4*(y*image.width+x);
    const auto* q = p+4*image.width;
    std::array<int, 3> mean;
    for (int c=0; c<3; ++c) mean[c] = (p[c]+p[c+4]+q[c]+q[c+4]+2)/4;
    return mean;
}

int difference(const std::array<int, 3>& a, const std::array<int, 3>& b)
{
    const int red = std::abs(a[0]-b[0]), green = std::abs(a[1]-b[1]), blue = std::abs(a[2]-b[2]);
    return std::max({red, green, blue, (red+green+blue)/2});
}

constexpr int block = 12; // 2 source pixels at 6x
constexpr int ramp_step = 24;
bool character_detail(const VideoFrame& display, const VideoFrame& base, int x, int y)
{
    for (int j=0; j<block; ++j) {
        const auto i = 4*((block*y+j)*display.width+block*x);
        if (std::memcmp(display.rgba.data()+i,base.rgba.data()+i,4*block)) return true;
    }
    return false;
}

} // namespace

void SceneComposite::reset()
{
    time_ = -1;
    history_.clear();
}

bool SceneComposite::apply(const VideoFrame& bg, int x, int y, const VideoFrame& src,
                           VideoFrame& display, const VideoFrame* base, bool still)
{
    if (!valid(src) || !valid(bg) || !valid(display) || src.width<8 || src.height<8 ||
        src.width%2 || src.height%2 || x<0 || y<0 || x>=bg.width || y>=bg.height ||
        display.width!=6*src.width || display.height!=6*src.height ||
        (base && (!valid(*base) || base->width!=display.width || base->height!=display.height))) {
        reset();
        return false;
    }
    // Only edges adjoining more of the room can seed a match. Some original
    // apertures extend a row past the canvas. Never sample outside the still.
    const bool left = x>0, right = x+src.width<bg.width;
    const bool top = y>0, bottom = y+src.height<bg.height;
    if (!left && !right && !top && !bottom) { reset(); return false; }
    bool consecutive = !still && time_>=0 && src.seconds>time_ && src.seconds-time_<.1 &&
        cols_==src.width/2 && rows_==src.height/2 && x==x_ && y==y_;
    cols_ = src.width/2;
    rows_ = src.height/2;
    x_ = x;
    y_ = y;
    time_ = still ? -1 : src.seconds;
    cells_.resize(cols_*rows_);
    history_.resize(cells_.size());
    const auto faces = VideoFilter::subjects(src,still);
    const bool tracked = std::ranges::any_of(faces, [](auto f){return f.spacing>0;});
    int changed = 0;
    for (int j=0; j<rows_; ++j) {
        for (int i=0; i<cols_; ++i) {
            const int pos = j*cols_+i;
            auto& cell = cells_[pos];
            cell = {255,0,0,0,0};
            const int u = 2*i, v = 2*j;
            if (x+u+1>=bg.width || y+v+1>=bg.height) continue;
            const auto curr = color(src,u,v);
            auto& past = history_[pos];
            cell.motion = consecutive ? difference(curr,past.color) : 0;
            changed += cell.motion>=24;
            past.color = curr;
            const auto room = color(bg,x+u,y+v);
            cell.peak = std::max({room[0],room[1],room[2]});
            cell.error = difference(curr,room);
            if (cell.error>=34) continue;
            for (const auto& face : faces) {
                if (face.spacing<=0) continue;
                // Include blocks touching the ellipse, even at their corners.
                const float dx = std::max(0.f,std::abs(u+1-face.x)-1);
                const float dy = std::max(0.f,std::abs(v+1-face.y)-1);
                if (dx*dx + .65f*dy*dy <= face.spacing*face.spacing) cell.error = 255;
                // In shadow the crown can match the painting behind it.
                // Keep a dark patch immediately above the eyes with the head.
                if (cell.peak<104 && v<face.y) {
                    const float crown = v+1-face.y+1.35f*face.spacing;
                    if (dx*dx + .5f*crown*crown <= face.spacing*face.spacing) cell.error = 255;
                }
            }
        }
    }
    // A movie can cut to a new shot with no time discontinuity.
    if (changed>cols_*rows_/2) consecutive = false;

    int seeds = 0;
    for (int j=0; j<rows_; ++j) {
        const auto* row = cells_.data()+j*cols_;
        const auto* above = j ? row-cols_ : row;
        const auto* below = j+1<rows_ ? row+cols_ : row;
        for (int i=0; i<cols_; ++i) {
            const int pos = j*cols_+i;
            auto& cell = cells_[pos];
            auto& past = history_[pos];
            if (!consecutive) {
                cell.motion = 0;
                past.matches = 0;
            }
            if (cell.error>=34 || cell.motion>=24) {
                past.matches = 0;
                continue;
            }
            // Estimate spatial support separately from motion. A changed
            // codeword must not switch off the whole background behind it.
            int error = 0, patch = 0;
            for (int k : {std::max(0,i-1), i, std::min(cols_-1,i+1)}) {
                error += std::min(48,above[k].error) + std::min(48,row[k].error) + std::min(48,below[k].error);
                patch += above[k].error + row[k].error + below[k].error;
            }
            // A tracked shoulder or hair region can extend into the set.
            // Only a consistently matching patch can outvote that estimate.
            // Faces, moving subjects and uncertain detail stay movie-only.
            if (cell.error<=24 && patch<=15*9 && cell.motion<=8)
                past.matches = std::min(4,past.matches+1);
            else if (cell.error>26 || patch>17*9 || cell.motion>10)
                past.matches = 0;
            if (base && (!tracked || past.matches<4) && character_detail(display,*base,i,j)) continue;
            const int weight = std::min({255, (34-cell.error)*32, (24*9-error)*5});
            if (weight<=0) continue;
            cell.weight = weight;
            if (((left && !i) || (right && i==cols_-1) || (top && !j) || (bottom && j==rows_-1)) &&
                weight>=200) {
                cell.reach = weight;
                ++seeds;
            }
        }
    }
    if (seeds<4) { reset(); return false; }
    feather(left,right,top,bottom);
    bool active = false;
    for (std::size_t k=0; k<cells_.size(); ++k) {
        auto& cell = cells_[k];
        auto& past = history_[k];
        // Only smooth the matte. Never carry a rendered colour across frames.
        // Reject new foreground immediately, then reveal the room gradually.
        if (consecutive && cell.reach) {
            cell.weight = std::clamp(cell.weight, past.weight-ramp_step, past.weight+ramp_step);
        }
        past.weight = cell.weight;
        active |= cell.weight>0;
    }
    if (!active) return false;
    write_alpha(display);
    return true;
}

// Require a continuous path to an exposed edge. A patch inside a coat or a
// face cannot punch a hole just because it happens to match the wall colour.
// Sweep from both directions and feather *inside* the matched background.
void SceneComposite::feather(bool left, bool right, bool top, bool bottom)
{
    auto sweep = [&](int dir, bool spread) {
        for (int j=0; j<rows_; ++j) {
            for (int i=0; i<cols_; ++i) {
                int k = j*cols_+i;
                if (dir<0) k = int(cells_.size())-1-k;
                auto& cell = cells_[k];
                if (spread) {
                    int reach = cell.reach;
                    if (i) reach = std::max(reach,cells_[k-dir].reach);
                    if (j) reach = std::max(reach,cells_[k-dir*cols_].reach);
                    cell.reach = std::min(cell.weight,reach);
                } else {
                    if (i) cell.weight = std::min(cell.weight,cells_[k-dir].weight+42);
                    if (j) cell.weight = std::min(cell.weight,cells_[k-dir*cols_].weight+42);
                }
            }
        }
    };
    sweep(1,true);
    sweep(-1,true);
    for (auto& cell:cells_) cell.weight = cell.reach;
    sweep(1,false);
    sweep(-1,false);
    // Keep an interior in tiny courtroom insets. Two normal six-block
    // transitions can already span the entire width of a distant witness.
    const int band = std::clamp(std::min(cols_,rows_)-12,0,12);
    constexpr int shadow_depth = 22; // 44 source pixels from an exposed edge
    for (int j=0; j<rows_; ++j) for (int i=0; i<cols_; ++i) {
        auto& cell = cells_[j*cols_+i];
        // At an exposed edge even a narrow strip of movie grain makes the
        // aperture visible. Shorten the ramp on the matched side of the join.
        const int edge = std::min({left?i:shadow_depth, right?cols_-1-i:shadow_depth,
                                   top?j:shadow_depth, bottom?rows_-1-j:shadow_depth});
        const int boost = std::max(0,band-edge);
        // Deep shadows can match a dark sleeve even when the two surfaces
        // are unrelated. Use the fixed room brightness to taper the blend
        // away from the join without following noise in the moving image.
        const int limit = std::clamp(std::max((cell.peak-64)*8,(shadow_depth-edge)*32),0,255);
        if (!limit) cell.reach = 0;
        const int a = std::clamp((cell.weight-48+4*boost)*255/(207-9*boost),0,limit);
        cell.weight = (a*a*(765-2*a)+32512)/65025;
    }
}

// Interpolate between block centres. SDL blends the movie over the cached
// high-resolution still at its existing coordinates, without a GPU readback.
void SceneComposite::write_alpha(VideoFrame& display)
{
    line_.resize(cols_+2);
    for (int y=0; y<display.height; ++y) {
        const int v = y+block/2;
        const auto* top = cells_.data()+std::max(0,v/block-1)*cols_;
        const auto* bottom = cells_.data()+std::min(rows_-1,v/block)*cols_;
        for (int i=0; i<cols_; ++i)
            line_[i+1] = top[i].weight*(block-v%block)+bottom[i].weight*(v%block);
        line_.front() = line_[1];
        line_.back() = line_[cols_];
        auto* row = display.rgba.data()+4*y*display.width;
        const auto* cells = cells_.data()+(y/block)*cols_;
        for (int i=0; i<=cols_; ++i) {
            const int a = line_[i], b = line_[i+1];
            if (!(a|b)) continue;
            const int start = i*block-block/2;
            // Interpolation must not leak into a rejected block or bypass
            // the ramp when a newly uncovered block has bright neighbors.
            const auto half = [&](int col, int first) {
                if (!cells[col].reach) return;
                const int limit = cells[col].weight+ramp_step;
                for (int j=first; j<first+block/2; ++j) {
                    const int amount = (a*(block-j)+b*j+block*block/2)/(block*block);
                    row[4*(start+j)+3] = static_cast<std::uint8_t>(255-std::min(amount,limit));
                }
            };
            if (i) half(i-1,0);
            if (i<cols_) half(i,block/2);
        }
    }
}

} // namespace cue
