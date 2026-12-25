#version 460
// FSR 1's upscale, first half: the edges of the source (o2n/upscale.h).
//
// EASU, from AMD FidelityFX FSR 1 (MIT, notice in LICENSE-FSR1.txt), wants to know
// how strong an edge is at an output pixel and where it points. It takes that from
// the four source texels around the pixel, each by its bilinear weight. A texel's
// own share needs nothing but the texel and the four beside it, so this pass works
// it out once per source texel, and upeasu_fsh.glsl gets the weighted sum with one
// bilinear fetch.
//
// Written, as RGBA16F: xy the direction, z the squared strength (that along x plus
// that along y). The target is the crop with one more texel on each side, because
// EASU repeats the crop's edge texels outward and a pixel near the edge has such
// repeated ones among its four. Reads here repeat them the same way.

layout (location = 0) out vec4 result;
layout (binding = 0) uniform sampler2D picture;

// O2nUpUniforms (o2n/upscale.h), the same for every pass.
layout (std140, binding = 0) uniform Block {
    vec4 pixel;   // gl_FragCoord to output position: x + pixel.x, y * pixel.y + pixel.z
    vec4 scale;   // output position to source texel: * scale.xy + scale.zw
    vec4 centres; // not used here
    vec4 extra;   // not used here
    ivec4 crop;   // its first texel and its last
};

// FSR 1's cheap weights for luma. They add up to twice the usual scale, and the
// limits in upeasu_fsh.glsl are made for that.
const vec3 LUMA = vec3(0.5, 1.0, 0.5);

float luma_at(ivec2 texel)
{
    vec3 light = texelFetch(picture, clamp(texel, crop.xy, crop.zw), 0).rgb;
#ifdef O2N_TM
    // Linear light: c / (1 + its largest part), as in all the variants with O2N_TM,
    // which app/Makefile defines. A target of signed floats can hold light below 0;
    // that is black here, or the divisor could be 0.
    light = max(light, 0.0);
    light /= 1.0 + max(light.r, max(light.g, light.b));
#endif
    return dot(light, LUMA);
}

// How much of an edge there is between `before` and `after`, 0 to 1: 1 on an even
// slope, 0 when the middle is a peak.
float strength(float before, float middle, float after, float slope)
{
    float steepest = max(abs(after - middle), abs(middle - before));
    return clamp(abs(slope) / max(steepest, 1.0 / 65536.0), 0.0, 1.0);
}

void main()
{
    vec2 pos = vec2(gl_FragCoord.x + pixel.x, gl_FragCoord.y * pixel.y + pixel.z);
    ivec2 here = ivec2(floor(pos * scale.xy + scale.zw));
    float up = luma_at(here + ivec2(0, -1));
    float left = luma_at(here + ivec2(-1, 0));
    float middle = luma_at(here);
    float right = luma_at(here + ivec2(1, 0));
    float down = luma_at(here + ivec2(0, 1));

    float slope_x = right - left;
    float sx = strength(left, middle, right, slope_x);
    float slope_y = down - up;
    float sy = strength(up, middle, down, slope_y);
    result = vec4(slope_x, slope_y, sx * sx + sy * sy, 0.0);
}
