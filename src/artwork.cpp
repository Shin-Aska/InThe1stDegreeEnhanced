// SPDX-License-Identifier: GPL-3.0-only
#include "artwork.hpp"
#include "scene_composite.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace cue {
namespace {

void check(bool ok)
{
    if (!ok) throw std::runtime_error(SDL_GetError());
}

bool same(const std::uint8_t* a, const std::uint8_t* b)
{
    return std::memcmp(a, b, 4) == 0;
}

// Round an inside or outside corner only when the two neighbors agree.
// Blend in premultiplied color so a transparent texel cannot darken ink.
void corner(std::uint8_t* dst, const std::uint8_t* p, const std::uint8_t* q, bool glyph)
{
    const int weight = glyph ? 88 : 72;
    const int a = (256-weight)*p[3], b = weight*q[3];
    dst[3] = static_cast<std::uint8_t>((a+b+128)/256);
    for (int c = 0; c < 3; ++c)
        dst[c] = glyph ? 255 : a+b ? static_cast<std::uint8_t>((a*p[c]+b*q[c]+(a+b)/2)/(a+b)) : 0;
}

// A symmetric reconstruction keeps the exact mean of every 2x2 block.
// The original sample is recoverable even for tiny print and handwriting.
void evidence(std::uint8_t* row, int pitch, const std::uint8_t* p,
              const std::uint8_t* l, const std::uint8_t* r, const std::uint8_t* t, const std::uint8_t* b)
{
    for (int c = 0; c < 4; ++c) {
        const int original = p[c];
        const int room = std::min(original, 255-original);
        const int dx = r[c]-l[c], dy = b[c]-t[c];
        const int d0 = std::clamp((dx+dy)/8, -room, room);
        const int d1 = std::clamp((dx-dy)/8, -room, room);
        row[c] = static_cast<std::uint8_t>(original-d0);
        row[4+c] = static_cast<std::uint8_t>(original+d1);
        row[pitch+c] = static_cast<std::uint8_t>(original-d1);
        row[pitch+4+c] = static_cast<std::uint8_t>(original+d0);
    }
}

} // namespace

VideoFrame scale_art(const VideoFrame& input, ArtKind kind)
{
    const int w = input.width, h = input.height;
    VideoFrame output{2*w, 2*h, 0, {}};
    output.rgba.resize(std::size_t(w)*h*16);
    const int pitch = 8*w;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto* p = input.rgba.data()+4*(y*w+x);
            const auto* l = x ? p-4 : p;
            const auto* r = x+1<w ? p+4 : p;
            const auto* t = y ? p-4*w : p;
            const auto* b = y+1<h ? p+4*w : p;
            auto* row = output.rgba.data()+2*y*pitch+8*x;
            if (kind == ArtKind::evidence || kind == ArtKind::scene || kind == ArtKind::title) {
                evidence(row, pitch, p, l, r, t, b);
                continue;
            }
            if (kind == ArtKind::overlay) {
                // Preserve the exact keyed mask. Extend border colors under
                // transparent pixels for linear filtering at fractional scales.
                const auto* rgb = p;
                if (!p[3]) {
                    for (auto* neighbor : {l,r,t,b})
                        if (neighbor[3]) { rgb = neighbor; break; }
                }
                for (int offset : {0,4,pitch,pitch+4}) {
                    std::memcpy(row+offset, rgb, 3);
                    row[offset+3] = p[3];
                }
                continue;
            }
            const bool round = !same(t,b) && !same(l,r);
            const bool ink = kind == ArtKind::glyph;
            corner(row, p, round && same(t,l) ? t : p, ink);
            corner(row+4, p, round && same(t,r) ? t : p, ink);
            corner(row+pitch, p, round && same(b,l) ? b : p, ink);
            corner(row+pitch+4, p, round && same(b,r) ? b : p, ink);
        }
    }
    return output;
}

void ArtRenderer::clear()
{
    cache_.clear();
    stats_.bytes = 0;
    disabled_ = false;
}

SDL_Texture* ArtRenderer::texture(const Artwork& art, const Artwork* backdrop, SDL_Point offset)
{
    if (filter_.mode()!=VideoMode::remastered || disabled_ || !art) return art.get();
    const auto& input = art.source_;
    const int w = input.width, h = input.height;
    if (w<=0 || h<=0 || w>4096 || h>2048 || w*h>1024*1024 ||
        input.rgba.size()!=std::size_t(w)*h*4) return art.get();
    const bool photo = art.kind_==ArtKind::scene || art.kind_==ArtKind::title;
    const auto begin = SDL_GetTicksNS();
    try {
        // Include the actual decoded palette colors and alpha in the key.
        // A resource ID by itself can occur on both discs or in two palettes.
        const auto digest = [](const Artwork& layer) -> const std::string& {
            if (!layer.digest_.empty()) return layer.digest_;
            Sha256 hash;
            hash.update(std::as_bytes(std::span(layer.source_.rgba)));
            return layer.digest_ = hash.hex_digest();
        };
        // A poster can be reused by itself or over different rooms. Keep
        // the cached matte specific to the exact pairing and placement.
        const bool pair = backdrop && *backdrop && backdrop->kind_==ArtKind::scene && art.kind_==ArtKind::scene;
        const auto& original = digest(art);
        std::string paired;
        if (pair)
            paired = original + digest(*backdrop) + "/" + std::to_string(backdrop->source_.width) +
                     "/" + std::to_string(offset.x) + "/" + std::to_string(offset.y);
        const auto& key = pair ? paired : original;
        const auto hit = std::find_if(cache_.begin(), cache_.end(), [&](const Entry& e) {
            return e.width==w && e.height==h && e.kind==art.kind_ && e.digest==key;
        });
        if (hit!=cache_.end()) {
            ++stats_.hits;
            cache_.splice(cache_.begin(), cache_, hit);
            return cache_.front().texture.get();
        }

        VideoFrame result;
        bool portrait = false;
        const VideoFrame* before_detail = nullptr;
        // Keep titles on the 2x grid shared with the protected lettering.
        if (photo && filter_.restore_still(input, result, portrait, art.kind_==ArtKind::scene, &before_detail)) {
            if (pair)
                SceneComposite{}.apply(backdrop->source_, offset.x, offset.y, input, result, before_detail, true);
            // The English title's bottom 13 rows contain the small copyright
            // line. Reconstruct those exact samples like a printed document.
            if (art.kind_==ArtKind::title && w==456 && h==196) {
                const auto exact = scale_art(input, ArtKind::evidence);
                const auto bytes = std::size_t(w)*16*13;
                std::copy_n(exact.rgba.end()-bytes, bytes, result.rgba.end()-bytes);
            }
            ++stats_.neural;
            if (portrait) ++stats_.portraits;
        } else {
            if (photo) ++stats_.fallback;
            result = scale_art(input, art.kind_);
        }
        const auto size = result.rgba.size();
        while (!cache_.empty() && (stats_.bytes+size > budget || cache_.size()>=128)) {
            stats_.bytes -= cache_.back().size;
            cache_.pop_back();
            ++stats_.evictions;
        }
        ArtTexture texture(SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                             result.width, result.height), SDL_DestroyTexture);
        check(texture && SDL_UpdateTexture(texture.get(), nullptr, result.rgba.data(), result.width*4));
        check(SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND));
        check(SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_LINEAR));
        cache_.push_front({key,w,h,art.kind_,size,std::move(texture)});
        stats_.bytes += size;
        ++stats_.builds;
        stats_.peak_ms = std::max(stats_.peak_ms, double(SDL_GetTicksNS()-begin)/1e6);
        return cache_.front().texture.get();
    } catch (const std::exception& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using original artwork: %s", error.what());
        clear();
        disabled_ = true;
        ++stats_.fallback;
        return art.get();
    }
}

bool ArtRenderer::draw(const Artwork& art, const SDL_FRect* source, const SDL_FRect& dest)
{
    auto* image = texture(art);
    if (!source || image == art.get()) return SDL_RenderTexture(renderer_, image, source, &dest);
    const float scale = float(image->w) / art->w;
    const SDL_FRect scaled{scale*source->x,scale*source->y,scale*source->w,scale*source->h};
    return SDL_RenderTexture(renderer_, image, &scaled, &dest);
}

} // namespace cue
