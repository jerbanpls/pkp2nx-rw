#version 460
// FSR 1's sharpening on its upscale (o2n/upscale.h): RCAS, from AMD FidelityFX FSR 1
// (MIT, notice in LICENSE-FSR1.txt). It runs at the output's size on what
// upeasu_fsh.glsl made. With O2N_TM that is tone-mapped light, which goes back to
// linear here, and its alpha goes through.

layout (location = 0) out vec4 result;
layout (binding = 0) uniform sampler2D picture;

// O2nUpUniforms (o2n/upscale.h), the same for every pass.
layout (std140, binding = 0) uniform Block {
    vec4 pixel;   // gl_FragCoord to output position: x + pixel.x, y * pixel.y + pixel.z
    vec4 scale;   // output position to texel: * scale.xy + scale.zw
    vec4 centres; // not used here
    vec4 extra;   // z: how strong
    ivec4 crop;   // the picture's first texel and its last
};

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

// A pixel and the four beside it. The result is the pixel with a share (`lobe`, never
// positive) of each of the four, scaled back to a sum of 1. (upsharp_fsh.glsl has it too.)
vec3 sharpened(vec3 up, vec3 left, vec3 middle, vec3 right, vec3 down, float how_strong)
{
    float l_up = luma(up), l_left = luma(left), l_middle = luma(middle);
    float l_right = luma(right), l_down = luma(down);

    // A pixel that stands out from all four is likely noise: down to half as much.
    float stands_out = 0.25 * (l_up + l_left + l_right + l_down) - l_middle;
    float span = max(most(l_up, l_left, l_middle, l_right), l_down) -
                 min(least(l_up, l_left, l_middle, l_right), l_down);
    float noise = clamp(abs(stands_out) / max(span, 1.0 / 1024.0), 0.0, 1.0);
    float trust = -0.5 * noise + 1.0;

    // As far as no channel can leave 0 to 1, and never beyond 3/16.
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
    ivec2 here = clamp(ivec2(floor(pos * scale.xy + scale.zw)), crop.xy, crop.zw);
    // The edge texels repeat outward.
    int column_left = max(here.x - 1, crop.x), column_right = min(here.x + 1, crop.z);
    int row_up = max(here.y - 1, crop.y), row_down = min(here.y + 1, crop.w);

    vec4 middle = texelFetch(picture, here, 0);
    vec3 up = texelFetch(picture, ivec2(here.x, row_up), 0).rgb;
    vec3 left = texelFetch(picture, ivec2(column_left, here.y), 0).rgb;
    vec3 right = texelFetch(picture, ivec2(column_right, here.y), 0).rgb;
    vec3 down = texelFetch(picture, ivec2(here.x, row_down), 0).rgb;
    vec3 c = sharpened(up, left, middle.rgb, right, down, extra.z);
#ifdef O2N_TM
    // c / (1 - its largest part), which must stay below 1.
    c = clamp(c, vec3(0.0), vec3(1.0 - 1.0 / 4096.0));
    result = vec4(c / (1.0 - max(max(c.r, c.g), c.b)), middle.a);
#else
    result = vec4(c, 1.0);
#endif
}
