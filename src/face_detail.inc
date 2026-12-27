// SPDX-License-Identifier: GPL-3.0-only
// Private implementation for neural_upscale.cpp. No disc frame pixels are embedded.
struct FaceEntry {
    std::uint64_t key;
    std::uint64_t data;
};
#include "face_tracks.inc"
#include "still_faces.inc"
#include "small_face_tracks.inc"
#include "face_weights.inc"
static_assert(std::size(face_weights) == (8*9+1)*24 + (24*9+1)*(6*24+12));
static_assert(std::size(cast_bias) == 8*24);

struct Face {
    float x, y, spacing, cosine, sine, strength;
    int actor;
};

std::uint64_t face_signature(const VideoFrame& frame)
{
    // Key the guidance by decoded pixels so seeks, dropped frames, QuickTime
    // edit lists and interleaved movies cannot put a face on another frame.
    std::uint64_t key = frame.width*65536u + frame.height;
    for (int j = 0; j < 12; ++j) {
        const int y = (2*j+1)*frame.height/24;
        for (int i = 0; i < 16; ++i) {
            const int x = (2*i+1)*frame.width/32;
            const auto* rgb = frame.rgba.data() + 4*(y*frame.width+x);
            key = key*0x100000001b3ULL + rgb[0] + (rgb[1]<<8) + (rgb[2]<<16);
        }
    }
    return key;
}

template<std::size_t N>
std::optional<Face> locate_face(std::uint64_t key, const FaceEntry (&table)[N])
{
    const auto* begin = std::begin(table);
    const auto* end = std::end(table);
    const auto it = std::lower_bound(begin, end, key,
        [](const FaceEntry& entry, std::uint64_t value) { return entry.key < value; });
    if (it == end || it->key != key) return std::nullopt;
    const auto bits = it->data;
    const float roll = (int((bits>>37)&511)-256)/256.f;
    return Face{float(bits&8191)/8, float((bits>>13)&8191)/8, float((bits>>26)&2047)/8,
        std::cos(roll), std::sin(roll), float((bits>>46)&255)/255, int((bits>>54)&7)};
}

constexpr Layer face_geometry{"geometryMap", {}, R"glsl(
    vec4 hook() {
        vec2 p = (gl_FragCoord.xy - vec2(64.0)) / 48.0;
        vec2 eyes = vec2(abs(p.x)-0.50, p.y+0.46) / vec2(0.32,0.25);
        vec2 lips = vec2(p.x,p.y-0.58) / vec2(0.48,0.27);
        return vec4(p,exp(-dot(eyes,eyes)),exp(-dot(lips,lips)));
    })glsl"};

void sample_face(const VideoFrame& src, VideoFrame& chip, const Face& f)
{
    chip.width = chip.height = 128;
    chip.seconds = src.seconds;
    chip.rgba.resize(128*128*4);
    const float a = f.cosine*f.spacing/48, b = f.sine*f.spacing/48;
    // Quantize the affine sampler to the same 1/32 pixel grid as training.
    int du[128], dv[128];
    for (int i = 0; i < 128; ++i) {
        du[i] = int(std::nearbyint(1024*a*i));
        dv[i] = int(std::nearbyint(1024*b*i));
    }
    for (int j = 0; j < 128; ++j) {
        int u = int(std::nearbyint(1024*(f.x-63.5f*(a-b)-b*j)))+16;
        int v = int(std::nearbyint(1024*(f.y-63.5f*(a+b)+a*j)))+16;
        for (int i = 0; i < 128; ++i) {
            const int xx = std::clamp((u+du[i])>>5,0,(src.width-1)*32);
            const int yy = std::clamp((v+dv[i])>>5,0,(src.height-1)*32);
            const int dx = xx&31, dy = yy&31;
            const auto* p = src.rgba.data() + ((yy>>5)*src.width+(xx>>5))*4;
            const int right = dx ? 4 : 0, down = dy ? src.width*4 : 0;
            auto* out = chip.rgba.data() + (j*128+i)*4;
            for (int c = 0; c < 3; ++c) {
                const int top = p[c]*(32-dx)+p[c+right]*dx;
                const int bottom = p[c+down]*(32-dx)+p[c+down+right]*dx;
                out[c] = static_cast<std::uint8_t>((top*(32-dy)+bottom*dy+512)>>10);
            }
            out[3] = 255;
        }
    }
}

// When the face is large, reducing it to the training grid attenuates fine
// edges. Restore a little luminance contrast with a bounded 5-tap filter.
void face_contrast(VideoFrame& face, const Face& f, std::vector<int>& rows)
{
    const float gain = .42f*std::clamp((f.spacing-39)/29.f, 0.f, 1.f);
    if (gain == 0) return;
    rows.resize(256*256);
    const auto luma = [](const std::uint8_t* p) { return p[0]+2*p[1]+p[2]; };
    for (int y = 0; y < 256; ++y) {
        for (int x = 2; x < 254; ++x) {
            const int n = 256*y+x;
            const auto* p = face.rgba.data()+4*n;
            rows[n] = luma(p-8)+luma(p+8)+2*(luma(p-4)+luma(p)+luma(p+4));
        }
    }
    for (int y = 2; y < 254; ++y) {
        for (int x = 2; x < 254; ++x) {
            const int n = 256*y+x;
            const auto* row = rows.data()+n;
            const float mean = (row[-512]+row[512]+2*(row[-256]+row[0]+row[256]))/256.f;
            auto* p = face.rgba.data()+4*n;
            const int change = int(std::nearbyint(std::clamp(gain*(luma(p)*.25f-mean),-12.f,12.f)));
            for (int c = 0; c < 3; ++c)
                p[c] = static_cast<std::uint8_t>(std::clamp(p[c]+change,0,255));
        }
    }
}

// Restore the aligned face to disc coordinates. Bilinear resampling softens
// the new high frequencies, so use bounded Catmull-Rom for Neural Restoration.
float cubic(float a, float b, float c, float d, float t)
{
    return b + .5f*t*((c-a) + t*((2*a-5*b+4*c-d) + t*(3*(b-c)+d-a)));
}

void merge_face(VideoFrame& dst, const VideoFrame& face, const Face& f, bool detail)
{
    const float cx = 2*f.x+.5f, cy = 2*f.y+.5f, radius = 2*f.spacing;
    const int top = std::max(0,int(cy-1.32f*radius)), bottom = std::min(dst.height,int(cy+1.32f*radius)+1);
    const int left = std::max(0,int(cx-1.32f*radius)), right = std::min(dst.width,int(cx+1.32f*radius)+1);
    for (int j = top; j < bottom; ++j) {
        for (int i = left; i < right; ++i) {
            const float u = ((i-cx)*f.cosine+(j-cy)*f.sine)/radius;
            const float v = ((j-cy)*f.cosine-(i-cx)*f.sine)/radius;
            const float d = (u*u)/(1.04f*1.04f)+(v*v)/(1.29f*1.29f);
            if (d >= 1.f) continue;
            const float t = std::min(1.f,(1.f-d)/.44f);
            const float alpha = t*t*(3-2*t)*f.strength;
            const float x = 127.5f+96*u, y = 127.5f+96*v;
            const int ix = int(x), iy = int(y);
            const float a = x-ix, b = y-iy;
            const auto* q = face.rgba.data()+4*(iy*256+ix);
            auto* p = dst.rgba.data()+4*(j*dst.width+i);
            for (int c = 0; c < 3; ++c) {
                float sample;
                if (detail) {
                    // The ellipse leaves at least three pixels on all sides
                    // of the 256 x 256 chip, including at its vertical tips.
                    const auto row = [&](int offset) {
                        const auto* r = q+c+1024*offset;
                        return cubic(r[-4], r[0], r[4], r[8], a);
                    };
                    sample = cubic(row(-1), row(0), row(1), row(2), b);
                    sample = std::clamp(sample, 0.f, 255.f);
                } else {
                    const float row0 = q[c]+a*(q[c+4]-q[c]);
                    const float row1 = q[c+1024]+a*(q[c+1028]-q[c+1024]);
                    sample = row0+b*(row1-row0);
                }
                p[c] = static_cast<std::uint8_t>(p[c]+alpha*(sample-p[c])+.5f);
            }
        }
    }
}
