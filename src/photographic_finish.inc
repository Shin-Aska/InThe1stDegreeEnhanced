// SPDX-License-Identifier: GPL-3.0-only
// Display-only correction. Sample the reconstructed image at its existing
// positions. No reference colors, motion or detail are fed back into history.
constexpr Layer photographic_finish{"result", {"refined","greenPlane"}, R"glsl(
    uniform vec4 tone[17];
    uniform vec4 pose[2];

    vec3 curve(vec3 color) {
        vec3 x = clamp(color * (16.0/255.0), 0.0, 16.0);
        ivec3 n = min(ivec3(x), ivec3(15));
        vec3 a = vec3(tone[n.x].r, tone[n.y].g, tone[n.z].b);
        vec3 b = vec3(tone[n.x+1].r, tone[n.y+1].g, tone[n.z+1].b);
        return mix(a, b, x-vec3(n));
    }

    vec4 hook() {
        vec4 pixel = refined_texOff(ivec2(0));
        vec3 rgb = pixel.rgb * 255.0;
        float y = luma(rgb);
        vec2 offset = gl_FragCoord.xy - pose[0].xy;
        vec2 p = mat2(pose[0].z, -pose[0].w, pose[0].w, pose[0].z)*offset;
        float head = pose[1].x * (1.0 - smoothstep(1.18, 2.12, length((p + vec2(0,0.4))*vec2(1.0,0.67))));
        bool aligned = pose[1].z > 0.5;
        float face = head * (1.0 - smoothstep(0.93, 1.35, length(p*vec2(1.0,0.75))));

        // Reduce small palette steps without averaging across hard edges.
        vec3 smoothColor = vec3(0.0);
        float total = 0.0, span = 0.0, nearY = 0.0, farY = 0.0;
        vec2 texel = 1.0 / vec2(textureSize(refined,0));
        for (int i = 0; i < 4; ++i) {
            vec2 d = texel * vec2(2*(i%2)-1, 2*(i/2)-1);
            vec3 neighbor = texture(refined, uv + 0.5*d).rgb * 255.0;
            vec3 farColor = texture(refined, uv + 2.5*d).rgb * 255.0;
            vec3 diff = farColor-rgb;
            float t = 1.0 / (1.0 + dot(diff,diff)/650.0);
            total += t;
            smoothColor += t*diff;
            span = max(span,abs(luma(diff)));
            nearY += luma(neighbor)-y;
            farY += luma(diff);
        }
        float surface = (1.0-smoothstep(8.0,35.0,span));
        float skin = face * surface;
        float structure = -nearY/4.0;
        float broad = -farY/4.0;
        vec3 soft = smoothColor/(0.6+total);
        rgb += clamp(soft, -6.0, 6.0) * (0.05*surface + 0.56*skin);

        // Prefer existing ridges on the head and in scenery. Leave strong
        // silhouettes and facial landmarks to the source-constrained model.
        float hair = max(0.0,head-face) * (1.0-smoothstep(42.0,106.0,y));
        float gain = mix(0.21,0.0,face) + 0.26*hair;
        float ridges = clamp(1.40*structure+0.14*broad, -7.0, 10.0);
        rgb += gain * smoothstep(5.0,15.0,span) * (1.0-smoothstep(58.0,118.0,span))*ridges;
        if (aligned) {
            // Use only the high frequencies of the learned, face-locked
            // texture estimate, with less weight on dark and high-contrast areas.
            ivec2 q = ivec2(gl_FragCoord.xy);
            float local = texelFetch(greenPlane, q/2, 0)[2*(q.y&1)+(q.x&1)];
            float mean = dot(texture(greenPlane, uv), vec4(0.25));
            float micro = clamp((local-0.55*mean)*32.0, -8.0, 8.0);
            float amount = mix(1.06,0.51,smoothstep(14.0,42.0,span));
            rgb += micro * amount * smoothstep(6.0,46.0,y) * mix(0.30,1.0,pose[1].w);
            rgb += pose[1].w * clamp(0.21*structure, -3.0, 3.0);
        }

        // Ease clipped shadows and highlights. Match the portrait studies
        // most closely on their corresponding interview group.
        float toe = smoothstep(1.0,17.0,y)*(1.0-smoothstep(18.0,78.0,y));
        rgb += vec3(3.1,2.4,1.6)*toe*(1.0-0.6*head);
        rgb -= vec3(2.5,3.5,4.5)*smoothstep(190.0,250.0,y);
        if (head > 0.0) rgb += curve(rgb+soft) * (head*pose[1].y);
        return vec4(rgb/255.0, pixel.a);
    })glsl"};
