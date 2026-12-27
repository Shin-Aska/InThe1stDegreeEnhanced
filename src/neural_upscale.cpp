// SPDX-License-Identifier: GPL-3.0-only
#include "video_filter.hpp"
#include "graphics_device.hpp"

#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace cue {
namespace {

// Work in a private, never-shown GL context. The game's renderer may be
// Direct3D, OpenGL or software. Restore its context even on setup failure.
struct RestoreContext {
    SDL_Window* window = SDL_GL_GetCurrentWindow();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    ~RestoreContext()
    {
        if (SDL_GL_GetCurrentContext() != context) SDL_GL_MakeCurrent(window, context);
    }
};

template<class T>
T load(const char* name)
{
    auto address = SDL_GL_GetProcAddress(name);
    if (!address) throw std::runtime_error(std::string("Missing OpenGL function ") + name);
    return reinterpret_cast<T>(address);
}

// The final pass samples the guide, anchor, disc and nine RGBA output planes.
using Bank = std::array<const char*, 12>;
struct Layer {
    const char* output;
    Bank inputs;
    const char* shader;
};

// The student predicts one RGB residual per 2x subpixel. All convolutions
// operate at the source resolution, using four features per RGBA texture.
#include "remaster_weights.inc"
#include "still_weights.inc"
#include "scenery_weights.inc"
#include "travel_weights.inc"
#include "scenery.inc"
#include "resolution_weights.inc"
#include "detail_weights.inc"
#include "portrait_detail_weights.inc"
#include "reconstruction_weights.inc"
#include "portrait_tone.inc"
static_assert(std::size(portrait_tone) == 17);
static_assert(std::size(reconstruction_weights) == 9*(4*16 + 3*16*16 + 16*4) + 4*16 + 4);
static_assert(std::size(detail_weights) == 9*(4*12 + 2*12*12 + 12*4) + 3*12 + 4);
static_assert(std::size(portrait_detail_weights) == 9*(8*16 + 2*16*16 + 16*4) + 3*16 + 4);
static_assert(std::size(still_weights) == 24324);
static_assert(std::size(scenery_weights) == std::size(still_weights));
static_assert(std::size(travel_weights) == 9*(8*24 + 6*24*24 + 24*12) + 7*24 + 12);
static_assert(std::is_sorted(std::begin(scenery_stills), std::end(scenery_stills)));
static_assert(std::size(resolution_weights) == 9*(8*24 + 6*24*24 + 24*36) + 7*24 + 36);
constexpr int features = remaster_channels;
static_assert(features == 16 || features == 24);
constexpr int groups = features/4;
static_assert(std::size(remaster_weights) == 9*(4*features + 4*features*features + 12*features) +
                                                5*features + 12);

// Keep the palette indices' original RGB pattern intact until this pass.
// The still model uses local luminance variation in place of movie motion.
constexpr Layer still_input{"features", {"source"}, R"glsl(
    vec4 hook() {
        vec3 rgb = source_texOff(ivec2(0)).rgb;
        float mean = 0.0;
        for (int j=-1; j<=1; ++j)
            for (int i=-1; i<=1; ++i)
                mean += luma(source_texOff(ivec2(i,j)).rgb) / 9.0;
        return vec4((rgb * 255.0 - 128.0) / 32.0, (luma(rgb)-mean)*(255.0/32.0));
    })glsl"};

// Limit the correction to the local color range. In particular a solid
// patch stays exactly solid regardless of the model's subpixel biases.
constexpr Layer still_reconstruct{"result", {"source","redPlane","greenPlane","bluePlane"}, R"glsl(
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int i = 2 * (p.y & 1) + (p.x & 1);
        vec3 delta = vec3(texelFetch(redPlane, p/2, 0)[i], texelFetch(greenPlane, p/2, 0)[i],
                          texelFetch(bluePlane, p/2, 0)[i]) * (32.0 / 255.0);
        vec3 lo = vec3(1), hi = vec3(0);
        for (int j=-1; j<=1; ++j) {
            for (int k=-1; k<=1; ++k) {
                ivec2 q = clamp(p/2+ivec2(k,j), ivec2(0), textureSize(source,0)-1);
                vec3 rgb = texelFetch(source,q,0).rgb;
                lo = min(lo, rgb);
                hi = max(hi, rgb);
            }
        }
        vec4 original = texture(source,uv);
        return vec4(clamp(original.rgb + clamp(delta,-0.16,0.16), lo, hi), original.a);
    })glsl"};

constexpr Layer temporal_input{"features", {"source", "previous"}, R"glsl(
    vec4 hook() {
        vec3 rgb = source_texOff(vec2(0)).rgb;
        vec3 delta = (previous_texOff(vec2(0)).rgb - rgb) * (255.0 / 32.0);
        float diff = dot(delta, vec3(1.0, 2.0, 1.0)) / (1.0 + 1.6 * dot(delta,delta));
        return vec4((rgb * 255.0 - 128.0) / 32.0, diff);
    })glsl"};

constexpr Layer reconstruct{"result", {"source", "redPlane", "greenPlane", "bluePlane"}, R"glsl(
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int index = 2 * (p.y & 1) + (p.x & 1);
        vec3 delta = vec3(texelFetch(redPlane, p/2, 0)[index],
                          texelFetch(greenPlane, p/2, 0)[index],
                          texelFetch(bluePlane, p/2, 0)[index]);
        vec4 pixel = texture(source, uv);
        return vec4(pixel.rgb + delta * (32.0 / 255.0), pixel.a);
    })glsl"};

// Work on the disc grid. At each texel center, linear sampling of the 2x
// guide averages its four subpixels. The original supplies a fixed reference
// for the 2x portrait and motion corrections, as it did during training.
constexpr Layer resolution_anchor{"anchor", {"source","guide"}, R"glsl(
    uniform bool travel;

    // On broad gradients the original 4x4 codebook cells are still visible
    // even at low weight. Estimate the anchor from the travel guide alone.
    // Drop dissimilar samples and protect thin lines at their own scale.
    vec4 travelAnchor(vec3 center) {
        vec2 stepUV = 3.25 / vec2(textureSize(guide,0));
        vec3 sum = vec3(0.0);
        float total = 1.0, span = 0.0;
        for (int j=-2; j<=2; ++j) {
            for (int i=-2; i<=2; ++i) {
                if (i == 0 && j == 0) continue;
                vec3 d = texture(guide,uv+vec2(i,j)*stepUV).rgb - center;
                float r = dot(d,d) * 154.0;
                float w = 1.0 / ((1.0 + r*r)*(1.0+0.12*float(i*i+j*j)));
                sum += w*d;
                total += w;
                if (abs(i)<=1 && abs(j)<=1) span = max(span,abs(luma(d)));
            }
        }
        float edge = smoothstep(0.025,0.095,span);
        return vec4(center + mix(0.86,0.05,edge)*sum/total, edge);
    }

    vec4 hook() {
        vec3 a = source_texOff(ivec2(0)).rgb;
        vec3 b = texture(guide,uv).rgb;
        if (travel) return travelAnchor(b);
        vec3 dx = abs(source_texOff(ivec2(-1,0)).rgb - a) + abs(source_texOff(ivec2(1,0)).rgb - a);
        vec3 dy = abs(source_texOff(ivec2(0,-1)).rgb - a) + abs(source_texOff(ivec2(0,1)).rgb - a);
        float contrast = smoothstep(0.0, 9.0, luma(dx+dy)*255.0);
        return vec4(mix(a, b, 0.79), contrast);
    })glsl"};

constexpr Layer resolution_input{"features", {"source"}, R"glsl(
    float Y(ivec2 d) { return luma(source_texOff(d).rgb); }
    vec4 hook() {
        vec4 adjacent = vec4(Y(ivec2(-1,0)), Y(ivec2(1,0)), Y(ivec2(0,-1)), Y(ivec2(0,1)));
        return (Y(ivec2(0)) - adjacent) * (255.0/32.0);
    })glsl"};

// Keep the original Cinepak grid intact for the travel model. Four luma
// gradients are supplied by resolution_input. The other features describe
// RGB contrast over two pixels and whether the 2x2 cell contains detail.
constexpr Layer travel_input{"detail", {"source"}, R"glsl(
    vec4 hook() {
        vec3 c = source_texOff(ivec2(0)).rgb;
        vec3 avg = 0.25 * (source_texOff(ivec2(-2,0)).rgb + source_texOff(ivec2(2,0)).rgb
                         + source_texOff(ivec2(0,-2)).rgb + source_texOff(ivec2(0,2)).rgb);
        ivec2 d = ivec2(1) - 2 * (ivec2(gl_FragCoord.xy) & 1);
        bool fine = c != source_texOff(ivec2(d.x,0)).rgb || c != source_texOff(ivec2(0,d.y)).rgb
                 || c != source_texOff(d).rgb;
        return vec4((c-avg)*(255.0/32.0), float(fine));
    })glsl"};

constexpr Layer resolution_guide{"detail", {"guide","features"}, R"glsl(
    float Y(ivec2 p) { return luma(texelFetch(guide, p, 0).rgb); }
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy) * 2;
        vec4 fine = vec4(Y(p), Y(p+ivec2(1,0)), Y(p+ivec2(0,1)), Y(p+ivec2(1,1)));
        vec4 d = abs(features_texOff(ivec2(0))) * 32.0;
        float rangeY = max(max(d.x,d.y),max(d.z,d.w));
        // Suppress the repeating 2x pattern on nearly uniform surfaces.
        return (fine - dot(fine,vec4(0.25))) * (255.0/32.0)
             * smoothstep(0.5, 6.5, rangeY);
    })glsl"};

// Nine RGBA planes contain the 36 row-major brightness offsets. Keep color
// and opacity on the existing interpolated 2x path.
constexpr Layer resolution_output{"result", {"source","guide","disc","p0","p1","p2","p3","p4","p5","p6","p7","p8"}, R"glsl(
    uniform bool artwork;
    uniform bool scenery;

    // Measure contrast in the undithered guide. Raw palette dots alone
    // must not trigger detail on walls, faces or the studio floor.
    vec3 paletteFinish(vec3 center, float estimate, vec3 anchor) {
        vec2 stepUV = 1.85 / vec2(textureSize(guide,0));
        vec3 sum = vec3(0.0);
        float total = 1.0, span = 0.0;
        for (int j=-1; j<=1; ++j) {
            for (int i=-1; i<=1; ++i) {
                if (i == 0 && j == 0) continue;
                vec3 diff = texture(guide,uv+vec2(i,j)*stepUV).rgb - center;
                float r = dot(diff,diff) * 148.0;
                float w = 1.0 / (1.0 + r*r);
                sum += w*diff;
                total += w;
                span = max(span,abs(luma(diff)));
            }
        }
        // Average similar colors on flat areas and allow at most 7.4
        // brightness levels of the 6x prediction at a supported edge.
        float edge = smoothstep(0.025,0.15,span);
        vec3 smoothRGB = center + (0.90-0.64*edge)*sum/total;
        float delta = clamp(estimate-luma(center),-0.072,0.072);
        vec3 result = smoothRGB + delta*(0.40*edge);
        if (!scenery) return result;

        // Compare on the disc grid. Blending raw pixels directly into the
        // final picture would blur the new subpixel edges. Correct displaced
        // strokes mostly in luma, leaving palette dots out of flat areas.
        vec3 residual = texture(disc,uv).rgb - anchor;
        float support = smoothstep(0.020,0.105,span);
        float fine = luma(center - anchor);
        float detail = fine * inversesqrt(1.0+144.0*fine*fine);
        vec3 correction = mix(vec3(luma(residual)),residual,0.22);
        return result + support * (0.82*correction + 0.45*detail - 0.18*sum/total);
    }
    vec4 offsets(ivec2 p, int index) {
        if (index == 0) return texelFetch(p0,p,0);
        if (index == 1) return texelFetch(p1,p,0);
        if (index == 2) return texelFetch(p2,p,0);
        if (index == 3) return texelFetch(p3,p,0);
        if (index == 4) return texelFetch(p4,p,0);
        if (index == 5) return texelFetch(p5,p,0);
        if (index == 6) return texelFetch(p6,p,0);
        if (index == 7) return texelFetch(p7,p,0);
        return texelFetch(p8,p,0);
    }
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int phase = 6*(p.y%6) + p.x%6;
        float delta = offsets(p/6,phase/4)[phase%4];
        vec4 anchor = texture(source,uv);
        vec4 base = texture(guide,uv);
        float y = luma(anchor.rgb) + clamp(delta,-2.0,2.0) * (32.0/255.0);
        if (artwork) return vec4(paletteFinish(base.rgb, y, anchor.rgb), base.a);
        // A uniform source should not inherit the 2x guide's color pattern.
        base.rgb = mix(anchor.rgb, base.rgb, anchor.a);
        // Limit extreme changes near highlights and silhouettes smoothly.
        float change = y - luma(base.rgb);
        vec3 rgb = base.rgb + change * inversesqrt(1.0 + 25.0*change*change);
        if (scenery) {
            // A moving Cinepak shot needs less anchoring than a photograph.
            // Avoid copying the 2x2 codec grid into the restored picture.
            vec2 d = 2.0 / vec2(textureSize(guide,0));
            float dx = luma(texture(guide,uv+vec2(d.x,0)).rgb - texture(guide,uv-vec2(d.x,0)).rgb);
            float dy = luma(texture(guide,uv+vec2(0,d.y)).rgb - texture(guide,uv-vec2(0,d.y)).rgb);
            float edge = smoothstep(0.055,0.27,length(vec2(dx,dy)));
            float fine = luma(base.rgb - anchor.rgb);
            rgb += edge * (0.6*luma(texture(disc,uv).rgb - anchor.rgb) + 0.35*clamp(fine,-0.05,0.05));
        }
        return vec4(rgb, base.a);
    })glsl"};

// Blend only similar regions. Motion and newly uncovered edges decay
// rapidly in both the local and per-pixel confidence terms.
constexpr Layer stabilize{"settled", {"result", "history"}, R"glsl(
    vec4 hook() {
        vec4 now = result_texOff(ivec2(0));
        vec3 past = history_texOff(ivec2(0)).rgb;
        vec3 change = (now.rgb - past) * 255.0;
        float center = luma(change);
        float neighborhood = 0.0;
        for (int y=-1; y<=1; ++y) {
            for (int x=-1; x<=1; ++x) {
                ivec2 d = ivec2(x,y);
                float delta = luma(result_texOff(d).rgb - history_texOff(d).rgb) * 255.0;
                neighborhood += delta*delta;
            }
        }
        float error = center*center + neighborhood/9.0 + 0.1*dot(change,change);
        return vec4(mix(now.rgb, past, 0.54/(1.0 + error/170.0)), now.a);
    })glsl"};

// Pack four adjacent luminances into one texel. Remove the local mean
// so the detail model sees contours independent of scene brightness.
constexpr Layer detail_input{"luminance", {"result"}, R"glsl(
    vec4 hook() {
        ivec2 p = 2 * ivec2(gl_FragCoord.xy);
        vec4 block = vec4(luma(texelFetch(result, p, 0).rgb),
                          luma(texelFetch(result, p + ivec2(1,0), 0).rgb),
                          luma(texelFetch(result, p + ivec2(0,1), 0).rgb),
                          luma(texelFetch(result, p + ivec2(1,1), 0).rgb));
        vec2 stepUV = 2.0 / vec2(textureSize(result, 0));
        vec2 last = 1.0 - 0.5 * stepUV;
        float mean = 0.0;
        for (int y=-1; y<=1; ++y) {
            for (int x=-1; x<=1; ++x) {
                vec2 pos = clamp(uv + vec2(x,y)*stepUV, 0.5*stepUV, last);
                mean += luma(texture(result, pos).rgb);
            }
        }
        return (block - mean/9.0) * (255.0/32.0);
    })glsl"};

// The texture decoder gets the same latent field for every aligned face.
// Index it in portrait coordinates, never by frame number or screen position.
constexpr Layer portrait_seed{"features", {}, R"glsl(
    vec4 hook() {
        uvec2 p = uvec2(gl_FragCoord.xy);
        uvec4 v = (p.x + 128u*p.y)*4u + uvec4(1,2,3,4);
        v = (v ^ (v >> 16u)) * 0x7feb352du;
        v = (v ^ (v >> 15u)) * 0x846ca68bu;
        v ^= v >> 16u;
        uvec4 sum = (v & 1023u) + ((v >> 10u) & 1023u) + ((v >> 20u) & 1023u);
        return (vec4(sum) - 1534.5) * (0.20/512.0);
    })glsl"};

// Reconstruct from the current disc sample. Four directional differences
// retain local structure without supplying absolute color or a previous pose.
constexpr Layer observations{"features", {"source"}, R"glsl(
    float sampleY(ivec2 d) { return luma(source_texOff(d).rgb); }
    float pairY(ivec2 d) { return 0.5 * (sampleY(d) + sampleY(-d)); }
    vec4 hook() {
        vec4 neighbors = vec4(pairY(ivec2(1,0)), pairY(ivec2(0,1)),
                              pairY(ivec2(1,1)), pairY(ivec2(1,-1)));
        return (sampleY(ivec2(0)) - neighbors) * (255.0 / 32.0);
    })glsl"};

// Gate scene detail by contrast. Keep strong features close to the original
// portrait before applying the separate high-frequency estimate.
constexpr Layer refine{"refined", {"result", "contours", "placement", "source", "estimate"}, R"glsl(
    uniform bool portrait;
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int index = 2 * (p.y & 1) + (p.x & 1);
        float contour = texelFetch(contours, p/2, 0)[index] * 32.0;
        vec4 pixel = result_texOff(ivec2(0));
        float center = luma(pixel.rgb) * 255.0;
        float lo = center, hi = center;
        for (int y=-2; y<=2; y+=2) {
            for (int x=-2; x<=2; x+=2) {
                float value = luma(result_texOff(ivec2(x,y)).rgb) * 255.0;
                lo = min(lo, value);
                hi = max(hi, value);
            }
        }
        const float recovery = 0.48;
        float delta = contour * 0.55 * smoothstep(8.0, 24.0, hi-lo);
        if (portrait) {
            vec2 weights = texture(placement, uv).zw;
            float focus = smoothstep(0.04, 0.48, max(weights.x, weights.y));
            delta = contour * mix(0.24, 0.88, focus) * smoothstep(9.0, 25.0, hi-lo);
        }
        float margin = portrait ? 3.75 : 1.25;
        delta = clamp(delta, -15.0, 15.0);
        delta = clamp(delta, (lo-center)*0.65-margin, (hi-center)*0.65+margin);
        // Compare each 2x block with the actual camera sample. Give the
        // estimate room to recover fine structure, but only allow larger
        // changes in the direction of the observed brightness difference.
        vec2 block = (vec2(p/2) + 0.5) / vec2(textureSize(source, 0));
        float error = luma(texelFetch(source, p/2, 0).rgb - texture(result, block).rgb) * 255.0;
        float reconstructed = 255.0 * luma(texture(source, uv).rgb)
                            + 32.0 * texelFetch(estimate, p/2, 0)[index];
        float limit = mix(1.0, 7.0, smoothstep(4.0, 28.0, hi-lo));
        float change = clamp(reconstructed-center, min(error,0.0)-limit, max(error,0.0)+limit);
        delta += recovery * clamp(change, -22.0, 22.0) * mix(0.28, 1.0, smoothstep(3.0, 16.0, hi-lo));
        return vec4(pixel.rgb + delta/255.0, pixel.a);
    })glsl"};

#include "photographic_finish.inc"
#include "face_detail.inc"
#include "small_portrait.inc"
#include "character.inc"
#include "character_redraw.inc"

// Compute up to three RGBA feature maps per pass. Each kernel sees the
// same texels in the same order as in the single-output implementation.
constexpr int outputs_per_pass = 3;

std::string convolution(const Bank& inputs, bool linear, int count, int dilation, int batch)
{
    const auto size = std::to_string(batch);
    std::string code = "uniform mat4 kernel[" + std::to_string(count*batch) +
        "];\nuniform vec4 bias[" + size + "];\n";
    for (int k = 1; k < batch; ++k) {
        const auto n = std::to_string(k);
        code += "layout(location=" + n + ") out vec4 extra" + n + ";\n";
    }
    code += "vec4 hook() {\n vec4 v[" + size + "]; vec4 sample4;\n";
    for (int k = 0; k < batch; ++k) {
        const auto n = std::to_string(k);
        code += "v[" + n + "] = bias[" + n + "];\n";
    }
    int i = 0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            for (const char* input : inputs) {
                if (!input) break;
                code += std::string("sample4 = ") + input + "_texOff(ivec2(" +
                    std::to_string(x*dilation) + "," + std::to_string(y*dilation) + "));\n";
                for (int k = 0; k < batch; ++k) {
                    code += "v[" + std::to_string(k) + "] += kernel[" +
                            std::to_string(k*count+i) + "] * sample4;\n";
                }
                ++i;
            }
        }
    }
    for (int k = batch-1; k >= 0; --k) {
        const auto n = std::to_string(k);
        const auto value = "v[" + n + "]";
        code += k == 0 ? "return " : "extra" + n + " = ";
        code += linear ? value : "max(" + value + ", 0.1 * " + value + ")";
        code += ";\n";
    }
    code += "}";
    return code;
}

constexpr Layer layers[] = {
    {"LUMA", {"source"}, "vec4 hook() { return vec4(luma(texture(source, uv).rgb)); }"},
#include "fsrcnnx.inc"
    // FSRCNNX produces four luminance values per source pixel, in column
    // order. Interpolate chroma normally and replace just the luminance.
    {"result", {"SUBCONV1", "source"}, R"glsl(
        vec4 hook() {
            ivec2 p = ivec2(gl_FragCoord.xy);
            vec4 values = texelFetch(SUBCONV1, p / 2, 0);
            float y = values[(p.x & 1) * 2 + (p.y & 1)];
            vec4 pixel = texture(source, uv);
            return vec4(pixel.rgb + (y - luma(pixel.rgb)), pixel.a);
        })glsl"}
};

constexpr const char* vertex_shader = R"glsl(#version 330 core
    out vec2 uv;
    void main() {
        uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
        gl_Position = vec4(2.0 * uv - 1.0, 0.0, 1.0);
    })glsl";

std::string fragment_shader(const Layer& layer)
{
    std::string code = R"glsl(#version 330 core
        in vec2 uv;
        layout(location=0) out vec4 color;
        float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
    )glsl";
    for (const char* input : layer.inputs) {
        if (!input) break;
        const std::string name(input);
        code += "uniform sampler2D " + name + ";\n";
        code += "#define " + name + "_texOff(d) texelFetch(" + name +
            ", clamp(ivec2(gl_FragCoord.xy) + ivec2(d), ivec2(0), textureSize(" + name + ", 0)-1), 0)\n";
    }
    code += layer.shader;
    code += "\nvoid main() { color = hook(); }\n";
    return code;
}

} // namespace

struct VideoFilter::Network {
    // All graphics resources belong exclusively to context and are released
    // together when it is destroyed. Keep it alive across movies and switches.
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{nullptr, SDL_DestroyWindow};
    std::unique_ptr<SDL_GLContextState, decltype(&SDL_GL_DestroyContext)> context{nullptr, SDL_GL_DestroyContext};

    // Resolve even core symbols through SDL to avoid a GL link dependency.
#define OPENGL(fn) decltype(&::gl##fn) fn = load<decltype(&::gl##fn)>("gl" #fn)
    struct Api {
        OPENGL(GetString); OPENGL(GetError); OPENGL(Disable); OPENGL(Viewport);
        OPENGL(GetIntegerv); OPENGL(DrawBuffers);
        OPENGL(CreateShader); OPENGL(ShaderSource); OPENGL(CompileShader);
        OPENGL(GetShaderiv); OPENGL(GetShaderInfoLog); OPENGL(DeleteShader);
        OPENGL(CreateProgram); OPENGL(AttachShader); OPENGL(LinkProgram); OPENGL(UseProgram);
        OPENGL(GetProgramiv); OPENGL(GetProgramInfoLog); OPENGL(GetUniformLocation); OPENGL(Uniform1i);
        OPENGL(Uniform1f); OPENGL(Uniform4fv); OPENGL(UniformMatrix4fv);
        OPENGL(GenVertexArrays); OPENGL(BindVertexArray); OPENGL(GenFramebuffers);
        OPENGL(BindFramebuffer); OPENGL(FramebufferTexture2D); OPENGL(CheckFramebufferStatus);
        OPENGL(GenTextures); OPENGL(BindTexture); OPENGL(ActiveTexture); OPENGL(TexParameteri);
        OPENGL(TexImage2D); OPENGL(TexSubImage2D); OPENGL(DrawArrays); OPENGL(ReadPixels);
    };
#undef OPENGL
    std::unique_ptr<Api> gl;

    struct Pass {
        GLuint program = 0, target = 0;
        std::array<GLuint, outputs_per_pass-1> extra{};
        int batch = 1;
        std::array<GLuint, std::tuple_size_v<Bank>> inputs{};
        GLint bias_location = -1, pose_location = -1, artwork_location = -1, scenery_location = -1;
        GLint travel_location = -1;
        const float* bias = nullptr;
        int channel = 0;
    };
    // The two movie filters share a portrait model. Stills have separate history.
    std::shared_ptr<Network> portrait;
    std::unique_ptr<Network> small_portrait;
    std::unique_ptr<Network> travel;
    bool travel_unavailable = false;
    std::unique_ptr<Network> character;
    bool character_unavailable = false;
    std::unique_ptr<CharacterRedraw> redraw;
    PortraitCrop crop;
    VideoFrame face_input, face_output;
    std::vector<int> contrast_rows;
    bool face_applied = false, small_applied = false;
    std::vector<Pass> pipeline;
    std::map<std::string, GLuint> textures;
    GLuint source = 0, result = 0, previous = 0, guide = 0;
    GLuint feedback = 0, settled = 0;
    GLuint luminance = 0, refined = 0;
    bool aligned = false;
    bool have_history = false, flip = false, consecutive = false;
    double last_seconds = 0;
    int width = 0, height = 0;

    GLuint compile(GLenum kind, const char* code)
    {
        const GLuint shader = gl->CreateShader(kind);
        gl->ShaderSource(shader, 1, &code, nullptr);
        gl->CompileShader(shader);
        GLint ok = 0;
        gl->GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char message[1024]{};
            gl->GetShaderInfoLog(shader, sizeof message, nullptr, message);
            throw std::runtime_error(std::string("Shader compilation failed: ") + message);
        }
        return shader;
    }

    GLuint texture(const char* name)
    {
        auto& id = textures[name];
        if (!id) gl->GenTextures(1, &id);
        return id;
    }

    std::string renderer_name;
    int output_scale = 2;
    enum class Model { ai, movie, face, artwork, scenery, travel, resolution, small, character_detail };

    void initialize(Model model)
    {
        const bool remastered = model != Model::ai;
        const bool faces = model == Model::face;
        const bool scenery = model == Model::scenery;
        const bool still = model == Model::artwork || scenery;
        const bool resolution = model == Model::resolution;
        const bool journey = model == Model::travel;
        const bool small = model == Model::small;
        RestoreContext restore;
        // On a Windows desktop with monitors attached to different cards,
        // request the chosen adapter's display when creating the GL surface.
        // The visible player stays on the user's own monitor.
        const auto display = graphics_output();
        if (display) {
            const auto props = SDL_CreateProperties();
            if (props) {
                SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1);
                SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 1);
                SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, display->x);
                SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, display->y);
                SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
                SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
                SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, false);
                window.reset(SDL_CreateWindowWithProperties(props));
                SDL_DestroyProperties(props);
            }
        }
        if (!window) window.reset(SDL_CreateWindow("Video processing", 1, 1,
            SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE));
        if (!window) throw std::runtime_error(SDL_GetError());
        context.reset(SDL_GL_CreateContext(window.get()));
        if (!context) throw std::runtime_error(SDL_GetError());
        gl = std::make_unique<Api>();
        const auto version = reinterpret_cast<const char*>(gl->GetString(GL_VERSION));
        int major = 0, minor = 0;
        if (!version || SDL_sscanf(version, "%d.%d", &major, &minor) != 2 || major * 10 + minor < 33)
            throw std::runtime_error("Neural upscaling needs OpenGL 3.3");

        GLuint vao, fbo;
        gl->GenVertexArrays(1, &vao);
        gl->BindVertexArray(vao);
        gl->GenFramebuffers(1, &fbo);
        gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl->Disable(GL_DITHER);
        source = texture("source");
        const GLuint vertex = compile(GL_VERTEX_SHADER, vertex_shader);
        const auto add = [&](const Layer& layer, const Bank& bindings = {}) {
            auto& pass = pipeline.emplace_back();
            pass.target = texture(layer.output);
            const GLuint fragment = compile(GL_FRAGMENT_SHADER, fragment_shader(layer).c_str());
            pass.program = gl->CreateProgram();
            gl->AttachShader(pass.program, vertex);
            gl->AttachShader(pass.program, fragment);
            gl->LinkProgram(pass.program);
            gl->DeleteShader(fragment);
            GLint ok = 0;
            gl->GetProgramiv(pass.program, GL_LINK_STATUS, &ok);
            if (!ok) {
                char message[1024]{};
                gl->GetProgramInfoLog(pass.program, sizeof message, nullptr, message);
                throw std::runtime_error(std::string("Shader link failed: ") + message);
            }
            gl->UseProgram(pass.program);
            for (int j = 0; j < int(layer.inputs.size()) && layer.inputs[j]; ++j) {
                pass.inputs[j] = textures.at(bindings[j] ? bindings[j] : layer.inputs[j]);
                gl->Uniform1i(gl->GetUniformLocation(pass.program, layer.inputs[j]), j);
            }
        };
        if (model == Model::character_detail) {
            output_scale = 1;
            add(character_detail);
            auto& pass = pipeline.back();
            const auto location = [&](const char* name) { return gl->GetUniformLocation(pass.program, name); };
            pass.pose_location = location("pose[0]");
            const float* second = character_weights + 33*20;
            const float* readout = second + 21*12;
            gl->Uniform4fv(location("firstBias[0]"), 5, character_weights);
            gl->UniformMatrix4fv(location("firstKernel[0]"), 40, GL_FALSE, character_weights+20);
            gl->Uniform4fv(location("secondBias[0]"), 3, second);
            gl->UniformMatrix4fv(location("secondKernel[0]"), 15, GL_FALSE, second+12);
            gl->Uniform4fv(location("readout[0]"), 3, readout);
            gl->Uniform1f(location("offsetY"), readout[12]);
            // Retain the original character pass on a GPU with a smaller
            // shader budget or if the optional model file is unavailable.
            try {
                redraw = std::make_unique<CharacterRedraw>();
                redraw->flow = texture("flowMap");
                redraw->fine = texture("fineMap");
                redraw->mid = texture("midMap");
                redraw->cast_fine = texture("castFine");
                redraw->cast_mid = texture("castMid");
                add(redraw_material);
                const auto program = pipeline.back().program;
                pipeline.back().pose_location = gl->GetUniformLocation(program, "pose[0]");
                redraw->load(*gl, program);
                refined = pipeline.back().target;
                SDL_Log("Character redraw ready, %zu frame signatures", redraw->motion.size());
            } catch (const std::runtime_error& error) {
                SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping character detail: %s", error.what());
                redraw.reset();
                pipeline.resize(1);
                for (auto name : {"flowMap","fineMap","midMap","castFine","castMid","refined"})
                    textures.erase(name);
                gl->GetError();
            }
        } else if (remastered) {
            if (small) {
                output_scale = 4;
                add(small_colors);
                add({"edges", {"source"}, resolution_input.shader});
                add(small_position);
                auto& pose = pipeline.back();
                pose.pose_location = gl->GetUniformLocation(pose.program, "pose[0]");
            } else if (resolution) {
                output_scale = 6;
                guide = texture("guide");
                add(resolution_anchor);
                pipeline.back().travel_location = gl->GetUniformLocation(pipeline.back().program, "travel");
                add(resolution_input, {"anchor"});
                add(resolution_guide);
            } else if (journey) {
                previous = texture("previous");
                add(resolution_input);
                add(travel_input);
            } else if (still) {
                add(still_input);
            } else {
                previous = texture("previous");
                add(temporal_input);
                if (faces) add(face_geometry);
            }
            GLint capacity = 0;
            gl->GetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &capacity);
            const auto convolve = [&](const Bank& inputs, const Bank& outputs, const float*& params,
                                      bool linear, int dilation = 1, bool condition_face = false) {
                const auto length = [](const Bank& bank) {
                    return int(std::find(bank.begin(), bank.end(), nullptr)-bank.begin());
                };
                const int count = 9*length(inputs);
                const int stride = 4+16*count;
                const int total = length(outputs);
                // Keep the actor-dependent first layer individually addressable.
                // Leave space for samplers on drivers with small uniform limits.
                int batch = condition_face ? 1 : std::clamp((capacity-32)/stride, 1, outputs_per_pass);
                while (total%batch != 0) --batch;
                const auto shader = convolution(inputs, linear, count, dilation, batch);
                for (int j = 0; j < total; j += batch) {
                    add({outputs[j], inputs, shader.c_str()});
                    auto& pass = pipeline.back();
                    pass.batch = batch;
                    const GLuint program = pass.program;
                    if (condition_face) {
                        pass.bias_location = gl->GetUniformLocation(program, "bias[0]");
                        pass.channel = j*4;
                        pass.bias = params;
                    }
                    for (int k = 0; k < batch; ++k) {
                        if (k) pass.extra[k-1] = texture(outputs[j+k]);
                        const auto bias = "bias[" + std::to_string(k) + "]";
                        const auto kernel = "kernel[" + std::to_string(k*count) + "]";
                        gl->Uniform4fv(gl->GetUniformLocation(program, bias.c_str()), 1, params);
                        gl->UniformMatrix4fv(gl->GetUniformLocation(program, kernel.c_str()), count, GL_FALSE, params+4);
                        params += stride;
                    }
                }
            };
            const float* params = journey ? travel_weights : small ? small_portrait_weights :
                                  resolution ? resolution_weights : faces ? face_weights :
                                  scenery ? scenery_weights : still ? still_weights : remaster_weights;
            Bank banks[] = {{"features"}, {"a0","a1","a2","a3","a4","a5"},
                            {"b0","b1","b2","b3","b4","b5"}, {"redPlane","greenPlane","bluePlane"}};
            const int blocks = small ? 8 : (faces || still || resolution || journey) ? 6 : groups;
            if (small) {
                banks[0] = {"features","edges","positionMap"};
                banks[1][6] = "a6"; banks[1][7] = "a7";
                banks[2][6] = "b6"; banks[2][7] = "b7";
                banks[3] = {"y0","y1","y2","y3","cr","cb"};
            }
            if (faces) banks[0][1] = "geometryMap";
            if (resolution || journey) banks[0][1] = "detail";
            if (resolution) {
                banks[3] = {"p0","p1","p2","p3","p4","p5","p6","p7","p8"};
            }
            for (int j = blocks; j < int(banks[1].size()); ++j) banks[1][j] = banks[2][j] = nullptr;
            // Alternate two banks of scratch textures. Never sample the
            // render target of the pass currently being drawn.
            const int last = small ? 10 : (faces || resolution || journey) ? 7 : 5;
            for (int i = 0; i <= last; ++i) {
                const auto& inputs = banks[i == 0 ? 0 : 2 - i%2];
                const auto& outputs = banks[i == last ? 3 : 1 + i%2];
                const bool wide = (faces && (i == 3 || i == 4)) || (small && (i == 4 || i == 6));
                const int dilation = wide ? 2 : 1;
                convolve(inputs, outputs, params, i == last, dilation, faces && i == 0);
            }
            if (small) {
                add(small_output);
            } else if (resolution) {
                add(resolution_output, {"anchor","guide","source"});
                pipeline.back().artwork_location = gl->GetUniformLocation(pipeline.back().program, "artwork");
                pipeline.back().scenery_location = gl->GetUniformLocation(pipeline.back().program, "scenery");
            } else if (still) {
                add(still_reconstruct);
            } else {
                add(reconstruct);
                if (journey || faces || stabilize_output) {
                    feedback = texture("history");
                    add(stabilize);
                    settled = pipeline.back().target;
                }
            }
            // The travel network already predicts the entire 2x guide.
            if (model == Model::movie || faces) {
                // Refine only the displayed image. Keep the unsharpened history
                // for temporal blending, and reuse the now idle scratch banks.
                const char* base = settled ? "settled" : "result";
                add(detail_input, {base});
                luminance = pipeline.back().target;
                const auto predict = [&](const float* weights, bool texture_detail, const char* plane) {
                    const Bank a{"a0","a1","a2",texture_detail ? "a3" : nullptr};
                    const Bank b{"b0","b1","b2",texture_detail ? "b3" : nullptr};
                    convolve({"luminance", texture_detail ? "features" : nullptr}, a, weights, false);
                    convolve(a, b, weights, false);
                    convolve(b, a, weights, false);
                    convolve(a, {plane}, weights, true);
                };
                predict(detail_weights, false, "redPlane");
                if (faces) {
                    add(portrait_seed);
                    predict(portrait_detail_weights, true, "greenPlane");
                }
                add(observations);
                const float* recovery = reconstruction_weights;
                const Bank a{"a0","a1","a2","a3"}, b{"b0","b1","b2","b3"};
                convolve({"features"}, a, recovery, false);
                convolve(a, b, recovery, false);
                convolve(b, a, recovery, false);
                convolve(a, b, recovery, false);
                convolve(b, {"bluePlane"}, recovery, true);
                add(refine, {base, "redPlane", faces ? "geometryMap" : "bluePlane",
                             "source", "bluePlane"});
                refined = pipeline.back().target;
                gl->Uniform1i(gl->GetUniformLocation(pipeline.back().program, "portrait"), faces);
                // Reuse the transient 2x result. The temporal buffers have already
                // been written and never contain the display correction.
                add(photographic_finish);
                const GLuint program = pipeline.back().program;
                gl->Uniform4fv(gl->GetUniformLocation(program, "tone[0]"), 17, portrait_tone[0]);
                pipeline.back().pose_location = gl->GetUniformLocation(program, "pose[0]");
                aligned = faces;
            }
        } else {
            for (const auto& layer : layers) add(layer);
        }
        result = textures.at("result");
        gl->DeleteShader(vertex);
        if (gl->GetError() != GL_NO_ERROR) throw std::runtime_error("Could not initialize the upscaler");
        if (const auto* name = gl->GetString(GL_RENDERER))
            renderer_name = reinterpret_cast<const char*>(name);
        SDL_Log("%s on %s", model == Model::character_detail ? "Character restoration" :
                journey ? "Travel movie restoration" :
                small ? "Small portrait restoration" :
                resolution ? "6x source-guided reconstruction" :
                faces ? "Face detail" : scenery ? "Scenery restoration" : still ? "Still restoration" :
                remastered ? "Neural Restoration" : "Smart Upscale (FSRCNNX 2x)",
                renderer_name.c_str());
    }

    void allocate(int w, int h)
    {
        for (const auto& [name, id] : textures) {
            if (redraw && redraw->fixed_texture(id)) continue;
            const bool high = id == result || id == feedback || id == settled || id == refined;
            const int scale = high ? output_scale : id == guide ? 2 : 1;
            const auto format = id == source || id == previous || id == guide || high ? GL_RGBA8 : GL_RGBA16F;
            gl->BindTexture(GL_TEXTURE_2D, id);
            gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gl->TexImage2D(GL_TEXTURE_2D, 0, format, w*scale, h*scale, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        width = w;
        height = h;
    }

    // Some movies cut between shots without a timestamp gap. Sample the
    // original colors before upload. Require a large jump relative to the
    // preceding change to avoid resetting on every frame of a camera pan.
    static constexpr int sample_width = 24, sample_height = 18;
    std::array<int, sample_width * sample_height * 3> last_colors{};
    int last_change = 0;

    bool shot_change(const VideoFrame& input, bool consecutive)
    {
        int change = 0, index = 0;
        for (int j = 0; j < sample_height; ++j) {
            const int y = (2*j+1) * input.height / (2*sample_height);
            for (int i = 0; i < sample_width; ++i) {
                const int x = (2*i+1) * input.width / (2*sample_width);
                const auto* pixel = input.rgba.data() + (y*input.width+x)*4;
                for (int c = 0; c < 3; ++c, ++index) {
                    change += std::abs(last_colors[index] - pixel[c]);
                    last_colors[index] = pixel[c];
                }
            }
        }
        const bool cut = consecutive && change > 22*index && change > 2*last_change;
        last_change = consecutive ? change : 0;
        return cut;
    }

    void process(const VideoFrame& input, VideoFrame& output, const Face* face = nullptr,
                 Finish finish = Finish::standard, const VideoFrame* restored = nullptr,
                 std::uint64_t character_key = 0)
    {
        RestoreContext restore;
        if (!SDL_GL_MakeCurrent(window.get(), context.get())) throw std::runtime_error(SDL_GetError());
        const bool resize = input.width != width || input.height != height;
        if (resize) allocate(input.width, input.height);
        const GLuint current = flip ? previous : source;
        const double gap = input.seconds - last_seconds;
        consecutive = have_history && !resize && gap > 0 && gap < 0.1;
        if ((previous || portrait) && shot_change(input, consecutive)) consecutive = false;
        if (portrait && !consecutive) portrait->have_history = false;
        const GLuint history = consecutive ? (flip ? source : previous) : current;
        const GLuint old_result = consecutive ? (flip ? settled : feedback) : result;
        gl->ActiveTexture(GL_TEXTURE0);
        gl->BindTexture(GL_TEXTURE_2D, current);
        gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, input.rgba.data());
        if (guide) {
            if (!restored || restored->width != 2*width || restored->height != 2*height)
                throw std::runtime_error("Missing or mismatched 2x reconstruction guide");
            gl->BindTexture(GL_TEXTURE_2D, guide);
            gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2*width, 2*height,
                              GL_RGBA, GL_UNSIGNED_BYTE, restored->rgba.data());
        }
        gl->Viewport(0, 0, width, height);
        constexpr GLenum attachments[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
        int active = 1;
        for (const auto& pass : pipeline) {
            if (pass.target == luminance) {
                if (finish == Finish::smart) break;
                gl->Viewport(0, 0, width, height);
            }
            if (pass.target == result || pass.target == refined) gl->Viewport(0, 0, output.width, output.height);
            const GLuint target = pass.target == settled && flip ? feedback : pass.target;
            gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
            for (int i = 1; i < std::max(active,pass.batch); ++i)
                gl->FramebufferTexture2D(GL_FRAMEBUFFER, attachments[i], GL_TEXTURE_2D, pass.extra[i-1], 0);
            if (active != pass.batch) {
                active = pass.batch;
                gl->DrawBuffers(active, attachments);
            }
            if (resize && gl->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Floating-point render targets unavailable");
            gl->UseProgram(pass.program);
            if (redraw && pass.target == refined) redraw->bind(*gl, character_key, face->actor);
            if (pass.artwork_location >= 0)
                gl->Uniform1i(pass.artwork_location, finish == Finish::artwork || finish == Finish::backdrop);
            if (pass.travel_location >= 0)
                gl->Uniform1i(pass.travel_location, finish == Finish::travel);
            if (pass.scenery_location >= 0)
                gl->Uniform1i(pass.scenery_location, finish == Finish::backdrop || finish == Finish::exterior);
            if (pass.pose_location >= 0) {
                // Both passes evaluate the same face-relative coordinates.
                // Pass zero confidence for stills or shots with no known face.
                float pose[8]{};
                if (face) {
                    const float scale = 1.f/(2*face->spacing);
                    pose[0] = aligned ? 128.f : 2*face->x + 1;
                    pose[1] = aligned ? 128.f : 2*face->y + 1;
                    pose[2] = aligned ? 1.f/96.f : face->cosine*scale;
                    pose[3] = aligned ? 0.f : face->sine*scale;
                    pose[4] = aligned ? 1.f : face->strength;
                    pose[6] = aligned ? 1.f : 0.f;
                    pose[7] = std::clamp((face->spacing-18.f)/25.f,0.f,1.f);
                    pose[5] = (face->actor == 1 ? .84f : .18f)*(.28f+.72f*pose[7]);
                }
                gl->Uniform4fv(pass.pose_location, 2, pose);
            }
            if (pass.bias && face) {
                float bias[4];
                const float size = std::clamp((face->spacing-38)/24.f,-1.f,2.f);
                for (int i = 0; i < 4; ++i) {
                    const int c = pass.channel+i;
                    bias[i] = pass.bias[i]+cast_bias[24*face->actor+c]+size*cast_bias[24*7+c];
                }
                gl->Uniform4fv(pass.bias_location, 1, bias);
            }
            for (int i = 0; i < int(pass.inputs.size()) && pass.inputs[i]; ++i) {
                gl->ActiveTexture(GL_TEXTURE0 + i);
                const GLuint id = pass.inputs[i];
                gl->BindTexture(GL_TEXTURE_2D, id == source ? current : id == previous ? history :
                                id == feedback ? old_result : id == settled && flip ? feedback : id);
            }
            gl->DrawArrays(GL_TRIANGLES, 0, 3);
        }
        // Both transfers start with row zero. The SDL renderer can use this
        // buffer directly, independent of its graphics backend.
        gl->ReadPixels(0, 0, output.width, output.height, GL_RGBA, GL_UNSIGNED_BYTE, output.rgba.data());
        if (gl->GetError() != GL_NO_ERROR) throw std::runtime_error("Video enhancement failed");
        if (previous) flip = !flip;
        // Smart Upscale has no previous-frame texture of its own, but its
        // portrait model still needs to know about gaps and scene changes.
        if (previous || portrait) {
            have_history = true;
            last_seconds = input.seconds;
        }
    }

    bool restore_travel(const VideoFrame& input, VideoFrame& output)
    {
        if (travel_unavailable) return false;
        try {
            if (!travel) {
                travel = std::make_unique<Network>();
                travel->initialize(Model::travel);
            }
            travel->process(input, output);
            have_history = face_applied = false;
            if (portrait) portrait->have_history = false;
            return true;
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping the exterior movie filter: %s", error.what());
            travel.reset();
            travel_unavailable = true;
            return false;
        }
    }

    void prepare_small_portrait()
    {
        try {
            auto model = std::make_unique<Network>();
            model->initialize(Model::small);
            small_portrait = std::move(model);
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Small portrait restoration unavailable: %s", error.what());
        }
    }

    bool restore_small_portrait(const VideoFrame& input, VideoFrame& output, const Face& face)
    {
        if (!small_portrait || face.spacing >= small_portrait_limit) return false;
        try {
            const Face local = crop.prepare(input, face);
            small_portrait->process(crop.input, crop.output, &local);
            crop.blend(output, face);
            return true;
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping ordinary face detail: %s", error.what());
            small_portrait.reset();
            return false;
        }
    }

    // Faces can first become trackable halfway through a shot. Compile the
    // character shaders and read their data before starting the audio clock.
    void prepare_character()
    {
        if (character || character_unavailable) return;
        try {
            character = std::make_unique<Network>();
            character->initialize(Model::character_detail);
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping 6x portrait restoration: %s", error.what());
            character.reset();
            character_unavailable = true;
        }
    }

    // A missing model or a failed transfer must leave the entire 6x frame
    // available. Neither the source nor the history is a render target.
    bool restore_character(const VideoFrame& image, VideoFrame& display, const Face& subject,
                           std::uint64_t key, bool* redrawn = nullptr)
    {
        if (!character || subject.spacing < 10.f || subject.strength <= .24f)
            return false;
        try {
            display.width = image.width;
            display.height = image.height;
            display.seconds = image.seconds;
            display.rgba.resize(image.rgba.size());
            character->process(image, display, &subject, Finish::standard, nullptr, key);
            if (redrawn) *redrawn = bool(character->redraw);
            return true;
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping 6x portrait restoration: %s", error.what());
            character.reset();
            character_unavailable = true;
            return false;
        }
    }

    void prepare_portrait()
    {
        try {
            auto model = std::make_shared<Network>();
            model->initialize(Model::face);
            portrait = std::move(model);
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Face detail unavailable: %s", error.what());
        }
    }

    void enhance_face(const VideoFrame& cleaned, VideoFrame& output, const Face* face, bool detail)
    {
        face_applied = false;
        if (!portrait) return;
        if (!face) {
            portrait->have_history = false;
            return;
        }
        sample_face(cleaned, face_input, *face);
        face_output.width = face_output.height = 256;
        face_output.rgba.resize(256*256*4);
        try {
            portrait->process(face_input, face_output, face, detail ? Finish::standard : Finish::smart);
            if (!detail) face_contrast(face_output, *face, contrast_rows);
            merge_face(output, face_output, *face, detail);
            face_applied = true;
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Continuing without face detail: %s", error.what());
            portrait.reset();
        }
    }
};

VideoFilter::VideoFilter() = default;
VideoFilter::~VideoFilter() = default;

std::string_view VideoFilter::renderer_name() const
{
    const auto& active = mode_ == VideoMode::remastered ? remaster_ : network_;
    if (!neural() || !active) return {};
    return active->renderer_name;
}

void VideoFilter::fallback(const char* reason)
{
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using Soft after neural filter error: %s", reason);
    if (mode_ == VideoMode::remastered) {
        remaster_.reset();
        remastered_unavailable_ = true;
    } else {
        network_.reset();
        unavailable_ = true;
    }
    mode_ = VideoMode::soft;
}

void VideoFilter::reset_history()
{
    character_applied_ = false;
    redraw_applied_ = false;
    previous_disc_.rgba.clear();
    for (auto* movie : {network_.get(), remaster_.get()}) {
        if (!movie) continue;
        movie->have_history = false;
        movie->face_applied = false;
        movie->small_applied = false;
        if (movie->travel) movie->travel->have_history = false;
        if (movie->portrait) movie->portrait->have_history = false;
    }
}

std::array<VideoFilter::Subject, 2> VideoFilter::subjects(const VideoFrame& input, bool still)
{
    const auto key = face_signature(input);
    const auto main = still ? locate_face(key, still_faces) : locate_face(key, face_entries);
    const auto small = locate_face(key, small_faces);
    const auto subject = [](const auto& face) {
        return face ? Subject{face->x, face->y, face->spacing} : Subject{};
    };
    return {subject(main), subject(small)};
}

bool VideoFilter::face_applied() const
{
    const auto& movie = mode_ == VideoMode::remastered ? remaster_ : network_;
    return neural() && movie && movie->face_applied;
}

bool VideoFilter::small_portrait_applied() const
{
    return mode_ == VideoMode::remastered && remaster_ && remaster_->small_applied;
}

bool VideoFilter::travel_applied() const
{
    return mode_ == VideoMode::remastered && remaster_ && remaster_->travel && remaster_->travel->have_history;
}

bool VideoFilter::face_unavailable() const
{
    const auto& movie = mode_ == VideoMode::remastered ? remaster_ : network_;
    return neural() && movie && !movie->portrait;
}

void VideoFilter::select(VideoMode mode)
{
    reset_history();
    mode_ = mode;
    const bool remastered = mode == VideoMode::remastered;
    auto& selected = remastered ? remaster_ : network_;
    if (!neural() || selected) return;
    try {
        selected = std::make_unique<Network>();
        selected->initialize(remastered ? Network::Model::movie : Network::Model::ai);
        (remastered ? remastered_unavailable_ : unavailable_) = false;
#ifndef IN1D_REMASTER_BASE_ONLY
        const auto& other = remastered ? network_ : remaster_;
        if (other && other->portrait) selected->portrait = other->portrait;
        else selected->prepare_portrait();
        if (remastered) {
            selected->prepare_small_portrait();
            selected->prepare_character();
        }
#endif
    } catch (const std::runtime_error& error) {
        fallback(error.what());
    }
}

// A stateless decoder shared by movies and stills. The original networks
// and their history remain at 2x. Larger external files keep that result
// so the output stays within the artwork cache and texture size limits.
void VideoFilter::resolve(const VideoFrame& source, VideoFrame& image, Finish finish)
{
    if (resolution_unavailable_ || image.width > 1280 || image.height > 960) return;
    try {
        if (!resolution_) {
            resolution_ = std::make_unique<Network>();
            resolution_->initialize(Network::Model::resolution);
        }
        resolved_.width = 3*image.width;
        resolved_.height = 3*image.height;
        resolved_.seconds = image.seconds;
        resolved_.rgba.resize(9*image.rgba.size());
        resolution_->process(source, resolved_, nullptr, finish, &image);
        std::swap(image, resolved_);
    } catch (const std::runtime_error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping 2x restoration: %s", error.what());
        resolution_.reset();
        resolution_unavailable_ = true;
    }
}

// The small face model expects movie colors. Use the clean 2x estimate
// at the original pixel centers so palette dots do not become features.
// Keep a quarter of the disc color and leave the original alpha intact.
static void prepare_still_portrait(const VideoFrame& input, const VideoFrame& guide, VideoFrame& target)
{
    target = input;
    const int stride = 4*guide.width;
    for (int y = 0; y < input.height; ++y) {
        for (int x = 0; x < input.width; ++x) {
            const auto* p = guide.rgba.data() + 8*(y*guide.width+x);
            auto* dst = target.rgba.data() + 4*(y*input.width+x);
            for (int c = 0; c < 3; ++c) {
                const int sum = p[c]+p[c+4]+p[c+stride]+p[c+stride+4];
                dst[c] = static_cast<std::uint8_t>((3*sum+4*dst[c]+8)/16);
            }
        }
    }
}

bool VideoFilter::restore_still(const VideoFrame& input, VideoFrame& output, bool& portrait,
                                bool full_resolution, const VideoFrame** before_detail)
{
    portrait = false;
    if (before_detail) *before_detail = nullptr;
    if (mode_ != VideoMode::remastered || still_unavailable_ ||
        input.width <= 0 || input.height <= 0 || input.width > 2048 || input.height > 2048 ||
        input.width*input.height > 1024*1024 || input.rgba.size() != std::size_t(input.width)*input.height*4)
        return false;
    try {
        output.width = 2*input.width;
        output.height = 2*input.height;
        output.seconds = input.seconds;
        output.rgba.resize(input.rgba.size()*4);
        const auto key = face_signature(input);
        // The small courtroom movies start with the exact RGB samples of
        // their posters. Use the same track on both sides of that cut.
        const auto inset = face_detail && full_resolution && input.height <= 80
            ? locate_face(key, small_faces) : std::nullopt;
        const auto pose = face_detail && !inset && !input.indexed
            ? locate_face(key, still_faces) : std::nullopt;
        // Only reviewed background layers use the scenery model. The same
        // layer can be behind a movie, a portrait or a set of questions.
        if (full_resolution && !pose && !inset && !input.indexed && !scenery_unavailable_ &&
            std::binary_search(std::begin(scenery_stills), std::end(scenery_stills), key)) {
            try {
                if (!scenery_) {
                    scenery_ = std::make_unique<Network>();
                    scenery_->initialize(Network::Model::scenery);
                }
                scenery_->process(input, output);
                resolve(input, output, Finish::backdrop);
                return true;
            } catch (const std::runtime_error& error) {
                SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using regular still restoration: %s", error.what());
                scenery_.reset();
                scenery_unavailable_ = true;
            }
        }
        if (!still_) {
            still_ = std::make_unique<Network>();
            still_->initialize(Network::Model::artwork);
            if (!face_unavailable()) still_->prepare_portrait();
        }
        still_->have_history = false;
        still_->process(input, output);
        const bool small = inset || (pose && pose->spacing < small_portrait_limit);
        if (small) prepare_still_portrait(input, output, smoothed_);
        if (pose) {
            const auto& cleaned = small ? smoothed_ : denoised(input);
            still_->enhance_face(cleaned, output, &*pose, true);
            portrait = still_->face_applied;
        }
        if (full_resolution) {
            resolve(input, output, Finish::artwork);
            if (small && output.width == 6*input.width &&
                remaster_->restore_small_portrait(smoothed_, output, inset ? *inset : *pose))
                portrait = true;
            if (pose && portrait && output.width == 6*input.width &&
                remaster_->restore_character(output, resolved_, *pose, key)) {
                std::swap(output, resolved_);
                if (before_detail) *before_detail = &resolved_;
            }
        }
        return true;
    } catch (const std::runtime_error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using local interpolation for artwork: %s", error.what());
        still_.reset();
        still_unavailable_ = true;
        return false;
    }
}

// A little camera or tracker motion can change the prediction on a stationary
// cheek. Use the stronger limit only inside the small portrait, and only for
// identical 3x3 disc neighborhoods. History never supplies a replacement edge.
static void stabilize_detail(const VideoFrame& input, const VideoFrame& previous,
                             VideoFrame& image, const VideoFrame& history, const Face* face)
{
    static constexpr auto corrections = [](bool portrait) {
        std::array<int, 511> table{};
        const int cutoff = portrait ? 18 : 10;
        for (int d = 1; d < cutoff; ++d) {
            const int amount = portrait ? std::min({(3*d+2)/4, 6, cutoff-d})
                                        : std::min({(d+1)/2, 2, cutoff-d});
            table[255+d] = amount;
            table[255-d] = -amount;
        }
        return table;
    };
    static constexpr auto ordinary = corrections(false);
    static constexpr auto portrait = corrections(true);
    const int w = input.width;
    for (int y = 1; y+1 < input.height; ++y) {
        for (int x = 1; x+1 < w; ++x) {
            const int pos = 4*((y-1)*w+x-1);
            const auto changed = [&](int row) {
                return std::memcmp(input.rgba.data()+row, previous.rgba.data()+row, 3*4) != 0;
            };
            if (changed(pos) || changed(pos+4*w) || changed(pos+8*w)) continue;
            const bool inside = face && std::abs(x-face->x) < 1.4f*face->spacing &&
                                std::abs(y-face->y) < 1.6f*face->spacing;
            const auto& correction = inside ? portrait : ordinary;
            for (int v = 0; v < 6; ++v) {
                const int start = 4*((6*y+v)*image.width+6*x);
                auto* now = image.rgba.data()+start;
                const auto* past = history.rgba.data()+start;
                if (!std::memcmp(now, past, 6*4)) continue;
                for (int i = 0; i < 6*4; i += 4)
                    for (int j = i; j < i+3; ++j)
                        now[j] += correction[255 + past[j] - now[j]];
            }
        }
    }
}

const VideoFrame& VideoFilter::upscale(const VideoFrame& input, MovieKind kind)
{
    // The 8-bit courtroom insets use palette dithering throughout the clip.
    // Filter each frame independently so seeking and holding a pose agree.
    // Keep full-size movies and the animated logo on their usual path.
    if (mode_ == VideoMode::remastered && input.indexed && input.height <= 80) {
        bool portrait = false;
        if (restore_still(input, output_, portrait)) {
            reset_history();
            remaster_->small_applied = portrait;
            return output_;
        }
    }
    auto& movie = mode_ == VideoMode::remastered ? remaster_ : network_;
    // Match the original disc pixels once, before the scene and portrait passes.
    const bool match = face_detail && (movie->portrait || movie->small_portrait);
    const auto key = match ? face_signature(input) : 0;
    const auto pose = match && movie->portrait ? locate_face(key, face_entries) : std::nullopt;
    const Face* face = pose ? &*pose : nullptr;
    // Both face tracks take priority over a movie's scenery classification.
    const bool remastered = mode_ == VideoMode::remastered;
    const auto track = remastered && match && movie->small_portrait ? locate_face(key, small_faces) : std::nullopt;
    const Face* subject = track ? &*track : face;
    const bool travel = remastered && kind == MovieKind::travel && !subject && !input.indexed &&
                        input.width == 256 && input.height == 192 && movie->restore_travel(input, output_);
    if (!travel) {
        if (movie->travel) movie->travel->have_history = false;
        const auto& cleaned = denoised(input);
        movie->process(cleaned, output_, face);
        if (face_detail) movie->enhance_face(cleaned, output_, face, remastered);
    }
    if (remastered) {
        movie->small_applied = false;
        const bool exterior = kind != MovieKind::standard && !subject;
        resolve(input, output_, travel ? Finish::travel : exterior ? Finish::exterior : Finish::standard);
        if (output_.width == input.width*6) {
            movie->small_applied = subject && movie->restore_small_portrait(input, output_, *subject);
            const bool consecutive = travel ? movie->travel->consecutive : movie->consecutive;
            if (consecutive && previous_disc_.rgba.size() == input.rgba.size() &&
                previous_display_.width == output_.width && previous_display_.height == output_.height)
                stabilize_detail(input, previous_disc_, output_, previous_display_, movie->small_applied ? subject : nullptr);
            previous_disc_ = input;
            // Ambiguous group shots can have a second face inside the
            // shoulder area. Keep those, insets and untracked shots intact.
            if (subject && !(track && pose) && input.height > 80 &&
                movie->restore_character(output_, character_output_, *subject, key, &redraw_applied_)) {
                character_applied_ = true;
                return character_output_;
            }
        } else {
            previous_disc_.rgba.clear();
        }
    }
    return output_;
}

} // namespace cue
