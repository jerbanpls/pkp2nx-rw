#version 460
// FSR 1's upscale, second half (o2n/upscale.h): EASU, from AMD FidelityFX FSR 1 (MIT,
// notice in LICENSE-FSR1.txt).
//
// An output pixel is a weighted sum of the twelve source texels around it. The
// weights are a cheap stand-in for a Lanczos 2 window, turned to run along the edge
// that upeasa_fsh.glsl found there and drawn out along it. The result stays between
// the least and the greatest of the four nearest texels, so nothing rings.
//
// With O2N_TM (from app/Makefile) the source is linear light. The result is then left
// tone-mapped for uprcas_fsh.glsl to undo, and has the source's alpha, bilinear.

layout (location = 0) out vec4 result;
layout (binding = 0) uniform sampler2D picture;
layout (binding = 1) uniform sampler2D edges; // the crop and one texel around it

// O2nUpUniforms (o2n/upscale.h), the same for every pass.
layout (std140, binding = 0) uniform Block {
    vec4 pixel;   // gl_FragCoord to output position: x + pixel.x, y * pixel.y + pixel.z
    vec4 scale;   // output position to source texel: * scale.xy + scale.zw
    vec4 centres; // not used here
    vec4 extra;   // xy: 1 / the size of `edges`
    ivec4 crop;   // its first texel and its last
};

vec3 texel(int column, int row)
{
    vec3 c = texelFetch(picture, ivec2(column, row), 0).rgb;
#ifdef O2N_TM
    c = max(c, vec3(0.0));
    c = c / (1.0 + max(max(c.r, c.g), c.b));
#endif
    return c;
}

// Adds the texel of colour c to the sum and its weights. off: where it lies from the pixel, turned and drawn out;
// bend and reach: the window, and the squared distance at which it is over.
void add(vec2 off, vec3 c, float bend, float reach, inout vec3 sum, inout float weights)
{
    float d = min(dot(off, off), reach);
    // FSR 1 has (25/16 (2/5 d - 1)^2 - 9/16) here, which is d^2/4 - 5/4 d + 1.
    float base = (0.25 * d - 1.25) * d + 1.0;
    float window = bend * d - 1.0;
    float w = base * (window * window);
    sum += c * w;
    weights += w;
}

void main()
{
    vec2 pos = vec2(gl_FragCoord.x + pixel.x, gl_FragCoord.y * pixel.y + pixel.z);
    // From the centre of the texel up and left of the pixel to the pixel.
    vec2 part = pos * scale.xy + scale.zw - 0.5;
    vec2 whole = floor(part);
    part -= whole;
    ivec2 near = ivec2(whole);

    // The columns and rows of the twelve: near's are the second ones. The pixel is
    // inside the crop, so the first two can only be too low and the last two too high.
    int c0 = max(near.x - 1, crop.x), c1 = max(near.x, crop.x);
    int c2 = min(near.x + 1, crop.z), c3 = min(near.x + 2, crop.z);
    int r0 = max(near.y - 1, crop.y), r1 = max(near.y, crop.y);
    int r2 = min(near.y + 1, crop.w), r3 = min(near.y + 2, crop.w);

    // The edge here; the + 1 is for the texel that `edges` has before the crop.
    vec2 edge_at = pos * scale.xy + scale.zw - vec2(crop.xy) + 1.0;
    vec3 edge = textureLod(edges, edge_at * extra.xy, 0.0).xyz;
    vec2 dir = edge.xy;
    float strength = edge.z;

    // To length 1; without any direction, along x.
    float norm = dot(dir, dir);
    bool flat_here = norm < 1.0 / 32768.0;
    norm = flat_here ? 1.0 : inversesqrt(norm);
    dir.x = flat_here ? 1.0 : dir.x;
    dir *= norm;
    // From 0..2 to 0..1, and squared.
    strength = strength * 0.5;
    strength *= strength;

    // Drawn out by up to sqrt(2) on a diagonal, and up to half as wide across.
    float diagonal = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    vec2 draw = vec2(1.0 + (diagonal - 1.0) * strength, 1.0 - 0.5 * strength);
    // The window ends at sqrt(2) texels on flat ground, a little past 2 on an edge.
    float bend = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * strength;
    float reach = 1.0 / bend;

    // Turning and drawing out are linear: one column on always adds `right`, and one
    // row on `down`.
    vec2 turn_x = dir * draw.x, turn_y = vec2(-dir.y, dir.x) * draw.y;
    vec2 right = vec2(turn_x.x, turn_y.x), down = vec2(turn_x.y, turn_y.y);
    vec2 row1 = -vec2(dot(part, turn_x), dot(part, turn_y)); // at c1, as the next ones
    vec2 row0 = row1 - down, row2 = row1 + down, row3 = row2 + down;

    // The four nearest first.
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    vec3 c11 = texel(c1, r1), c21 = texel(c2, r1);
    vec3 c12 = texel(c1, r2), c22 = texel(c2, r2);
    vec3 low = min(min(c11, c21), min(c12, c22));
    vec3 high = max(max(c11, c21), max(c12, c22));
    add(row1, c11, bend, reach, sum, weights);
    add(row1 + right, c21, bend, reach, sum, weights);
    add(row2, c12, bend, reach, sum, weights);
    add(row2 + right, c22, bend, reach, sum, weights);
    // Two above, two beside each of the middle rows, two below.
    add(row0, texel(c1, r0), bend, reach, sum, weights);
    add(row0 + right, texel(c2, r0), bend, reach, sum, weights);
    add(row1 - right, texel(c0, r1), bend, reach, sum, weights);
    add(row1 + 2.0 * right, texel(c3, r1), bend, reach, sum, weights);
    add(row2 - right, texel(c0, r2), bend, reach, sum, weights);
    add(row2 + 2.0 * right, texel(c3, r2), bend, reach, sum, weights);
    add(row3, texel(c1, r3), bend, reach, sum, weights);
    add(row3 + right, texel(c2, r3), bend, reach, sum, weights);

    float alpha = 1.0;
#ifdef O2N_TM
    float a11 = texelFetch(picture, ivec2(c1, r1), 0).a;
    float a21 = texelFetch(picture, ivec2(c2, r1), 0).a;
    float a12 = texelFetch(picture, ivec2(c1, r2), 0).a;
    float a22 = texelFetch(picture, ivec2(c2, r2), 0).a;
    alpha = mix(mix(a11, a21, part.x), mix(a12, a22, part.x), part.y);
#endif
    result = vec4(min(high, max(low, sum / max(weights, 1.0 / 65536.0))), alpha);
}
