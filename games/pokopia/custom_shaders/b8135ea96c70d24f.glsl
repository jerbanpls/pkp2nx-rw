// Stands in for the plain copy that brings a smaller picture up to the screen's
// size (97b3b56827e33df2; rows in patches/40-upscaling.ini): a Catmull-Rom
// filter over 4x4 texels, without the four corners, from five filtered reads.
// The game uses that shader for other copies, too: whatever is not enlarged stays
// a plain copy, and so do the two texels at the picture's rim.
#version 450 core
#pragma optionNV(fastmath off)

layout (binding = 0) uniform sampler2D scene;

layout (location = 0) in vec4 tint;
layout (location = 1) in vec4 place;

layout (location = 0) out vec4 result;

// The scene is read as linear light. The filter works on its square root, which
// is close to what the eye sees.
vec3 to_eye(vec3 light)
{
    return sqrt(max(light, vec3(0.0)));
}

vec4 read_at(vec2 at, vec2 size)
{
    return vec4(to_eye(textureLod(scene, at / size, 0.0).rgb), 1.0);
}

// The colour at a place in texels; the plain stretch there is not needed.
vec3 enlarged(vec2 at, vec2 size, vec3 stretched)
{
    vec2 centre = floor(at - 0.5) + 0.5;
    vec2 f = at - centre, f2 = f * f, f3 = f2 * f;
    vec2 w0 = f2 - 0.5 * (f3 + f);
    vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    vec2 w3 = 0.5 * (f3 - f2);
    vec2 w2 = 1.0 - w0 - w1 - w3;
    // The two in the middle are read as one, between them.
    vec2 w12 = w1 + w2, middle = centre + w2 / w12;
    vec2 before = centre - 1.0, after = centre + 2.0;
    vec4 sum = read_at(middle, size) * w12.x * w12.y;
    sum += read_at(vec2(middle.x, before.y), size) * w12.x * w0.y;
    sum += read_at(vec2(middle.x, after.y), size) * w12.x * w3.y;
    sum += read_at(vec2(before.x, middle.y), size) * w0.x * w12.y;
    sum += read_at(vec2(after.x, middle.y), size) * w3.x * w12.y;
    return clamp(sum.rgb / sum.w, 0.0, 1.0);
}

void main()
{
    vec2 size = vec2(textureSize(scene, 0));
    vec4 colour = texture(scene, place.xy);
    vec2 rate = max(abs(dFdx(place.xy)), abs(dFdy(place.xy))) * size; // texels a pixel
    vec2 at = place.xy * size;
    // The scene fills a corner of its texture, which is as large as the target:
    // it ends at rate * size, and no tap may come from beyond.
    bool rim = any(lessThan(at, vec2(2.0))) ||
               any(lessThan(abs(at - rate * size + 0.25), vec2(2.25)));
    bool enlarges = max(rate.x, rate.y) < 0.99 && min(rate.x, rate.y) > 0.3;
    if (enlarges && !rim) {
        vec3 c = enlarged(at, size, to_eye(colour.rgb));
        colour.rgb = c * c;
    }
    result = colour * tint;
}
