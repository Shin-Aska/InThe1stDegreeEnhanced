// SPDX-License-Identifier: GPL-3.0-only
#include "video_filter.hpp"

#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>

#include <array>
#include <map>
#include <stdexcept>
#include <string>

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

struct Layer {
    const char* output;
    std::array<const char*, 3> inputs;
    const char* shader;
};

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
        out vec4 color;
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
        OPENGL(CreateShader); OPENGL(ShaderSource); OPENGL(CompileShader);
        OPENGL(GetShaderiv); OPENGL(GetShaderInfoLog); OPENGL(DeleteShader);
        OPENGL(CreateProgram); OPENGL(AttachShader); OPENGL(LinkProgram); OPENGL(UseProgram);
        OPENGL(GetProgramiv); OPENGL(GetProgramInfoLog); OPENGL(GetUniformLocation); OPENGL(Uniform1i);
        OPENGL(GenVertexArrays); OPENGL(BindVertexArray); OPENGL(GenFramebuffers);
        OPENGL(BindFramebuffer); OPENGL(FramebufferTexture2D); OPENGL(CheckFramebufferStatus);
        OPENGL(GenTextures); OPENGL(BindTexture); OPENGL(ActiveTexture); OPENGL(TexParameteri);
        OPENGL(TexImage2D); OPENGL(TexSubImage2D); OPENGL(DrawArrays); OPENGL(ReadPixels);
    };
#undef OPENGL
    std::unique_ptr<Api> gl;

    struct Pass {
        GLuint program = 0, target = 0;
        std::array<GLuint, 3> inputs{};
    };
    std::array<Pass, std::size(layers)> pipeline{};
    std::map<std::string, GLuint> textures;
    GLuint source = 0, result = 0;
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

    void initialize()
    {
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
            throw std::runtime_error("AI 2x needs OpenGL 3.3");

        GLuint vao, fbo;
        gl->GenVertexArrays(1, &vao);
        gl->BindVertexArray(vao);
        gl->GenFramebuffers(1, &fbo);
        gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl->Disable(GL_DITHER);
        source = texture("source");
        const GLuint vertex = compile(GL_VERTEX_SHADER, vertex_shader);
        for (std::size_t i = 0; i < pipeline.size(); ++i) {
            const auto& layer = layers[i];
            auto& pass = pipeline[i];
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
                pass.inputs[j] = textures.at(layer.inputs[j]);
                gl->Uniform1i(gl->GetUniformLocation(pass.program, layer.inputs[j]), j);
            }
        }
        result = pipeline.back().target;
        gl->DeleteShader(vertex);
        if (gl->GetError() != GL_NO_ERROR) throw std::runtime_error("Could not initialize the upscaler");
        SDL_Log("FSRCNNX 2x on %s", reinterpret_cast<const char*>(gl->GetString(GL_RENDERER)));
    }

    void allocate(int w, int h)
    {
        for (const auto& [name, id] : textures) {
            const int scale = id == result ? 2 : 1;
            const auto format = id == source || id == result ? GL_RGBA8 : GL_RGBA16F;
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

    void process(const VideoFrame& input, VideoFrame& output)
    {
        RestoreContext restore;
        if (!SDL_GL_MakeCurrent(window.get(), context.get())) throw std::runtime_error(SDL_GetError());
        const bool resize = input.width != width || input.height != height;
        if (resize) allocate(input.width, input.height);
        gl->ActiveTexture(GL_TEXTURE0);
        gl->BindTexture(GL_TEXTURE_2D, source);
        gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, input.rgba.data());
        gl->Viewport(0, 0, width, height);
        for (const auto& pass : pipeline) {
            if (pass.target == result) gl->Viewport(0, 0, output.width, output.height);
            gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pass.target, 0);
            if (resize && gl->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Floating-point render targets unavailable");
            gl->UseProgram(pass.program);
            for (int i = 0; i < int(pass.inputs.size()) && pass.inputs[i]; ++i) {
                gl->ActiveTexture(GL_TEXTURE0 + i);
                gl->BindTexture(GL_TEXTURE_2D, pass.inputs[i]);
            }
            gl->DrawArrays(GL_TRIANGLES, 0, 3);
        }
        // Both transfers start with row zero. The SDL renderer can use this
        // buffer directly, independent of its graphics backend.
        gl->ReadPixels(0, 0, output.width, output.height, GL_RGBA, GL_UNSIGNED_BYTE, output.rgba.data());
        if (gl->GetError() != GL_NO_ERROR) throw std::runtime_error("Video enhancement failed");
    }
};

VideoFilter::VideoFilter() = default;
VideoFilter::~VideoFilter() = default;

void VideoFilter::fallback(const char* reason)
{
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Using Soft instead of AI 2x: %s", reason);
    network_.reset();
    unavailable_ = true;
    mode_ = VideoMode::soft;
}

void VideoFilter::select(VideoMode mode)
{
    mode_ = mode;
    if (mode != VideoMode::ai || network_) return;
    try {
        network_ = std::make_unique<Network>();
        network_->initialize();
        unavailable_ = false;
    } catch (const std::runtime_error& error) {
        fallback(error.what());
    }
}

void VideoFilter::upscale(const VideoFrame& input)
{
    network_->process(input, output_);
}

} // namespace cue
