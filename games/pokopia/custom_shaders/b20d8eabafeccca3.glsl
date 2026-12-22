// Stands in for FSR 1's sharpening pass (RCAS, c94b184594ceb593; row in
// patches/40-upscaling.ini): the picture is copied unchanged. Each invocation
// copies four pixels, one in each 8x8 quarter of a 16x16 tile.
// constants[4].x == 1 asks for squared colour, as in the replaced pass.
#version 450 core
#pragma optionNV(fastmath off)

layout (local_size_x = 64) in;

layout (binding = 1, std140) uniform CopyConstants
{
    vec4 constants[5];
};

layout (binding = 0) uniform sampler2D source;
layout (binding = 0, rgba8) uniform image2D destination;

void main()
{
    // Same thread-to-pixel order as the stretch in 8b5569c062bbb13e.
    uint index = gl_LocalInvocationID.x;
    ivec2 pixel = ivec2(int(gl_WorkGroupID.x) * 16, int(gl_WorkGroupID.y) * 16) +
                  ivec2(int(bitfieldExtract(index >> 1u, 0, 3)),
                        int((index & 1u) | (bitfieldExtract(index >> 3u, 0, 3) & ~1u)));
    const ivec2 quarter_b = ivec2(8, 0), quarter_c = ivec2(8, 8), quarter_d = ivec2(0, 8);
    vec3 colour_a = texelFetch(source, pixel, 0).xyz;
    vec3 colour_b = texelFetch(source, pixel + quarter_b, 0).xyz;
    vec3 colour_c = texelFetch(source, pixel + quarter_c, 0).xyz;
    vec3 colour_d = texelFetch(source, pixel + quarter_d, 0).xyz;
    if (floatBitsToInt(constants[4].x) == 1) {
        colour_a *= colour_a;
        colour_b *= colour_b;
        colour_c *= colour_c;
        colour_d *= colour_d;
    }
    imageStore(destination, pixel, vec4(colour_a, 1.0));
    imageStore(destination, pixel + quarter_b, vec4(colour_b, 1.0));
    imageStore(destination, pixel + quarter_c, vec4(colour_c, 1.0));
    imageStore(destination, pixel + quarter_d, vec4(colour_d, 1.0));
}
