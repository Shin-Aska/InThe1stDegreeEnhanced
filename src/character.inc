// SPDX-License-Identifier: GPL-3.0-only
// Display-only detail on a tracked subject. All samples stay at their original
// coordinates. The network predicts a single signed brightness adjustment.
#include "character_weights.inc"
static_assert(std::size(character_weights) == (32+1)*20 + (20+1)*12 + 12+1);

constexpr Layer character_detail{"result", {"source"}, R"glsl(
    uniform vec4 pose[2];
    uniform vec4 firstBias[5], secondBias[3], readout[3];
    uniform mat4 firstKernel[40], secondKernel[15];
    uniform float offsetY;

    float coverage(vec3 rgb) {
        // The pose is in the 2x guide. Roll follows hair, not the torso.
        vec2 d = gl_FragCoord.xy / 3.0 - pose[0].xy;
        vec2 axis = pose[0].zw;
        vec2 p = mat2(axis.x,-axis.y,axis.y,axis.x)*d;
        vec2 body = d*length(axis);
        float spacing = 0.5 / length(axis);
        float confidence = smoothstep(0.24,0.55,pose[1].x);
        float large = smoothstep(11.5,16.0,spacing);

        // Hard exclusion around the entire face, with a second, feathered
        // margin beyond it. Use both boxes when the actor tilts their head.
        vec2 guard = vec2(1.48,1.63);
        vec2 a = abs(p)-guard, b = abs(body)-guard;
        float outside = min(max(a.x,a.y),max(b.x,b.y));
        if (outside <= 0.0) return 0.0;

        vec2 cap = (p+vec2(0.0,0.52))/vec2(1.83,2.01);
        float hair = (1.0-smoothstep(0.76,1.0,dot(cap,cap))) * large;
        // Don't sharpen the light wall behind a dark head.
        hair *= 1.0-smoothstep(0.42,0.72,luma(rgb));

        float width = 1.30 + 1.73*smoothstep(1.48,3.06,body.y);
        float cloth = smoothstep(1.68,2.22,body.y) * (1.0-smoothstep(5.5,7.3,body.y))
                    * (1.0-smoothstep(width-0.65,width,abs(body.x)));
        // In distant shots only trust the distinctive saturated red shirt.
        // Reduce the response on hands, neck and bare arms.
        float red = smoothstep(0.17,0.31,rgb.r-max(rgb.g,rgb.b));
        red *= smoothstep(0.0,0.14,rgb.r-1.6*max(rgb.g,rgb.b));
        float skin = smoothstep(0.065,0.15,rgb.r-rgb.b)*smoothstep(0.025,0.11,rgb.r-rgb.g);
        cloth *= max(red,large*(1.0-skin));
        return confidence * smoothstep(0.0,0.20,outside) * max(0.92*hair,0.75*cloth);
    }

    vec4 activate(vec4 x) { return max(x,0.1*x); }
    vec4 hook() {
        vec4 pixel = source_texOff(ivec2(0));
        float amount = coverage(pixel.rgb);
        if (amount <= 0.0 || pixel.a == 0.0) return pixel;
        // Two concentric kernels, 3x3 and dilated 5x5, without their centers.
        // The 32 luminance differences make the correction independent of DC.
        vec4 x[8], hidden[5];
        float y = luma(pixel.rgb), span = 0.0;
        int k = 0;
        for (int r=1; r<=2; ++r)
            for (int j=-r; j<=r; ++j)
                for (int i=-r; i<=r; ++i) {
                    if (i==0 && j==0) continue;
                    float t = luma(source_texOff(ivec2(i,j)*r).rgb);
                    span = max(span,abs(t-y));
                    x[k/4][k%4] = (t-y)*(255.0/16.0);
                    ++k;
                }
        for (int i=0; i<5; ++i) {
            vec4 value = firstBias[i];
            for (int j=0; j<8; ++j) value += firstKernel[8*i+j]*x[j];
            hidden[i] = activate(value);
        }
        float delta = offsetY;
        for (int i=0; i<3; ++i) {
            vec4 value = secondBias[i];
            for (int j=0; j<5; ++j) value += secondKernel[5*i+j]*hidden[j];
            delta += dot(readout[i],activate(value));
        }
        // Hard silhouettes and blown highlights need little extra contrast.
        amount *= 1.0-0.60*smoothstep(0.20,0.56,span);
        float change = amount * (16.0/255.0) * tanh(delta);
        return vec4(pixel.rgb + change, pixel.a);
    })glsl"};
