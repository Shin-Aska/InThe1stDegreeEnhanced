// SPDX-License-Identifier: GPL-3.0-only
// Display-only RGB reconstruction. The generator never reads a previous rendered
// image. Material coordinates are recovered from the original frame signature.
struct CharacterRedraw {
    struct Motion {
        std::uint64_t key;
        std::int16_t offset[4]; // crown and garment translation in 1/64 disc pixels
    };
    struct Dense {
        std::uint64_t key;
        std::uint32_t shot;
        std::int16_t field[48*40*4];
    };
    static constexpr int dense_count = 660, motion_count = 79597;
    static constexpr std::uint32_t checksum = 0xa1c6e4fd;
    std::vector<Motion> motion;
    std::vector<Dense> dense;
    GLuint fine, mid, flow, cast_fine, cast_mid;
    GLint shot_location, offset_location, actor_location;

    bool fixed_texture(GLuint id) const
    {
        return id == fine || id == mid || id == flow || id == cast_fine || id == cast_mid;
    }

    // Little-endian desktop model. Validate the entire file before interpreting
    // any weights, counts or offsets. Both native packages ship the same data.
    static std::vector<unsigned char> read_model()
    {
        constexpr std::size_t length = 16 + 1140*sizeof(float) +
            8*(672*864+336*432+512*256+256*128) +
            dense_count*(12+sizeof(Dense::field)) + motion_count*sizeof(Motion);
        const auto* base = SDL_GetBasePath();
        if (!base) throw std::runtime_error(SDL_GetError());
        const std::filesystem::path root(std::u8string(base, base+SDL_strlen(base)));
        for (const auto& dir : {root, root.parent_path().parent_path() / "share" / "inthe1stdegreeenhanced"}) {
            std::ifstream input(dir / "character-redraw.dat", std::ios::binary | std::ios::ate);
            if (!input) continue;
            if (input.tellg() != std::streamoff(length)) break;
            std::vector<unsigned char> bytes(length);
            if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), length)) break;
            std::uint32_t count, crc;
            std::memcpy(&count,bytes.data()+8,4);
            std::memcpy(&crc,bytes.data()+12,4);
            if (std::memcmp(bytes.data(),"IN1DRGB1",8) == 0 && count == motion_count && crc == checksum &&
                SDL_crc32(0,bytes.data()+16,length-16) == checksum)
                return bytes;
            break;
        }
        throw std::runtime_error("Missing or invalid character-redraw.dat");
    }

    template<class GL> void load(GL& gl, GLuint program)
    {
        static_assert(sizeof(Motion) == 16);
        auto bytes = read_model();
        const auto* ptr = bytes.data()+16;
        const auto copy = [&](void* dest, std::size_t size) {
            if (size > std::size_t(bytes.data()+bytes.size()-ptr))
                throw std::runtime_error("Short character model");
            std::memcpy(dest, ptr, size);
            ptr += size;
        };
        float weights[1140];
        copy(weights, sizeof weights);
        const auto location = [&](const char* name){ return gl.GetUniformLocation(program, name); };
        shot_location = location("shot");
        offset_location = location("translation");
        actor_location = location("actor");
        gl.Uniform4fv(location("bias0[0]"), 8, weights);
        gl.UniformMatrix4fv(location("kernel0[0]"), 32, GL_FALSE, weights+32);
        gl.Uniform4fv(location("bias1[0]"), 4, weights+544);
        gl.UniformMatrix4fv(location("kernel1[0]"), 32, GL_FALSE, weights+560);
        gl.Uniform4fv(location("bias2"), 1, weights+1072);
        gl.UniformMatrix4fv(location("kernel2[0]"), 4, GL_FALSE, weights+1076);
        const auto map = [&](GLuint id, int w, int h) {
            gl.BindTexture(GL_TEXTURE_2D,id);
            gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,w,h,0,GL_RGBA,GL_HALF_FLOAT,id==flow ? nullptr : ptr);
            if (id != flow) ptr += 8*w*h;
        };
        map(fine,672,864);
        map(mid,336,432);
        map(cast_fine,512,256);
        map(cast_mid,256,128);
        map(flow,48,40);
        dense.resize(dense_count);
        for (auto& t : dense) {
            copy(&t.key,8);
            copy(&t.shot,4);
            copy(t.field,sizeof t.field);
        }
        motion.resize(motion_count);
        copy(motion.data(),motion.size()*sizeof(Motion));
        if (ptr != bytes.data()+bytes.size() || gl.GetError() != GL_NO_ERROR)
            throw std::runtime_error("Cannot load character material textures");
    }

    template<class GL> void bind(GL& gl, std::uint64_t key, int actor) const
    {
        const auto less = [](const auto& item, std::uint64_t value){ return item.key < value; };
        const auto it = std::lower_bound(dense.begin(),dense.end(),key,less);
        if (it != dense.end() && it->key == key) {
            gl.ActiveTexture(GL_TEXTURE0+1);
            gl.BindTexture(GL_TEXTURE_2D,flow);
            gl.TexSubImage2D(GL_TEXTURE_2D,0,0,0,48,40,GL_RGBA,GL_SHORT,it->field);
            gl.Uniform1i(shot_location,int(it->shot));
            return;
        }
        // Static portraits have no translation. Never guess an actor based
        // on the last movie, including when a still appears during playback.
        float move[4]{};
        const auto pos = std::lower_bound(motion.begin(),motion.end(),key,less);
        if (pos != motion.end() && pos->key == key)
            for (int i=0; i<4; ++i) move[i] = pos->offset[i]/64.f;
        gl.Uniform4fv(offset_location,1,move);
        gl.Uniform1i(actor_location,actor);
        gl.Uniform1i(shot_location,3);
    }
};

constexpr Layer redraw_material{"refined", {"result","flowMap","fineMap","midMap","castFine","castMid"}, R"glsl(
    uniform int shot, actor;
    uniform vec4 translation;
    uniform vec4 pose[2];
    uniform vec4 bias0[8],bias1[4],bias2;
    uniform mat4 kernel0[32],kernel1[32],kernel2[4];

    vec4 act(vec4 a){return max(0.15*a,a);}
    vec4 decode(vec2 st,vec4 tone,vec4 shape){
        vec4 inputs[4], layer[8];
        if (shot==3) {
            inputs[0]=texture(castFine,st);
            inputs[1]=texture(castMid,st);
        } else {
            inputs[0]=texture(fineMap,st);
            inputs[1]=texture(midMap,st);
        }
        inputs[2]=tone;
        inputs[3]=shape;
        for(int i=0;i<8;i++){
            vec4 r=bias0[i];
            for(int j=0;j<4;j++)r+=kernel0[4*i+j]*inputs[j];
            layer[i]=act(r);
        }
        vec4 value=bias2;
        for(int i=0;i<4;i++){
            vec4 r=bias1[i];
            for(int j=0;j<8;j++)r+=kernel1[8*i+j]*layer[j];
            value+=kernel2[i]*act(r);
        }
        return value;
    }
    vec3 tap(ivec2 d){return result_texOff(d).rgb*255.;}
    // The feature grids contain four hair swatches in the first row and
    // four weaves in the second. Use the same decoder for all eight. The
    // current frame supplies the colour, shading and silhouette.
    float material(vec2 point,vec2 p,vec2 b,bool cloth,vec3 rgb,float y,out vec2 st) {
        float spacing=.5/length(pose[0].zw);
        float large=smoothstep(10.,23.,spacing);
        float gain=smoothstep(.24,.62,pose[1].x);
        vec2 shift=cloth?translation.zw:translation.xy;
        float tile;
        if (!cloth) {
            // Narrow at the crown and taper beside the temples. The guard
            // has already excluded both the tilted and upright face.
            vec2 q=(p+vec2(0.,.53))/vec2(1.78,actor==2?1.82:2.08);
            gain*=1.-smoothstep(.72,1.,dot(q,q));
            gain*=1.-smoothstep(-.30,.42,p.y);
            gain*=1.-smoothstep(102.,172.,y);
            gain*=.28+.58*large;
            tile=actor==1||actor==6 ? 0. : actor==2||actor==4 ? 1. : actor==3 ? 2. : 3.;
        } else {
            float width=1.05+1.55*smoothstep(1.74,3.2,b.y);
            gain*=smoothstep(1.72,2.24,b.y)*(1.-smoothstep(4.85,6.45,b.y));
            gain*=1.-smoothstep(width-.72,width,abs(b.x));
            float red=rgb.r-max(rgb.g,rgb.b);
            float vivid=smoothstep(44.,87.,red)*smoothstep(0.,28.,rgb.r-1.6*max(rgb.g,rgb.b));
            // The very smallest shots support only the saturated garment.
            gain*=max(vivid*.46,.74*smoothstep(11.5,17.5,spacing));
            tile=actor==1||actor==2 ? 0. : actor==3 ? 1. : actor==4||actor==6 ? 2. : 3.;
        }
        // Fixed scale in film pixels avoids changing the weave frequency
        // whenever an eye-spacing measurement shifts by an eighth of a pixel.
        vec2 pos=(point-shift)*6.;
        vec2 phase=fract(pos*(cloth ? 1./289. : 1./315.));
        st=(vec2(tile,cloth?1.:0.)+clamp(phase,.008,.992))/vec2(4.,2.);
        return gain;
    }
    vec4 hook(){
        vec4 keep=result_texOff(ivec2(0));
        if(keep.a==0.)return keep;
        vec2 point=gl_FragCoord.xy/6.;
        vec2 d=2.*point-pose[0].xy;
        vec2 b=d*length(pose[0].zw);
        vec2 p=mat2(pose[0].z,-pose[0].w,pose[0].w,pose[0].z)*d;
        // Match the protected rectangles from Character Restoration, with
        // a little more protection for the far-away and tilted poses.
        vec2 guard=vec2(1.48,1.63);
        vec2 e=abs(p)-guard, f=abs(b)-guard;
        float outside=min(max(e.x,e.y),max(f.x,f.y));
        if(outside<=0.)return keep;
        vec3 rgb=keep.rgb*255.;
        float y=luma(rgb);
        bool cloth=b.y>1.63;
        if(cloth && shot==0)return keep;
        vec4 motion=shot==3 ? vec4(0.) : texture(flowMap,uv)*127.99609375;
        vec2 st;
        float gain;
        if (shot==3) {
            gain=material(point,p,b,cloth,rgb,y,st);
        } else if(!cloth){
            if(b.y>.1 || p.y>0.1 || abs(p.x)>2.35)return keep;
            vec2 q=point+motion.xy;
            if(shot==1)q=(q-vec2(102.625,57.375))*vec2(3.43,2.88)+vec2(147.25,147.625);
            if(shot==2)q=(q-vec2(65.375,42.5))*vec2(5.35,4.52)+vec2(147.25,147.625);
            st=(q-vec2(26.,3.5))/vec2(224.,144.);
            gain=(1.-smoothstep(80.,160.,y))*(1.-smoothstep(1.64,1.96,abs(p.x)));
            gain*=shot==0?1.:shot==1?.76:.52;
        }else{
            // The shirt stays within these shot-local limits. Saturation
            // and hue reject the wall, the chair and hands crossing the shirt.
            vec2 q=point+motion.zw;
            st=shot==1?(q-vec2(20.,64.))/vec2(156.):(q-vec2(25.,42.))/vec2(90.);
            if(shot==1 && (point.y<74. || point.y>213. || point.x>164.))return keep;
            if(shot==2 && (point.y<51. || point.y>124. || point.x>105.))return keep;
            float red=rgb.r-max(rgb.g,rgb.b);
            gain=smoothstep(27.,69.,red)*smoothstep(0.,35.,rgb.r-1.6*max(rgb.g,rgb.b));
            gain*=shot==1?.82:.61;
        }
        vec2 border=min(st,vec2(1.)-st);
        if (shot==3) gain*=smoothstep(0.,.19,outside);
        else gain*=smoothstep(0.,.044,min(border.x,border.y))*smoothstep(0.,.19,outside);
        if(gain<.002)return keep;
        vec3 med=rgb;
        vec3 wide=rgb;
        for(int j=-1;j<=1;j++){
            for(int i=-1;i<=1;i++){
                if(i==0 && j==0)continue;
                med+=tap(ivec2(i,j)*2);
                wide+=tap(ivec2(i,j)*7);
            }
        }
        med/=9.;
        wide/=9.;
        if (shot==3) {
            // Check the surroundings as well as a single pixel. Skin tones,
            // flat fields and blown highlights receive little or no texture.
            vec3 tint=mix(med,wide,.55);
            float skin=smoothstep(10.,31.,tint.r-tint.b)*smoothstep(2.,11.,tint.g-tint.b);
            float red=smoothstep(24.,52.,tint.r-max(tint.g,tint.b))*
                      smoothstep(0.,32.,tint.r-1.6*max(tint.g,tint.b));
            float detail=abs(y-luma(med))+1.4*abs(y-luma(wide));
            float body=smoothstep(1.,6.,detail);
            if (cloth) {
                // In the loft the cream dress has a warm cast. Its green
                // channel stays brighter than the hands crossing it.
                float cream=actor==3 ? smoothstep(97.,122.,tint.g)*
                    smoothstep(14.,21.,tint.g-tint.b)*
                    (1.-smoothstep(26.,35.,tint.r-tint.g)) : 0.;
                gain*=1.-skin*(1.-max(red,cream));
                // Exclude the amber courtroom wall, even in a three-quarter view.
                gain*=1.-smoothstep(24.,45.,tint.g-tint.b);
                gain*=smoothstep(2.,16.,y)*(1.-smoothstep(215.,250.,y));
                gain*=.56+.44*body;
            } else {
                // A close camera can put a painting or window inside the
                // crown ellipse. Require local hair colour on two scales.
                int r=int(clamp(.19/length(pose[0].zw),6.,26.));
                vec3 surround=.25*(tap(ivec2(r,0))+tap(ivec2(-r,0))+
                                   tap(ivec2(0,r))+tap(ivec2(0,-r)));
                vec3 shade=mix(tint,surround,.34);
                float neutral=shade.r-max(shade.g,shade.b);
                float dark=(1.-smoothstep(38.,64.,luma(shade)))*
                           smoothstep(-6.,1.,neutral);
                float warm=smoothstep(5.,16.,neutral)*
                           (1.-smoothstep(73.,123.,luma(shade)));
                float silver=smoothstep(6.,17.,neutral)*
                             (1.-smoothstep(6.,12.,abs(shade.g-shade.b)));
                float hair=max(dark,max(warm,actor==0?silver:0.));
                if (actor==2) hair*=smoothstep(1.,7.,neutral);
                gain*=hair*(1.-smoothstep(12.,23.,shade.g-shade.b));
                gain*=1.-skin*smoothstep(55.,103.,y);
                gain*=smoothstep(1.,13.,y)*(.42+.58*body);
            }
            if (gain<.002) return keep;
        } else if(cloth){
            // A hand crossing the blouse can be almost as red as the
            // cloth itself. Check saturation over a neighborhood as well.
            vec3 tint=mix(med,wide,.52);
            float saturation=(tint.r-max(tint.g,tint.b))/max(24.,tint.r);
            float warmth=(tint.g-tint.b)/max(40.,tint.r);
            gain*=smoothstep(.535,.695,saturation)*(1.-smoothstep(.015,.052,warmth));
            if(gain<.002)return keep;
        }
        float my=luma(med),wy=luma(wide);
        vec2 slope=vec2(luma(tap(ivec2(4,0))-tap(ivec2(-4,0))),
                        luma(tap(ivec2(0,4))-tap(ivec2(0,-4))))/32.;
        vec4 color=vec4((y-80.)/64.,(rgb.r-y)/64.,(rgb.b-y)/64.,cloth?1.:0.);
        vec4 shape=vec4((y-my)/16.,(my-wy)/22.,slope);
        vec4 pred=decode(shot==3 ? st : vec2(st.x,(st.y+color.w)*.5),clamp(color,-1.4,1.6),clamp(shape,-1.15,1.15));
        gain*=smoothstep(.20,.86,pred.a);
        // Keep current shading, allow the generator to synthesize reflectance
        // and RGB gradients. Fade before hard transitions in the actual frame.
        float edge=max(abs(y-wy),length(slope)*14.);
        gain*=1.-.84*smoothstep(23.,68.,edge);
        vec3 shaded=mix(med,wide,cloth?.74:.70);
        vec3 generated=shaded+32.*pred.rgb;
        vec3 change=generated-rgb;
        if (shot==3) {
            // Preserve printed designs and high-contrast folds. Suppress
            // hue shifts from a learned feature under unusual illumination.
            change=mix(vec3(luma(change)),change,.39);
            float limit=cloth?15.:25.;
            change=clamp(change,vec3(-limit),vec3(limit));
        } else change=clamp(change,vec3(-45.),vec3(73.));
        return vec4((rgb+gain*change)/255.,keep.a);
    })glsl"};
