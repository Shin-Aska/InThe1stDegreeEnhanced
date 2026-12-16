// SPDX-License-Identifier: GPL-3.0-only
#include "video_filter.hpp"

#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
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

using Bank = std::array<const char*, 6>;
struct Layer {
    const char* output;
    Bank inputs;
    const char* shader;
};

// The student predicts one RGB residual per 2x subpixel. All convolutions
// operate at the source resolution, using four features per RGBA texture.
#include "remaster_weights.inc"
#include "still_weights.inc"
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
static_assert(std::size(resolution_weights) == 9*(4*24 + 4*24*24 + 24*12) + 5*24 + 12);
constexpr int features = remaster_channels;
static_assert(features == 16 || features == 24);
constexpr int groups = features/4;
static_assert(std::size(remaster_weights) == 9*(4*features + 4*features*features + 12*features) +
                                                5*features + 12);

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

// A flat patch can still have a repeating 2x2 pattern from the first
// decoder. Compare block means so those phases cannot signal an edge.
constexpr Layer resolution_guide{"guide", {"source"}, R"glsl(
    vec3 block(ivec2 index) {
        ivec2 size = textureSize(source,0) / 2;
        vec2 pos = vec2(clamp(index, ivec2(0), size-1)) + 0.5;
        return texture(source, pos/vec2(size)).rgb;
    }
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy) / 2;
        vec4 pixel = source_texOff(ivec2(0));
        vec3 mean = block(p);
        vec3 dx = max(abs(block(p+ivec2(1,0))-mean), abs(block(p-ivec2(1,0))-mean));
        vec3 dy = max(abs(block(p+ivec2(0,1))-mean), abs(block(p-ivec2(0,1))-mean));
        float confidence = smoothstep(1.0, 9.0, luma(max(dx,dy))*255.0);
        return vec4(mix(mean, pixel.rgb, confidence), pixel.a);
    })glsl"};

// The last network works on the completed 2x image, including the aligned
// portrait. Its four input channels are independent of absolute brightness.
constexpr Layer resolution_input{"features", {"source"}, R"glsl(
    float Y(ivec2 d) { return luma(source_texOff(d).rgb); }
    vec4 hook() {
        vec4 adjacent = vec4(Y(ivec2(-1,0)), Y(ivec2(1,0)), Y(ivec2(0,-1)), Y(ivec2(0,1)));
        return (Y(ivec2(0)) - adjacent) * (255.0/32.0);
    })glsl"};

// Nine luminance residuals in row order and a shared RGB chroma correction.
// Bound the average correction as a group to keep broad tones anchored.
constexpr Layer resolution_output{"result", {"source","phaseA","phaseB","phaseC"}, R"glsl(
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        vec4 a = texelFetch(phaseA, p/3, 0);
        vec4 b = texelFetch(phaseB, p/3, 0);
        float last = texelFetch(phaseC, p/3, 0).r;
        int i = 3*(p.y%3) + p.x%3;
        float value = i < 4 ? a[i] : i < 8 ? b[i-4] : last;
        float mean = (dot(a+b, vec4(1.0)) + last)/9.0;
        float y = value - mean + clamp(mean,-0.25,0.25);
        vec3 chroma = texture(phaseC, uv).gba;
        chroma = clamp(chroma-luma(chroma), -0.25, 0.25);
        vec4 base = texture(source, uv);
        return vec4(base.rgb + (clamp(y,-1.5,1.5) + chroma)*(32.0/255.0), base.a);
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
        OPENGL(Uniform4fv); OPENGL(UniformMatrix4fv);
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
        GLint bias_location = -1, pose_location = -1;
        const float* bias = nullptr;
        int channel = 0;
    };
    // The two movie filters share a portrait model. Stills have separate history.
    std::shared_ptr<Network> portrait;
    VideoFrame face_input, face_output;
    std::vector<int> contrast_rows;
    bool face_applied = false;
    std::vector<Pass> pipeline;
    std::map<std::string, GLuint> textures;
    GLuint source = 0, result = 0, previous = 0;
    GLuint feedback = 0, settled = 0;
    GLuint luminance = 0, refined = 0;
    bool aligned = false;
    bool have_history = false, flip = false;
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

    int output_scale = 2;
    enum class Model { ai, movie, face, artwork, resolution };

    void initialize(Model model)
    {
        const bool remastered = model != Model::ai;
        const bool faces = model == Model::face;
        const bool still = model == Model::artwork;
        const bool resolution = model == Model::resolution;
        RestoreContext restore;
        window.reset(SDL_CreateWindow("Video processing", 1, 1,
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
        if (remastered) {
            if (resolution) {
                output_scale = 3;
                add(resolution_guide);
                add(resolution_input, {"guide"});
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
            const float* params = resolution ? resolution_weights :
                                  faces ? face_weights : still ? still_weights : remaster_weights;
            Bank banks[] = {{"features"}, {"a0","a1","a2","a3","a4","a5"},
                            {"b0","b1","b2","b3","b4","b5"}, {"redPlane","greenPlane","bluePlane"}};
            const int blocks = faces || still || resolution ? 6 : groups;
            if (faces) banks[0][1] = "geometryMap";
            if (resolution) banks[3] = {"phaseA","phaseB","phaseC"};
            for (int j = blocks; j < int(banks[1].size()); ++j) banks[1][j] = banks[2][j] = nullptr;
            // Alternate two banks of scratch textures. Never sample the
            // render target of the pass currently being drawn.
            const int last = faces ? 7 : 5;
            for (int i = 0; i <= last; ++i) {
                const auto& inputs = banks[i == 0 ? 0 : 2 - i%2];
                const auto& outputs = banks[i == last ? 3 : 1 + i%2];
                const int dilation = faces && (i == 3 || i == 4) ? 2 : 1;
                convolve(inputs, outputs, params, i == last, dilation, faces && i == 0);
            }
            if (resolution) {
                add(resolution_output, {"guide"});
            } else {
                add(reconstruct);
                if (!still && (faces || stabilize_output)) {
                    feedback = texture("history");
                    add(stabilize);
                    settled = pipeline.back().target;
                }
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
        SDL_Log("%s on %s", resolution ? "3x detail reconstruction" :
                faces ? "Face detail" : still ? "Still restoration" :
                remastered ? "Neural Restoration" : "Smart Upscale (FSRCNNX 2x)",
                reinterpret_cast<const char*>(gl->GetString(GL_RENDERER)));
    }

    void allocate(int w, int h)
    {
        for (const auto& [name, id] : textures) {
            const bool high = id == result || id == feedback || id == settled || id == refined;
            const int scale = high ? output_scale : 1;
            const auto format = id == source || id == previous || high ? GL_RGBA8 : GL_RGBA16F;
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

    void process(const VideoFrame& input, VideoFrame& output, const Face* face = nullptr, bool detail = true)
    {
        RestoreContext restore;
        if (!SDL_GL_MakeCurrent(window.get(), context.get())) throw std::runtime_error(SDL_GetError());
        const bool resize = input.width != width || input.height != height;
        if (resize) allocate(input.width, input.height);
        const GLuint current = flip ? previous : source;
        const double gap = input.seconds - last_seconds;
        bool consecutive = have_history && !resize && gap > 0 && gap < 0.1;
        if ((previous || portrait) && shot_change(input, consecutive)) consecutive = false;
        if (portrait && !consecutive) portrait->have_history = false;
        const GLuint history = consecutive ? (flip ? source : previous) : current;
        const GLuint old_result = consecutive ? (flip ? settled : feedback) : result;
        gl->ActiveTexture(GL_TEXTURE0);
        gl->BindTexture(GL_TEXTURE_2D, current);
        gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, input.rgba.data());
        gl->Viewport(0, 0, width, height);
        constexpr GLenum attachments[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
        int active = 1;
        for (const auto& pass : pipeline) {
            if (pass.target == luminance) {
                if (!detail) break; // The shared portrait model is serving Smart Upscale.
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
            portrait->process(face_input, face_output, face, detail);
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
    for (auto* movie : {network_.get(), remaster_.get()}) {
        if (!movie) continue;
        movie->have_history = false;
        movie->face_applied = false;
        if (movie->portrait) movie->portrait->have_history = false;
    }
}

bool VideoFilter::face_applied() const
{
    const auto& movie = mode_ == VideoMode::remastered ? remaster_ : network_;
    return neural() && movie && movie->face_applied;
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
#endif
    } catch (const std::runtime_error& error) {
        fallback(error.what());
    }
}

// A stateless decoder shared by movies and stills. The original networks
// and their history remain at 2x. Larger external files keep that result
// so the output stays within the artwork cache and texture size limits.
void VideoFilter::resolve(VideoFrame& image)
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
        resolution_->process(image, resolved_);
        std::swap(image, resolved_);
    } catch (const std::runtime_error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Keeping 2x restoration: %s", error.what());
        resolution_.reset();
        resolution_unavailable_ = true;
    }
}

bool VideoFilter::restore_still(const VideoFrame& input, VideoFrame& output, bool& portrait,
                                bool full_resolution)
{
    portrait = false;
    if (mode_ != VideoMode::remastered || still_unavailable_ ||
        input.width <= 0 || input.height <= 0 || input.width > 2048 || input.height > 2048 ||
        input.width*input.height > 1024*1024 || input.rgba.size() != std::size_t(input.width)*input.height*4)
        return false;
    try {
        if (!still_) {
            still_ = std::make_unique<Network>();
            still_->initialize(Network::Model::artwork);
            if (!face_unavailable()) still_->prepare_portrait();
        }
        output.width = 2*input.width;
        output.height = 2*input.height;
        output.seconds = input.seconds;
        output.rgba.resize(input.rgba.size()*4);
        still_->have_history = false;
        const auto& cleaned = denoised(input);
        const auto pose = face_detail && still_->portrait ? locate_face(input, true) : std::nullopt;
        const Face* face = pose ? &*pose : nullptr;
        still_->process(cleaned, output, face);
        if (face_detail) {
            still_->enhance_face(cleaned, output, face, true);
            portrait = still_->face_applied;
        }
        if (full_resolution) resolve(output);
        return true;
    } catch (const std::runtime_error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using local interpolation for artwork: %s", error.what());
        still_.reset();
        still_unavailable_ = true;
        return false;
    }
}

void VideoFilter::upscale(const VideoFrame& input)
{
    const auto& cleaned = denoised(input);
    auto& movie = mode_ == VideoMode::remastered ? remaster_ : network_;
    // Match the original disc pixels once, before the scene and portrait passes.
    const auto pose = face_detail && movie->portrait ? locate_face(input, false) : std::nullopt;
    const Face* face = pose ? &*pose : nullptr;
    movie->process(cleaned, output_, face);
    if (face_detail) movie->enhance_face(cleaned, output_, face, mode_ == VideoMode::remastered);
    if (mode_ == VideoMode::remastered) resolve(output_);
}

} // namespace cue
