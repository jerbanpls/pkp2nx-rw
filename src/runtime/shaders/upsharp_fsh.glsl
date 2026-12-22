#version 460
// The "bilinear + sharpening" upscaler (o2n/upscale.h), in one pass: the bilinear
// upscale at an output pixel and the four beside it, and RCAS, from AMD FidelityFX
// FSR 1 (MIT, notice in LICENSE-FSR1.txt), on those five. With O2N_TM (from
// app/Makefile) the source is linear light, the sharpening works on tone-mapped
// light, and the source's alpha goes through.

layout (location = 0) out vec4 result;
layout (binding = 0) uniform sampler2D picture;

// O2nUpUniforms (o2n/upscale.h), the same for every pass.
layout (std140, binding = 0) uniform Block {
    vec4 pixel;   // gl_FragCoord to output position: x + pixel.x, y * pixel.y + pixel.z
    vec4 scale;   // output position to source texel: * scale.xy + scale.zw
    vec4 centres; // of the crop's first texel and its last
    vec4 extra;   // xy: 1 / the picture's size; z: how strong
    ivec4 crop;   // not used here
};

// The upscaled picture at an output position, nothing from outside the crop in it.
vec4 upscaled(vec2 pos)
{
    vec2 at = clamp(pos * scale.xy + scale.zw, centres.xy, centres.zw);
    vec4 c = textureLod(picture, at * extra.xy, 0.0);
#ifdef O2N_TM
    vec3 light = max(c.rgb, vec3(0.0));
    c.rgb = light / (1.0 + max(max(light.r, light.g), light.b));
#endif
    return c;
}

// By FSR 1's cheap weights, on twice the usual scale.
float luma(vec3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

float least(float a, float b, float c, float d)
{
    return min(min(a, b), min(c, d));
}

float most(float a, float b, float c, float d)
{
    return max(max(a, b), max(c, d));
}

// uprcas_fsh.glsl explains it.
vec3 sharpened(vec3 up, vec3 left, vec3 middle, vec3 right, vec3 down, float how_strong)
{
    float l_up = luma(up), l_left = luma(left), l_middle = luma(middle);
    float l_right = luma(right), l_down = luma(down);

    float stands_out = 0.25 * (l_up + l_left + l_right + l_down) - l_middle;
    float span = max(most(l_up, l_left, l_middle, l_right), l_down) -
                 min(least(l_up, l_left, l_middle, l_right), l_down);
    float noise = clamp(abs(stands_out) / max(span, 1.0 / 1024.0), 0.0, 1.0);
    float trust = -0.5 * noise + 1.0;

    vec3 low = min(min(up, left), min(right, down));
    vec3 high = max(max(up, left), max(right, down));
    vec3 to_black = low / max(4.0 * high, vec3(1.0 / 1024.0));
    vec3 to_white = (1.0 - high) / min(4.0 * low - 4.0, vec3(-1.0 / 1024.0));
    vec3 room = max(-to_black, to_white);
    float lobe = max(-0.1875, min(max(room.r, max(room.g, room.b)), 0.0)) * how_strong;
    lobe *= trust;
    return (lobe * (up + left + right + down) + middle) / (4.0 * lobe + 1.0);
}

void main()
{
    vec2 pos = vec2(gl_FragCoord.x + pixel.x, gl_FragCoord.y * pixel.y + pixel.z);
    vec4 middle = upscaled(pos);
    vec3 up = upscaled(pos + vec2(0.0, -1.0)).rgb;
    vec3 left = upscaled(pos + vec2(-1.0, 0.0)).rgb;
    vec3 right = upscaled(pos + vec2(1.0, 0.0)).rgb;
    vec3 down = upscaled(pos + vec2(0.0, 1.0)).rgb;
    vec3 c = sharpened(up, left, middle.rgb, right, down, extra.z);
#ifdef O2N_TM
    // Back to linear light: c / (1 - its largest part), which must stay below 1.
    c = clamp(c, vec3(0.0), vec3(1.0 - 1.0 / 4096.0));
    result = vec4(c / (1.0 - max(max(c.r, c.g), c.b)), middle.a);
#else
    result = vec4(c, 1.0);
#endif
}
