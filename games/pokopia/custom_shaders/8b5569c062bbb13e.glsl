// Stands in for FSR 1's upscaling pass (EASU, 97770f7d096c3f6e; rows in
// patches/40-upscaling.ini): a bilinear stretch of the scene instead. Each
// invocation fills four pixels, one in each 8x8 quarter of a 16x16 tile.
// Constants, as the replaced pass reads them: constants[0] = input pixels per
// output pixel (xy) and input offset (zw), constants[1].xy = 1 / texture
// size, constants[4].x == 1 asks for squared colour. No tap leaves the input
// viewport.
#version 450 core
#pragma optionNV(fastmath off)

layout (local_size_x = 64) in;

layout (binding = 1, std140) uniform StretchConstants
{
    vec4 constants[5];
};

layout (binding = 0) uniform sampler2D scene;
layout (binding = 0, rgba8) uniform image2D upscaled;

// The colour under output pixel `target`. Input positions have texel centres
// at whole numbers; one gather per channel reads the four texels around.
vec3 bilinear_at(ivec2 target, vec4 mapping, vec2 texel, vec2 limit)
{
    vec2 position = clamp(vec2(target) * mapping.xy + mapping.zw, vec2(0.0), limit);
    vec2 base = floor(position);
    vec2 weight = position - base;
    vec2 corner = (base + 1.0) * texel; // where the four texels meet
    vec4 red = textureGather(scene, corner, 0);
    vec4 green = textureGather(scene, corner, 1);
    vec4 blue = textureGather(scene, corner, 2);
    // A gather returns lower left, lower right, upper right, upper left as
    // xyzw, "lower" meaning the larger y.
    vec3 upper = mix(vec3(red.w, green.w, blue.w), vec3(red.z, green.z, blue.z), weight.x);
    vec3 lower = mix(vec3(red.x, green.x, blue.x), vec3(red.y, green.y, blue.y), weight.x);
    return mix(upper, lower, weight.y);
}

void main()
{
    // The thread's pixel in its 8x8 quarter: x from bits 1-3 of the index,
    // y from bits 4-5 with bit 0 as the lowest.
    uint index = gl_LocalInvocationID.x;
    ivec2 pixel = ivec2(int(gl_WorkGroupID.x) << 4, int(gl_WorkGroupID.y) << 4) +
                  ivec2(int(bitfieldExtract(index >> 1u, 0, 3)),
                        int((index & 1u) | (bitfieldExtract(index >> 3u, 0, 3) & ~1u)));
    const ivec2 quarter_b = ivec2(8, 0), quarter_c = ivec2(8, 8), quarter_d = ivec2(0, 8);
    vec4 mapping = constants[0];
    vec2 texel = constants[1].xy;
    vec2 limit = max(mapping.xy * vec2(gl_NumWorkGroups.xy * 16u) - 1.0, vec2(0.0));
    vec3 colour_a = bilinear_at(pixel, mapping, texel, limit);
    vec3 colour_b = bilinear_at(pixel + quarter_b, mapping, texel, limit);
    vec3 colour_c = bilinear_at(pixel + quarter_c, mapping, texel, limit);
    vec3 colour_d = bilinear_at(pixel + quarter_d, mapping, texel, limit);
    if (floatBitsToInt(constants[4].x) == 1) {
        colour_a *= colour_a;
        colour_b *= colour_b;
        colour_c *= colour_c;
        colour_d *= colour_d;
    }
    imageStore(upscaled, pixel, vec4(colour_a, 1.0));
    imageStore(upscaled, pixel + quarter_b, vec4(colour_b, 1.0));
    imageStore(upscaled, pixel + quarter_c, vec4(colour_c, 1.0));
    imageStore(upscaled, pixel + quarter_d, vec4(colour_d, 1.0));
}
