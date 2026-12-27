// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "video_filter.hpp"

#include <SDL3/SDL.h>

#include <list>
#include <string>

namespace cue {

enum class ArtKind { scene, title, overlay, evidence, control, glyph };
using ArtTexture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

// Logical dimensions always come from the original. Only a drawing operation
// may substitute a higher resolution texture, never hit testing or scrolling.
class Artwork {
public:
    Artwork() = default;
    Artwork(ArtTexture texture, VideoFrame source, ArtKind kind)
        : original_(std::move(texture)), source_(std::move(source)), kind_(kind) {}
    SDL_Texture* get() const { return original_.get(); }
    const VideoFrame& source() const { return source_; }
    SDL_Texture* operator->() const { return get(); }
    SDL_Texture& operator*() const { return *get(); }
    explicit operator bool() const { return bool(original_); }
    void reset() { *this = {}; }

private:
    friend class ArtRenderer;
    ArtTexture original_{nullptr, SDL_DestroyTexture};
    VideoFrame source_;
    ArtKind kind_ = ArtKind::scene;
    mutable std::string digest_;
};

struct ArtStats {
    std::size_t hits = 0, builds = 0, neural = 0, portraits = 0, fallback = 0, bytes = 0, evictions = 0;
    double peak_ms = 0;
};

class ArtRenderer {
public:
    ArtRenderer(SDL_Renderer* renderer, VideoFilter& filter) : renderer_(renderer), filter_(filter) {}
    SDL_Texture* texture(const Artwork& art, const Artwork* backdrop = nullptr, SDL_Point offset = {});
    bool draw(const Artwork& art, const SDL_FRect* source, const SDL_FRect& dest);
    void clear();
    const ArtStats& stats() const { return stats_; }
    // A 640x320 backdrop costs 28 MiB at 6x. Keep the witness and the
    // question cutaway together so returning does not rebuild both layers.
    static constexpr std::size_t budget = 96 * 1024 * 1024;

private:
    struct Entry {
        std::string digest;
        int width, height;
        ArtKind kind;
        std::size_t size;
        ArtTexture texture;
    };
    SDL_Renderer* renderer_;
    VideoFilter& filter_;
    std::list<Entry> cache_;
    ArtStats stats_;
    bool disabled_ = false;
};

// Control lettering and evidence rely solely on the original samples.
VideoFrame scale_art(const VideoFrame& input, ArtKind kind);

} // namespace cue
