// SPDX-License-Identifier: GPL-3.0-only
// This model sees an unscaled crop of the disc. In particular, keep the 2x2
// codeword boundaries in place rather than stretching them with the face.
#include "small_portrait_weights.inc"
static_assert(std::size(small_portrait_weights) == (9*12+1)*32 + (9*32+1)*(9*32+24));

constexpr Layer small_colors{"features", {"source"}, R"glsl(
    vec4 hook() {
        vec3 c = source_texOff(ivec2(0)).rgb * 255.0;
        float y = luma(c);
        float mean = 0.0;
        for (int j=-1; j<=1; ++j)
            for (int i=-1; i<=1; ++i)
                mean += luma(source_texOff(ivec2(i,j)).rgb) * (255.0/9.0);
        return vec4((y-112.0)*0.5,c.r-y,c.b-y,y-mean) / 32.0;
    })glsl"};

constexpr Layer small_position{"positionMap", {}, R"glsl(
    uniform vec4 pose[2];
    vec4 hook() {
        vec2 d = 2.0 * gl_FragCoord.xy - pose[0].xy;
        vec2 p = mat2(pose[0].z,-pose[0].w,pose[0].w,pose[0].z)*d;
        vec2 phase = 2.0*mod(floor(gl_FragCoord.xy),2.0)-1.0;
        return vec4(phase,clamp(p,-2.0,2.0));
    })glsl"};

constexpr Layer small_output{"result", {"source","y0","y1","y2","y3","cr","cb"}, R"glsl(
    vec2 sampleColor(ivec2 pos) {
        ivec2 q = clamp(pos,ivec2(0),2*textureSize(source,0)-1);
        int k = (q.y&1)*2+(q.x&1);
        return vec2(texelFetch(cr,q/2,0)[k],texelFetch(cb,q/2,0)[k]);
    }
    vec4 hook() {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int row = p.y & 3;
        vec4 offsets = row==0 ? texelFetch(y0,p/4,0) : row==1 ? texelFetch(y1,p/4,0)
                     : row==2 ? texelFetch(y2,p/4,0) : texelFetch(y3,p/4,0);
        vec2 at = gl_FragCoord.xy*0.5-0.5;
        ivec2 i = ivec2(floor(at));
        vec2 t = fract(at);
        vec2 c = mix(mix(sampleColor(i),sampleColor(i+ivec2(1,0)),t.x),
                     mix(sampleColor(i+ivec2(0,1)),sampleColor(i+ivec2(1,1)),t.x),t.y);
        vec3 delta = offsets[p.x&3] + vec3(c.x,-dot(c,vec2(0.299,0.114))/0.587,c.y);
        vec4 pixel = texture(source,uv);
        vec3 rgb = pixel.rgb + clamp(delta,-2.0,2.0)*(32.0/255.0);
        // Cinepak reuses one pair of color values over several brightness
        // samples. Favor the local skin tone where the color estimate jumps.
        float y = luma(rgb);
        vec3 sum = vec3(0.0);
        float weight = 0.0;
        vec2 stepUV = 1.65 / vec2(textureSize(source,0));
        for (int j=-2; j<=2; ++j) {
            for (int i=-2; i<=2; ++i) {
                vec3 neighbor = texture(source,uv+vec2(i,j)*stepUV).rgb;
                float level = luma(neighbor);
                float diff = level-y;
                float w = 1.0 / (1.0 + 26.0*diff*diff + 0.14*float(i*i+j*j));
                sum += w*(neighbor-level);
                weight += w;
            }
        }
        vec3 error = sum/weight - (rgb-y);
        return vec4(rgb+clamp(0.71*error,-0.085,0.085),pixel.a);
    })glsl"};

constexpr int crop_side = 128;
constexpr float small_portrait_limit = 37.f;
struct PortraitCrop {
    VideoFrame input, output;
    std::array<std::vector<std::array<float,3>>,4> lines;
    int x, y;

    Face prepare(const VideoFrame& frame, Face f)
    {
        x = 2*int(std::round(f.x/2))-crop_side/2;
        y = 2*int(std::round(f.y/2))-crop_side/2;
        input.width = input.height = crop_side;
        input.seconds = frame.seconds;
        input.rgba.resize(4*crop_side*crop_side);
        for (int j=0; j<crop_side; ++j) {
            const int row = std::clamp(y+j,0,frame.height-1)*frame.width;
            for (int i=0; i<crop_side; ++i)
                std::memcpy(input.rgba.data()+4*(j*crop_side+i),
                    frame.rgba.data()+4*(row+std::clamp(x+i,0,frame.width-1)),4);
        }
        output.width = output.height = 4*crop_side;
        output.rgba.resize(4*output.width*output.height);
        f.x -= x;
        f.y -= y;
        return f;
    }

    void blend(VideoFrame& frame, const Face& f)
    {
        const float radius = 6*f.spacing;
        const float cx = 6*f.x+2.5f, cy = 6*f.y+2.5f;
        const int top = std::max(0,int(cy-2.1f*radius)), bottom = std::min(frame.height,int(cy+2.1f*radius)+1);
        // The two outermost 6x columns on either side lack a full 4x cubic stencil.
        const int left = std::max({0,int(cx-2.1f*radius),6*x+2});
        const int right = std::min({frame.width,int(cx+2.1f*radius)+1,6*(x+crop_side)-2});
        if (right<=left) return;
        const float strength = std::clamp((small_portrait_limit-f.spacing)/11.f,0.f,1.f)*std::min(.99f,3.8f*f.strength);
        // Adjacent output rows share three or four horizontal interpolations.
        // Keep the unrounded values only for this crop, in original sample order.
        for (auto& line : lines) line.resize(right-left);
        int next = 0;
        for (int j=top; j<bottom; ++j) {
            const float py = (j-6*y+.5f)*(2.f/3)-.5f;
            const int iy = int(py);
            if (iy < 1 || iy+2 >= output.height) continue;
            for (next=std::max(next,iy-1); next<=iy+2; ++next) {
                auto& line = lines[next%4];
                for (int i=left; i<right; ++i) {
                    const float px = (i-6*x+.5f)*(2.f/3)-.5f;
                    const int ix = int(px);
                    const auto* q = output.rgba.data()+4*(next*output.width+ix);
                    for (int c=0; c<3; ++c)
                        line[i-left][c] = cubic(q[c-4],q[c],q[c+4],q[c+8],px-ix);
                }
            }
            const auto& a = lines[(iy-1)%4];
            const auto& b = lines[iy%4];
            const auto& c = lines[(iy+1)%4];
            const auto& d = lines[(iy+2)%4];
            for (int i=left; i<right; ++i) {
                const float u = ((i-cx)*f.cosine+(j-cy)*f.sine)/radius;
                const float v = ((j-cy)*f.cosine-(i-cx)*f.sine)/radius + .10f;
                const float distance = std::max((u*u)/(1.68f*1.68f)+(v*v)/(1.98f*1.98f),
                    ((i-cx)*(i-cx)+(j-cy)*(j-cy))/(6.f*6*56*56));
                if (distance>=1) continue;
                const float t = std::min(1.f,(1.f-distance)/.57f);
                const float alpha = strength*t*t*(3-2*t);
                const int k = i-left;
                auto* p = frame.rgba.data()+4*(j*frame.width+i);
                for (int ch=0; ch<3; ++ch) {
                    const float value = cubic(a[k][ch],b[k][ch],c[k][ch],d[k][ch],py-iy);
                    const float delta = std::clamp(value-p[ch],-53.f,53.f);
                    p[ch] = static_cast<std::uint8_t>(std::clamp(p[ch]+alpha*delta+.5f,0.f,255.f));
                }
            }
        }
    }
};
